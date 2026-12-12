param(
 [string]$StageRoot=(Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
 [string]$OutDir=(Join-Path $StageRoot 'checks-vehicle-deformation-mesh')
)
$ErrorActionPreference='Stop'
$header=Join-Path $StageRoot 'src/vehicles/VehicleDeformationMesh.h'
if(-not(Test-Path -LiteralPath $header)){$header=Join-Path $StageRoot 'overlay/src/vehicles/VehicleDeformationMesh.h'}
$header=[IO.Path]::GetFullPath($header)
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'vehicle-deformation-mesh-production.inc'),('#include "'+$header.Replace('\','/')+'"'),[Text.UTF8Encoding]::new($false))
$OutDir=[IO.Path]::GetFullPath($OutDir)
if(Test-Path -LiteralPath $OutDir){throw 'Choose a new output directory.'}
[void][IO.Directory]::CreateDirectory($OutDir)
function Resolve-HostCxx([string[]]$SearchRoots) {
    if (-not [string]::IsNullOrWhiteSpace($env:CXX) -and (Test-Path -LiteralPath $env:CXX -PathType Leaf)) {
        return $env:CXX
    }
    $exe = if ($IsWindows -or $env:OS -eq 'Windows_NT') { 'x86_64-w64-mingw32-clang++.exe' } else { 'x86_64-w64-mingw32-clang++' }
    if (-not [string]::IsNullOrWhiteSpace($env:LLVM_MINGW_ROOT)) {
        $cand = Join-Path (Join-Path $env:LLVM_MINGW_ROOT 'bin') $exe
        if (Test-Path -LiteralPath $cand -PathType Leaf) { return $cand }
    }
    foreach ($cmd in @('x86_64-w64-mingw32-clang++', 'clang++', 'g++', 'c++')) {
        $found = Get-Command $cmd -ErrorAction SilentlyContinue
        if ($found) { return $found.Source }
    }
    $toolDirs = [Collections.Generic.List[string]]::new()
    if (-not [string]::IsNullOrWhiteSpace($env:SCCACHE_DIR)) {
        $sccParent = Split-Path -Parent $env:SCCACHE_DIR
        if ($sccParent) { $toolDirs.Add((Join-Path $sccParent '.tools')) }
    }
    foreach ($r in $SearchRoots) {
        if ([string]::IsNullOrWhiteSpace($r)) { continue }
        $p1 = Split-Path -Parent $r
        $p2 = if ($p1) { Split-Path -Parent $p1 } else { $null }
        if ($p1) { $toolDirs.Add((Join-Path $p1 'LCVRBuild\.tools')) }
        if ($p2) { $toolDirs.Add((Join-Path $p2 'LCVRBuild\.tools')) }
    }
    $toolDirs.Add('C:\LCVRBuild\.tools')
    foreach ($dir in ($toolDirs | Select-Object -Unique)) {
        if (-not (Test-Path -LiteralPath $dir -PathType Container)) { continue }
        $match = Get-ChildItem -LiteralPath $dir -Directory -Filter 'llvm-mingw-*' -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending |
            ForEach-Object { Join-Path (Join-Path $_.FullName 'bin') $exe } |
            Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
            Select-Object -First 1
        if ($match) { return $match }
    }
    throw 'Portable llvm-mingw x64 C++ compiler not found; set LLVM_MINGW_ROOT, CXX, or add clang++/g++ to PATH.'
}
$compiler = Resolve-HostCxx @($StageRoot, $PSScriptRoot)
$isWin = $IsWindows -or $env:OS -eq 'Windows_NT'
$exe = Join-Path $OutDir ('test-vehicle-deformation-mesh' + $(if ($isWin) { '.exe' } else { '' }))
$compileArgs = [Collections.Generic.List[string]]::new()
foreach ($a in @('-std=c++17', '-O2', '-DNOMINMAX', '-I', $PSScriptRoot, '-I', $OutDir, (Join-Path $PSScriptRoot 'test-vehicle-deformation-mesh.cpp'), '-o', $exe)) { $compileArgs.Add($a) }
if ($isWin) {
    foreach ($a in @('-static-libgcc', '-static-libstdc++', '-Wl,-Bstatic', '-lwinpthread', '-Wl,-Bdynamic')) { $compileArgs.Add($a) }
}
& $compiler @compileArgs
if($LASTEXITCODE -ne 0){throw 'Vehicle deformation mesh fixture compilation failed.'}
& $exe
if($LASTEXITCODE -ne 0){throw 'Vehicle deformation mesh fixture failed.'}
