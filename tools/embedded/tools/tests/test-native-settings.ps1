param(
 [string]$KitRoot=(Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('lcvr-native-settings-'+[guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$vrDir=Join-Path $KitRoot 'overlay/src/skel/android'
$source=[IO.File]::ReadAllText((Join-Path $vrDir 'vrdebug.cpp'))
foreach($extra in @('VrMenuEnums.h','VrDebugInternal.h')){$ep=Join-Path $vrDir $extra;if(Test-Path -LiteralPath $ep){$source+="`n"+[IO.File]::ReadAllText($ep)}}
$pieces=[Collections.Generic.List[string]]::new()
foreach($match in [regex]::Matches($source,'(?ms)^enum eVr\w*MenuItem \{.*?^\};')){$pieces.Add($match.Value)}
$policy=[regex]::Match($source,'(?ms)^(?:static )?bool\r?\nIsFrontendMenuItemVisible\(.*?^\}')
if(-not $policy.Success){throw 'Missing frontend visibility policy'}
$pieces.Add($policy.Value)
$normalize=[regex]::Match($source,'(?ms)^(?:static )?void\r?\nNormalizeMenuSelection\(.*?^\}')
if(-not $normalize.Success){throw 'Missing production selection guard'}
$pieces.Add($normalize.Value)
$feedback=[regex]::Match($source,'(?ms)^(?:static )?void\r?\nPlaySharedSettingsFeedback\(.*?^\}')
if(-not $feedback.Success){throw 'Missing production Settings sound feedback'}
$pieces.Add($feedback.Value)
$renderer=[IO.File]::ReadAllText((Join-Path $KitRoot 'overlay/src/core/QuestNativeSettings.cpp'))
$renderer=[regex]::Replace($renderer,'(?m)^#include [^\r\n]+\r?\n','')
$pieces.Add($renderer)
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'native-settings-production.inc'),($pieces -join "`n"),[Text.UTF8Encoding]::new($false))
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $KitRoot -OutDir $OutDir -Sources @('test-native-settings.cpp')
if($LASTEXITCODE -ne 0){throw 'Native settings checks failed'}
