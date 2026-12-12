param(
    [Parameter(Mandatory=$true)][string]$StageRoot,
    [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('liberty-cull-api-'+[guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$source=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/renderer/Renderer.cpp'))
$header=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/renderer/Renderer.h'))
$functions=@('ShouldRenderInCurrentView','VrClassifyPerView') | ForEach-Object {
    $match=[regex]::Match($source,'(?ms)^(?:bool|int32)\r?\nCRenderer::'+$_+'\(CEntity \*ent\)\r?\n\{.*?^\}')
    if(-not $match.Success){throw ('Missing production function: '+$_)}
    $match.Value
}
$accessors=[regex]::Match($header,'(?ms)^#if defined\(LIBERTYVR_DEV_TOOLS\) && LIBERTYVR_DEV_TOOLS\r?\n.*?^#endif')
$count=[regex]::Match($header,'(?m)^\s*static int32 GetVisibleEntityCount[^\r\n]+')
if(-not $accessors.Success -or -not $count.Success){throw 'Missing production snapshot accessors'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'culling-visualizer-predicate.inc'),($functions -join "`n"))
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'culling-visualizer-accessors.inc'),$count.Value+"`n"+$accessors.Value)
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $StageRoot -OutDir $OutDir -Sources @('test-culling-visualizer-api.cpp')
if($LASTEXITCODE -ne 0){throw 'Culling visualizer API regression failed'}