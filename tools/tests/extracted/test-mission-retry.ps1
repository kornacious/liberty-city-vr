param(
    [Parameter(Mandatory=$true)][string]$KitRoot,
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('liberty-city-mission-retry-' + [Guid]::NewGuid().ToString('N'))),
    [string[]]$Sources = @('test-mission-retry.cpp')
)
$ErrorActionPreference = 'Stop'
$sourcePath = Join-Path $KitRoot 'src/save/GenericGameStorage.cpp'
$source = [IO.File]::ReadAllText($sourcePath)
$match = [regex]::Match($source, '(?ms)^bool SaveGameForPause\(int type\).*?^\}')
if (!$match.Success) { throw 'Cannot extract production SaveGameForPause.' }
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'mission-retry-production.inc'), $match.Value)
Set-StrictMode -Version 2.0
$KitRoot = [IO.Path]::GetFullPath($KitRoot)
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (Test-Path -LiteralPath $OutDir) { throw 'Test output already exists; choose a new output directory.' }
$compiler = $null
if ($env:LLVM_MINGW_ROOT) {
    $candidate = Join-Path $env:LLVM_MINGW_ROOT 'bin\x86_64-w64-mingw32-clang++.exe'
    if (Test-Path -LiteralPath $candidate -PathType Leaf) { $compiler = $candidate }
}
if (-not $compiler) {
    $found = Get-Command 'x86_64-w64-mingw32-clang++.exe' -ErrorAction SilentlyContinue
    if ($found) { $compiler = $found.Source }
}
if (-not $compiler) {
    $repoParent = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)))
    foreach ($toolsDir in @('C:\LCVRBuild\.tools', (Join-Path $repoParent 'LCVRBuild\.tools'))) {
        if (Test-Path -LiteralPath $toolsDir -PathType Container) {
            $dirs = @(Get-ChildItem -LiteralPath $toolsDir -Directory -Filter 'llvm-mingw-*' | Sort-Object Name -Descending)
            foreach ($dir in $dirs) {
                $candidate = Join-Path $dir.FullName 'bin\x86_64-w64-mingw32-clang++.exe'
                if (Test-Path -LiteralPath $candidate -PathType Leaf) { $compiler = $candidate; break }
            }
            if ($compiler) { break }
        }
    }
}
if (-not $compiler) {
    throw 'Portable llvm-mingw x64 compiler not found. Set LLVM_MINGW_ROOT or add x86_64-w64-mingw32-clang++.exe to PATH.'
}

[void][IO.Directory]::CreateDirectory($OutDir)
foreach ($sourceName in $Sources) {
    $source = Join-Path $PSScriptRoot $sourceName
    $stem = [IO.Path]::GetFileNameWithoutExtension($sourceName)
    $exe = Join-Path $OutDir ($stem + '.exe')
    & $compiler -std=c++17 -O2 -Wall -Wextra -Werror `
        -static-libgcc -static-libstdc++ `
        ('-I' + $PSScriptRoot) `
        $source -o $exe
    if ($LASTEXITCODE -ne 0) { throw "Host compilation failed: $sourceName ($LASTEXITCODE)" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "Host fixture failed: $sourceName ($LASTEXITCODE)" }
}
Write-Host ('Production save SHA256: ' + (Get-FileHash -LiteralPath $sourcePath -Algorithm SHA256).Hash)
Write-Host "Host-only test artifacts: $OutDir"
