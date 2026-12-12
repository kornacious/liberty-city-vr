param(
    [Parameter(Mandatory)][string]$KitRoot,
    [Parameter(Mandatory)][string]$FixtureDir,
    [Parameter(Mandatory)][string]$OutDir,
    [Parameter(Mandatory)][string[]]$Sources,
    [string[]]$Defines = @()
)
$ErrorActionPreference = 'Stop'

function Resolve-CxxCompiler {
    if ($env:CXX -and (Test-Path $env:CXX)) { return $env:CXX }
    if ($env:LLVM_MINGW_ROOT) {
        $candidate = Join-Path $env:LLVM_MINGW_ROOT 'bin/x86_64-w64-mingw32-clang++.exe'
        if (Test-Path $candidate) { return $candidate }
    }
    $searchRoots = New-Object System.Collections.Generic.List[string]
    if ($env:LIBERTYVR_WORKPLACE) { [void]$searchRoots.Add((Join-Path $env:LIBERTYVR_WORKPLACE '.tools')) }
    $repoParent = Split-Path -Parent $KitRoot
    if ($repoParent) {
        [void]$searchRoots.Add((Join-Path $repoParent 'LCVRBuild/.tools'))
        $grandParent = Split-Path -Parent $repoParent
        if ($grandParent) { [void]$searchRoots.Add((Join-Path $grandParent 'LCVRBuild/.tools')) }
    }
    [void]$searchRoots.Add('C:\LCVRBuild\.tools')
    foreach ($root in ($searchRoots | Select-Object -Unique)) {
        if (Test-Path $root) {
            $found = Get-ChildItem -Path $root -Directory -Filter 'llvm-mingw-*' -ErrorAction SilentlyContinue |
                Sort-Object Name -Descending |
                ForEach-Object { Join-Path $_.FullName 'bin/x86_64-w64-mingw32-clang++.exe' } |
                Where-Object { Test-Path $_ } |
                Select-Object -First 1
            if ($found) { return $found }
        }
    }
    foreach ($name in @('x86_64-w64-mingw32-clang++', 'clang++', 'g++')) {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
    }
    throw 'No C++17 compiler found. Set CXX or LLVM_MINGW_ROOT, or install llvm-mingw / clang++.'
}

$cxx = Resolve-CxxCompiler
$cxxBin = Split-Path -Parent $cxx
$isMinGw = $cxx -match 'mingw'
[void][IO.Directory]::CreateDirectory($OutDir)

$includes = @(
    $FixtureDir,
    (Join-Path $KitRoot 'tools/tests'),
    (Join-Path $KitRoot 'tools/tests/unit'),
    (Join-Path $KitRoot 'tools/tests/extracted'),
    (Join-Path $KitRoot 'overlay/src'),
    (Join-Path $KitRoot 'overlay/src/audio'),
    (Join-Path $KitRoot 'overlay/src/control'),
    (Join-Path $KitRoot 'overlay/src/core'),
    (Join-Path $KitRoot 'overlay/src/entities'),
    (Join-Path $KitRoot 'overlay/src/peds'),
    (Join-Path $KitRoot 'overlay/src/renderer'),
    (Join-Path $KitRoot 'overlay/src/save'),
    (Join-Path $KitRoot 'overlay/src/skel/android'),
    (Join-Path $KitRoot 'overlay/src/vehicles'),
    (Join-Path $KitRoot 'overlay/src/vr'),
    (Join-Path $KitRoot 'overlay/src/xr'),
    (Join-Path $KitRoot 'overlay/android/app/src/main/cpp'),
    (Join-Path $KitRoot 'overlay/vendor/openxr-1.1.58/include'),
    (Join-Path $KitRoot 'librw/src'),
    (Join-Path $KitRoot 'librw/src/vulkan')
)

foreach ($src in $Sources) {
    $srcPath = $null
    if ([IO.Path]::IsPathRooted($src)) {
        $srcPath = $src
    } else {
        foreach ($base in @($FixtureDir, (Join-Path $KitRoot 'tools/tests/unit'), (Join-Path $KitRoot 'tools/tests/extracted'), (Join-Path $KitRoot 'tools/tests/bench'), (Join-Path $KitRoot 'tools/tests'))) {
            $cand = Join-Path $base $src
            if (Test-Path -LiteralPath $cand -PathType Leaf) { $srcPath = $cand; break }
        }
        if (-not $srcPath) { $srcPath = Join-Path $FixtureDir $src }
    }
    $exeName = [IO.Path]::GetFileNameWithoutExtension($srcPath) + $(if ($IsWindows -or $env:OS -eq 'Windows_NT') { '.exe' } else { '' })
    $exePath = Join-Path $OutDir $exeName
    $args = @('-std=c++17', '-O2', '-UNDEBUG', '-DNOMINMAX')
    if ($isMinGw) { $args += @('-static-libgcc', '-static-libstdc++', '-Wl,-Bstatic', '-lwinpthread', '-Wl,-Bdynamic') }
    foreach ($inc in $includes) { $args += @('-I', $inc) }
    foreach ($def in $Defines) { $args += "-D$def" }
    $args += @($srcPath, '-o', $exePath)
    & $cxx @args
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    $prevPath = $env:PATH
    try {
        if ($cxxBin -and (Test-Path $cxxBin)) { $env:PATH = $cxxBin + [IO.Path]::PathSeparator + $prevPath }
        & $exePath
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    } finally {
        $env:PATH = $prevPath
    }
}
