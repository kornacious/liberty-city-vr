param(
    [Parameter(Mandatory=$true)][string]$StageRoot,
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('lcvr-sun-' + [Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference = 'Stop'
$source = [IO.File]::ReadAllText((Join-Path $StageRoot 'src/renderer/Coronas.cpp'))
function Definition([string]$name, [string]$returnType) {
    $match = [regex]::Match($source, '(?m)^' + [regex]::Escape($name) + '\(')
    if (-not $match.Success) { throw "Missing production function: $name" }
    $brace = $source.IndexOf('{', $match.Index)
    $depth = 1; $end = $brace + 1
    while ($depth -gt 0 -and $end -lt $source.Length) {
        if ($source[$end] -eq '{') { $depth++ }
        if ($source[$end] -eq '}') { $depth-- }
        $end++
    }
    if ($depth -ne 0) { throw "Unclosed production function: $name" }
    return $returnType + "`n" + $source.Substring($match.Index, $end - $match.Index)
}
$parts = @((Definition 'QuestSunSightClear' 'static bool'), (Definition 'CCoronas::Render' 'void'), (Definition 'CRegisteredCorona::Update' 'void'))
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'sun-occlusion-production.inc'), ($parts -join "`n"), [Text.UTF8Encoding]::new($false))
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -OutDir $OutDir -Sources @('test-sun-occlusion.cpp')
if ($LASTEXITCODE -ne 0) { throw 'Sun occlusion regression failed.' }
