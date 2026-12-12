param(
 [string]$KitRoot=(Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('lcvr-shared-settings-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$patchPath=Join-Path $KitRoot 'patches/01-re3-core-platform.patch'
if(-not(Test-Path -LiteralPath $patchPath)){$patchPath=Join-Path $KitRoot 'patches/01-re3-liberty-vr.patch'}
$patch=[IO.File]::ReadAllText($patchPath)
if($patch -notmatch 'QuestGameSettings::ServiceFrontendAudioFrame\(\)'){throw 'Shared frontend must service audio before returning'}
$source=[IO.File]::ReadAllText((Join-Path $KitRoot 'overlay/src/core/QuestGameSettings.cpp'))
$source=[regex]::Replace($source,'(?m)^#include [^\r\n]+\r?\n','')
$menu=[IO.File]::ReadAllText((Join-Path $KitRoot 'overlay/src/skel/android/vrdebug.cpp'))
$bridge=[regex]::Match($menu,'(?ms)^(?:static )?bool\r?\nServiceFrontendSettings\(.*?^\}')
if(-not $bridge.Success){throw 'Missing shared frontend bridge'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'shared-settings-production.inc'),$source+"`n"+$bridge.Value,[Text.UTF8Encoding]::new($false))
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $KitRoot -OutDir $OutDir -Sources @('test-shared-settings.cpp')
if($LASTEXITCODE -ne 0){throw 'Shared settings checks failed'}
