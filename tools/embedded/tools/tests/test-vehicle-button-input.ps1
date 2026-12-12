param(
 [string]$StageRoot=(Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('vehicle-button-input-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$sourcePath=Join-Path $StageRoot 'overlay/src/vr/QuestDrivingVR.cpp'
if(-not (Test-Path -LiteralPath $sourcePath)){$sourcePath=Join-Path $StageRoot 'src/vr/QuestDrivingVR.cpp'}
$source=[IO.File]::ReadAllText($sourcePath)
$method=[regex]::Match($source,'(?ms)^static void\s+MapButtonDriveBy\(.*?^\}')
if(-not $method.Success){throw 'Missing production vehicle button mapping.'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'vehicle-button-input-production.inc'),$method.Value)
$fixture=Join-Path $StageRoot 'tools/tests/extracted/test-vehicle-button-input.cpp'
if(-not (Test-Path -LiteralPath $fixture)){$fixture=Join-Path $StageRoot 'tools/tests/test-vehicle-button-input.cpp'}
if((Test-Path -LiteralPath $fixture) -and [IO.Path]::GetFullPath($fixture) -ne (Join-Path $PSScriptRoot 'test-vehicle-button-input.cpp')){Copy-Item -LiteralPath $fixture -Destination $PSScriptRoot}
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $StageRoot -OutDir $OutDir -Sources @('test-vehicle-button-input.cpp')