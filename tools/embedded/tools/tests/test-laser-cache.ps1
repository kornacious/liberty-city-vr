param(
    [string]$KitRoot = (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('liberty-city-laser-cache-' + [Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0

function Assert-PlainPath([string]$Path) {
    $probe = [IO.Path]::GetFullPath($Path)
    if (-not [IO.Path]::IsPathRooted($Path) -or $probe -cne $Path) {
        throw "An absolute canonical path is required: $Path"
    }
    while ($probe) {
        if (Test-Path -LiteralPath $probe) {
            if (((Get-Item -LiteralPath $probe -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
                throw "Reparse points are not supported by this test: $probe"
            }
        }
        $parent = [IO.Directory]::GetParent($probe)
        if ($null -eq $parent) { break }
        $probe = $parent.FullName
    }
}

$KitRoot = [IO.Path]::GetFullPath($KitRoot)
$OutDir = [IO.Path]::GetFullPath($OutDir)
Assert-PlainPath $KitRoot
Assert-PlainPath $OutDir
if (Test-Path -LiteralPath $OutDir) { throw 'Test output already exists; choose a new output directory.' }
$source = Join-Path $KitRoot 'overlay\src\vr\QuestWeaponVR.cpp'
$fixtureTemplate = Join-Path $PSScriptRoot 'extracted\laser-cache-fixture.cpp.in'
if (-not (Test-Path -LiteralPath $fixtureTemplate)) { $fixtureTemplate = Join-Path $PSScriptRoot 'laser-cache-fixture.cpp.in' }
Assert-PlainPath $source
Assert-PlainPath $fixtureTemplate
$text = [IO.File]::ReadAllText($source)
$calSource = Join-Path $KitRoot 'overlay\src\vr\QuestWeaponCalibration.cpp'
$extractText = if (Test-Path -LiteralPath $calSource) { Assert-PlainPath $calSource; [IO.File]::ReadAllText($calSource) } else { $text }
$template = [IO.File]::ReadAllText($fixtureTemplate)
$parts = [ordered]@{
    '@@PRODUCTION_CACHE@@' = '(?s)struct WeaponLaserOverride\s*\{.*?static WeaponLaserOverride gWeaponLaserOverrides\[2\]\[WEAPONTYPE_TOTALWEAPONS\];'
    '@@PRODUCTION_READ_WRITE@@' = '(?s)static void\s+WeaponLaserSection\(.*?(?=static bool\s+CalibrationConfigured\()'
    '@@PRODUCTION_INVALIDATION@@' = '(?s)void\s+InvalidateQuestWeaponLaserOverrides\(\)\s*\{.*?\n\}'
    '@@PRODUCTION_PUBLIC_API@@' = '(?s)bool\s+IsTrackedWeaponLaserEnabledForType\(.*?(?=bool IsTrackedScopeActive\(|static int \*\s+QuestCalibrationValue\()'
}
$masterFn = [regex]::Match($text, '(?m)^bool\s+IsTrackedWeaponLaserEnabled\(\)\s*\{[^\r\n]+\}').Value
if (-not $masterFn) { throw 'Could not extract IsTrackedWeaponLaserEnabled() from QuestWeaponVR.cpp' }
foreach ($part in $parts.GetEnumerator()) {
    $matches = [regex]::Matches($extractText, $part.Value)
    if ($matches.Count -ne 1) { throw "Expected exactly one production region: $($part.Key)" }
    $val = $matches[0].Value
    if ($part.Key -eq '@@PRODUCTION_PUBLIC_API@@') { $val = $masterFn + "`n" + $val }
    $template = $template.Replace($part.Key, $val)
}
if ($template.Contains('@@PRODUCTION_')) { throw 'Unexpanded production fixture marker.' }
foreach ($hook in @('LoadSettings', 'PrepareForGameShutdown')) {
    if ($text -notmatch ('(?s)' + $hook + '\(\)\s*\{.{0,100}InvalidateQuestWeaponLaserOverrides\(\);')) {
        throw "Missing cache lifecycle hook: $hook"
    }
}
$menuPath = Join-Path $KitRoot 'overlay\src\skel\android\vrdebug.cpp'
Assert-PlainPath $menuPath
$menu = [IO.File]::ReadAllText($menuPath)
$publicApiPath = Join-Path (Split-Path -Parent $menuPath) 'VrPublicApi.cpp'
if (Test-Path -LiteralPath $publicApiPath) { $menu += "`n" + [IO.File]::ReadAllText($publicApiPath) }
if ($menu -notmatch 'OculusVR::InvalidateQuestWeaponLaserOverrides\(\);') {
    throw 'The VR menu must invalidate cached overrides when it opens.'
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

[void][IO.Directory]::CreateDirectory($OutDir)
Assert-PlainPath $OutDir
$fixture = Join-Path $OutDir 'laser_cache_test.cpp'
[IO.File]::WriteAllText($fixture, $template, (New-Object Text.UTF8Encoding($false)))
$exe = Join-Path $OutDir ('laser_cache_test' + $(if ($isWin) { '.exe' } else { '' }))
$compileArgs = [Collections.Generic.List[string]]::new()
foreach ($a in @('-std=c++17', '-O2', '-DNOMINMAX', $fixture, '-o', $exe)) { $compileArgs.Add($a) }
if ($isWin) {
    foreach ($a in @('-static-libgcc', '-static-libstdc++', '-Wl,-Bstatic', '-lwinpthread', '-Wl,-Bdynamic')) { $compileArgs.Add($a) }
}
$compileOutput = & $compiler @compileArgs 2>&1
$compileCode = $LASTEXITCODE
$compileOutput | ForEach-Object { Write-Host $_ }
if ($compileCode -ne 0) { throw "Host fixture compilation failed: $compileCode" }
& $exe
if ($LASTEXITCODE -ne 0) { throw "Host fixture failed: $LASTEXITCODE" }
Write-Host ('Production source SHA256: ' + (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash)
Write-Host "Test artifacts: $OutDir"
Write-Host 'Only the host fixture was compiled and run; no game, headset or shared build was changed.'
