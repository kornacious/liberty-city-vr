param(
    [string]$KitRoot = (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('liberty-city-ragdoll-' + [Guid]::NewGuid().ToString('N'))),
    [string[]]$Sources = @('test-ragdoll-physics.cpp', 'test-ragdoll-anatomy.cpp', 'test-ragdoll-self-contact.cpp', 'test-ragdoll-pose.cpp', 'test-ragdoll-impact.cpp', 'vehicle-contact-tests.cpp', 'test-ragdoll-contacts.cpp', 'test-ragdoll-ray.cpp', 'test-ragdoll-motion.cpp', 'test-ragdoll-torque.cpp', 'test-ragdoll-reaction.cpp', 'test-ragdoll-brake.cpp', 'test-ragdoll-hood.cpp')
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0
$KitRoot = [IO.Path]::GetFullPath($KitRoot)
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (Test-Path -LiteralPath $OutDir) { throw 'Test output already exists; choose a new output directory.' }
$physicsDir = Join-Path $KitRoot 'overlay\src\peds'
if (-not (Test-Path -LiteralPath (Join-Path $physicsDir 'VrRagdollPhysics.h'))) {
    $physicsDir = Join-Path $KitRoot 'src\peds'
}
if (-not (Test-Path -LiteralPath (Join-Path $physicsDir 'VrRagdollPhysics.h'))) {
    $physicsDir = Join-Path $KitRoot 'src'
}
if (-not (Test-Path -LiteralPath (Join-Path $physicsDir 'VrRagdollPhysics.h'))) {
    throw 'Cannot locate the production VrRagdollPhysics.h header.'
}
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
$compiler = Resolve-HostCxx @($KitRoot, $PSScriptRoot)
$isWin = $IsWindows -or $env:OS -eq 'Windows_NT'
$extraIncludes = @($physicsDir, $PSScriptRoot, (Join-Path $PSScriptRoot 'unit'), (Join-Path $PSScriptRoot 'extracted'), (Join-Path $KitRoot 'tools/tests'), (Join-Path $KitRoot 'tools/tests/unit'), (Join-Path $KitRoot 'tools/tests/extracted'), (Join-Path $KitRoot 'librw/src'), (Join-Path $KitRoot 'overlay/src/core'), (Join-Path $KitRoot 'overlay/src/xr'), (Join-Path $KitRoot 'src/core'), (Join-Path $KitRoot 'src/xr')) | Where-Object { Test-Path -LiteralPath $_ -PathType Container } | Select-Object -Unique

[void][IO.Directory]::CreateDirectory($OutDir)
foreach ($sourceName in $Sources) {
    $source = $null
    foreach ($base in @($PSScriptRoot, (Join-Path $PSScriptRoot 'unit'), (Join-Path $PSScriptRoot 'extracted'), (Join-Path $PSScriptRoot 'bench'), (Join-Path $KitRoot 'tools/tests/unit'), (Join-Path $KitRoot 'tools/tests/extracted'), (Join-Path $KitRoot 'tools/tests/bench'))) {
        $cand = Join-Path $base $sourceName
        if (Test-Path -LiteralPath $cand -PathType Leaf) { $source = $cand; break }
    }
    if (-not $source) { $source = Join-Path $PSScriptRoot $sourceName }
    $stem = [IO.Path]::GetFileNameWithoutExtension($sourceName)
    $exe = Join-Path $OutDir ($stem + $(if ($isWin) { '.exe' } else { '' }))
    $compileArgs = [Collections.Generic.List[string]]::new()
    foreach ($a in @('-std=c++17', '-O2', '-DNOMINMAX')) { $compileArgs.Add($a) }
    foreach ($inc in $extraIncludes) { $compileArgs.Add('-I'); $compileArgs.Add($inc) }
    $compileArgs.Add($source)
    $compileArgs.Add('-o'); $compileArgs.Add($exe)
    if ($isWin) {
        foreach ($a in @('-static-libgcc', '-static-libstdc++', '-Wl,-Bstatic', '-lwinpthread', '-Wl,-Bdynamic')) { $compileArgs.Add($a) }
    }
    & $compiler @compileArgs
    if ($LASTEXITCODE -ne 0) { throw "Host compilation failed: $sourceName ($LASTEXITCODE)" }
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "Host fixture failed: $sourceName ($LASTEXITCODE)" }
}
Write-Host ('Production solver SHA256: ' + (Get-FileHash -LiteralPath (Join-Path $physicsDir 'VrRagdollPhysics.h') -Algorithm SHA256).Hash)
Write-Host "Host-only test artifacts: $OutDir"
