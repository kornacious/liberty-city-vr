param(
 [Parameter(Mandatory=$true)][string]$StageRoot,
 [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('garage-exit-' + [Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$source=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/control/Garages.cpp'))
$function=[regex]::Match($source,'(?ms)^bool CGarage::IsEntityEntirelyOutside\([^\n]*\)\r?\n\{.*?^\}').Value
if($function -notmatch 'VrGetViewBasis'){throw 'Missing production headset clearance check.'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'garage-exit-helper.inc'),$function)
$camera=[regex]::Match($source,'(?ms)^void CGarage::Update\(\)\r?\n\{(.*?)(?=\tif \(m_bDeactivated)').Groups[1].Value
if($camera -notmatch '#ifndef __ANDROID__'){throw 'Missing Quest garage camera bypass.'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'garage-camera-helper.inc'),('void CGarage::UpdateCamera() {'+"`n"+$camera+"`n}"))
$mission=[regex]::Match($source,'(?s)\tcase GARAGE_MISSION:\r?\n\t\tswitch.*?(?=\tcase GARAGE_COLLECTSPECIFICCARS:)').Value
$closing=[regex]::Match($mission,'(?s)case GS_CLOSING:\s*(.*?)(?=\t\t\tm_fDoorPos)').Groups[1].Value
if($closing -notmatch 'SetEnablePlayerControls'){throw 'Missing delivery closure interlock.'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'garage-closing-helper.inc'),('void CGarage::UpdateClosing() { do {'+"`n"+$closing+"`n advancedDoor=true; } while(false); }"))
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) -OutDir $OutDir -Sources @('test-garage-exit.cpp')
if($LASTEXITCODE -ne 0){throw 'Garage exit regression failed.'}
$wrapper=Join-Path $PSScriptRoot 'test-garage-exit-desktop.cpp'
try {
 [IO.File]::WriteAllText($wrapper,('#define GARAGE_DESKTOP 1'+"`n"+'#include "test-garage-exit.cpp"'))
 & (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) -OutDir ($OutDir+'-desktop') -Sources @('test-garage-exit-desktop.cpp')
 if($LASTEXITCODE -ne 0){throw 'Desktop garage exit regression failed.'}
} finally { Remove-Item -LiteralPath $wrapper -ErrorAction SilentlyContinue }