param(
    [string]$StageRoot=(Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
    [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('lcvr-wanted-' + [guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
if(-not(Test-Path -LiteralPath (Join-Path $StageRoot 'src/core/Wanted.cpp'))){throw 'StageRoot must be an assembled engine tree containing Wanted.cpp; the source kit distributes that file as patches.'}
if(-not(Test-Path -LiteralPath (Join-Path $StageRoot 'src/core/Crime.h'))){throw 'StageRoot must contain src/core/Crime.h.'}
function Get-Method([string]$Text,[string]$Name){
    $match=[regex]::Match($Text,'(?m)^(?:void|bool|int32)\s*\r?\n'+[regex]::Escape($Name)+'\(')
    if(-not $match.Success){throw "Production method not found: $Name"}
    $open=$Text.IndexOf('{',$match.Index);$depth=0
    for($i=$open;$i -lt $Text.Length;$i++){
        if($Text[$i] -eq '{'){$depth++}
        if($Text[$i] -eq '}'){$depth--;if($depth -eq 0){return $Text.Substring($match.Index,$i-$match.Index+1)}}
    }
    throw "Unterminated production method: $Name"
}
$wantedPath=Join-Path $StageRoot 'src/core/Wanted.cpp'
$wanted=[IO.File]::ReadAllText($wantedPath)
$globals=@([regex]::Matches($wanted,'(?m)^(?:bool|int32) CWanted::(?:bNoWantedCheat|MaximumWantedLevel|nMaximumWantedLevel)\s*=.*?;')|ForEach-Object{$_.Value})
if($globals.Count -ne 3){throw 'Expected the three production wanted globals.'}
$definitions=($globals -join "`n")+"`n"
foreach($name in @('Initialise','NumOfHelisRequired','SetNoWantedCheat','SetWantedLevel','SetWantedLevelNoDrop','SetMaximumWantedLevel','RegisterCrime','RegisterCrime_Immediately','ClearQdCrimes','AddCrimeToQ','ReportCrimeNow','UpdateWantedLevel','Update','ResetPolicePursuit','Reset','UpdateCrimesQ')){
    $definitions+=(Get-Method $wanted ('CWanted::'+$name))+"`n"
}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'never-wanted-production.inc'),$definitions,[Text.UTF8Encoding]::new($false))
$OutDir=[IO.Path]::GetFullPath($OutDir)
if(Test-Path -LiteralPath $OutDir){throw 'Choose a new output directory.'}
[void][IO.Directory]::CreateDirectory($OutDir)
Copy-Item -LiteralPath (Join-Path $StageRoot 'src/core/Crime.h') -Destination (Join-Path $OutDir 'Crime.h')
Copy-Item -LiteralPath (Join-Path $StageRoot 'src/core/Wanted.h') -Destination (Join-Path $OutDir 'Wanted.h')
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
$exe = Join-Path $OutDir ('test-never-wanted' + $(if ($isWin) { '.exe' } else { '' }))
$compileArgs = [Collections.Generic.List[string]]::new()
foreach ($a in @('-std=c++17', '-O2', '-DNOMINMAX', '-I', $PSScriptRoot, '-I', $OutDir, (Join-Path $PSScriptRoot 'test-never-wanted.cpp'), '-o', $exe)) { $compileArgs.Add($a) }
if ($isWin) {
    foreach ($a in @('-static-libgcc', '-static-libstdc++', '-Wl,-Bstatic', '-lwinpthread', '-Wl,-Bdynamic')) { $compileArgs.Add($a) }
}
& $compiler @compileArgs
if($LASTEXITCODE -ne 0){throw 'Never-wanted fixture compilation failed.'}
& $exe
if($LASTEXITCODE -ne 0){throw 'Never-wanted fixture failed.'}
Write-Host ('Wanted.cpp SHA256: '+(Get-FileHash -LiteralPath $wantedPath).Hash)
Write-Host ('Wanted.h SHA256: '+(Get-FileHash -LiteralPath (Join-Path $StageRoot 'src/core/Wanted.h')).Hash)
