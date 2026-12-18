param(
 [string]$StageRoot=(Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
 [string]$MenuSourcePath='',
 [switch]$DevTools,
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('vc-graphics-layout-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
if([string]::IsNullOrWhiteSpace($MenuSourcePath)){
 $MenuSourcePath=Join-Path $StageRoot 'src/skel/android/vrdebug.cpp'
 if(-not(Test-Path -LiteralPath $MenuSourcePath)){$MenuSourcePath=Join-Path $StageRoot 'overlay/src/skel/android/vrdebug.cpp'}
}
$vrDir=Split-Path -Parent $MenuSourcePath
$source=(@('vrdebug.cpp','VrMenuEnums.h','VrDebugInternal.h','VrDebugCanvas.h','VrDebugCanvas.cpp','VrMenuPagesGraphics.cpp','VrMenuPagesHudVehicle.cpp','VrMenuPagesControls.cpp')|ForEach-Object{$p=Join-Path $vrDir $_;if(Test-Path -LiteralPath $p){[IO.File]::ReadAllText($p)}})-join "`n"
function Definition([string]$text,[string]$name){
 $match=[regex]::Match($text,'(?ms)^(?:static |inline )?[^\r\n;]+\r?\n'+$name+'\([^;]*?\{.*?^\}')
 if(-not $match.Success){throw "Missing production function: $name"}
 return $match.Value
}
$pieces=[Collections.Generic.List[string]]::new()
$pieces.Add('#define LIBERTYVR_DEV_TOOLS '+[int][bool]$DevTools)
$enum=[regex]::Match($source,'(?ms)^enum eVrGraphicsMenuItem \{.*?^\};')
if(-not $enum.Success){throw 'Graphics item enum missing'}
$pieces.Add($enum.Value)
$visualizationEnum=[regex]::Match($source,'(?ms)^enum eVrVisualizationMenuItem \{.*?^\};')
if(-not $visualizationEnum.Success){throw 'Visualization item enum missing'}
$pieces.Add($visualizationEnum.Value)
$optimizationEnum=[regex]::Match($source,'(?ms)^enum eVrOptimizationMenuItem \{.*?^\};')
if(-not $optimizationEnum.Success){throw 'Optimization item enum missing'}
$pieces.Add($optimizationEnum.Value)
$performanceEnum=[regex]::Match($source,'(?ms)^enum eVrPerformanceMenuItem \{.*?^\};')
if(-not $performanceEnum.Success){throw 'Performance item enum missing'}
$pieces.Add($performanceEnum.Value)
$diagnosticsEnum=[regex]::Match($source,'(?ms)^enum eVrDiagnosticsMenuItem \{.*?^\};')
if(-not $diagnosticsEnum.Success){throw 'Diagnostics item enum missing'}
$pieces.Add($diagnosticsEnum.Value)
$lightingEnum=[regex]::Match($source,'(?ms)^enum eVrLightingMenuItem \{.*?^\};')
if(-not $lightingEnum.Success){throw 'Lighting item enum missing'}
$pieces.Add($lightingEnum.Value)
$waterEnum=[regex]::Match($source,'(?ms)^enum eVrWaterMenuItem \{.*?^\};')
if(-not $waterEnum.Success){throw 'Water item enum missing'}
$pieces.Add($waterEnum.Value)
$pieces.Add((Definition $source 'QuestCpuPerformanceModeName'))
$pieces.Add('void BeginFullVrMenuPage(const char *heading, const char *subtitle = nullptr);')
$pieces.Add((Definition $source 'BeginFullVrMenuPage'))
$pieces.Add((Definition $source 'DrawFullVrMenuRow').Replace('DrawFullVrMenuRow(','DrawFullVrMenuRowNative('))
$page=Definition $source 'DrawQuestGraphicsPage'
$pieces.Add($page)
$pieces.Add((Definition $source 'DrawQuestPerformancePage'))
$pieces.Add((Definition $source 'DrawQuestVisualizationPage'))
$pieces.Add((Definition $source 'IsSimulationReplayAvailable'))
$pieces.Add((Definition $source 'DrawQuestOptimizationsPage'))
$pieces.Add((Definition $source 'DrawQuestDiagnosticsPage'))
$pieces.Add((Definition $source 'DrawQuestLightingPage'))
$pieces.Add((Definition $source 'DrawQuestWaterPage'))
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'graphics-menu-layout-production.inc'),($pieces -join "`n"),[Text.UTF8Encoding]::new($false))
Write-Host ('Menu SHA256: '+(Get-FileHash -LiteralPath $MenuSourcePath).Hash)
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $StageRoot -OutDir $OutDir -Sources @('test-graphics-menu-layout.cpp')
if($LASTEXITCODE -ne 0){throw 'Graphics layout verification failed'}
