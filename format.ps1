param(
    [switch]$Check,
    [switch]$All,
    [Parameter(Position = 0, ValueFromRemainingArguments)]
    [string[]]$Path
)

$ErrorActionPreference = 'Stop'
if ($All) {
    if ($Path) { throw 'Specify -All or individual files.' }
    $files = git -C $PSScriptRoot -c core.quotepath=false ls-files -- '*.cpp' '*.cc' '*.cxx' '*.h' '*.hpp' '*.hh' '*.hxx'
    if ($LASTEXITCODE) { throw 'Cannot list tracked C++ files.' }
    $Path = foreach ($file in $files) {
        $fullPath = Join-Path $PSScriptRoot $file
        if (Test-Path -LiteralPath $fullPath -PathType Leaf) { $fullPath }
    }
}
if (!$Path) { throw 'Usage: ./format.ps1 [-Check] (-All | file.cpp [file.h ...])' }

$formatter = Get-Command clang-format -CommandType Application -ErrorAction SilentlyContinue |
    Select-Object -First 1 -ExpandProperty Source
if (!$formatter -and $IsWindows) {
    $vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $formatter = & $vswhere -products '*' -find 'VC/Tools/Llvm/x64/bin/clang-format.exe' |
            Select-Object -First 1
    }
}
if (!$formatter) { throw 'Install clang-format or the Visual Studio C++ tools.' }

[string[]]$options = if ($Check) { '--dry-run', '--Werror', '--ferror-limit=5' } else { '-i' }
& $formatter "--style=file:$PSScriptRoot/_clang-format" @options -- @Path
exit $LASTEXITCODE
