param(
 [string]$KitRoot=(Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))),
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('lcvr-head-fit-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$source=[IO.File]::ReadAllText((Join-Path $KitRoot 'overlay/src/skel/android/vrdebug.cpp'))
$actionsPath=Join-Path $KitRoot 'overlay/src/skel/android/VrMenuActionsControls.cpp'
$actions=if(Test-Path -LiteralPath $actionsPath){[IO.File]::ReadAllText($actionsPath)}else{$source}
$persistence=[regex]::Match($source,'(?ms)^(?:static )?void\r?\nLoadXboxHeadFit\(.*?(?=^const char \*\r?\nVrPadSourceName)').Value
$api=[regex]::Match($source,'(?ms)^void VrGetXboxHeadOffset\(.*?^bool VrXboxKnockdownBoneViewEnabled\(\).*?$').Value
$action=[regex]::Match($actions,'(?ms)else if\(gVrMenuPage == VR_MENU_PAGE_HEAD_CALIBRATION &&\s*\(positivePulse \|\| decreasePulse\)\)\{(.*?)(?=^\t+\}else if\(gVrMenuPage == VR_MENU_PAGE_CONTROLS)').Groups[1].Value
if(-not $persistence -or -not $api -or -not $action){throw 'Missing production fit persistence, getters or menu actions.'}
$fixture=Join-Path $KitRoot ('.cache/head-fit-kit-'+[Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($fixture)
Copy-Item (Join-Path $PSScriptRoot 'test-head-calibration.cpp'),(Join-Path (Split-Path -Parent $PSScriptRoot) 'ragdoll-test-vector.h') $fixture
[IO.File]::WriteAllText((Join-Path $fixture 'head-calibration-persistence.inc'),"void SaveXboxHeadFit(bool saveDefault = false);`n"+$persistence)
[IO.File]::WriteAllText((Join-Path $fixture 'head-calibration-api.inc'),$api)
[IO.File]::WriteAllText((Join-Path $fixture 'head-calibration-action.inc'),$action)
& (Join-Path (Split-Path -Parent $PSScriptRoot) 'Invoke-NativeTest.ps1') -KitRoot $KitRoot -FixtureDir $fixture -OutDir $OutDir -Sources @('test-head-calibration.cpp')
if($LASTEXITCODE -ne 0){throw 'Head calibration regression failed.'}
