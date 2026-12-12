param(
 [string]$KitRoot=(Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('lcvr-head-attachment-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$src=Join-Path $KitRoot 'overlay/src'
if(-not(Test-Path $src)){$src=Join-Path $KitRoot 'src'}
$ik=[IO.File]::ReadAllText((Join-Path $src 'peds/VrBodyIK.cpp'))
$native=[regex]::Match($ik,'(?ms)^static QuestHeadAttachment::Snapshot.*?(?=^bool\r?\nEnabled\(void\))').Value
$android=[IO.File]::ReadAllText((Join-Path $src 'skel/android/android.cpp'))
$final=[regex]::Match($android,'(?ms)^		CVector boneHead, boneRight, boneUp, boneForward;.*?(?=^#ifdef GTA_VR_WEAPONS)').Value
if(-not $native -or -not $final){throw 'Missing native head attachment production code.'}
if($android -notmatch 'if\(viewVehicle && !exactBoneCamera\)'){throw 'Vehicle calibration can override exact bone attachment.'}
if($ik -notmatch '(?s)void Apply\(CPed \*ped\).*?CaptureNativeCameraHead\(ped\);.*?if\(VrRagdoll::Owns'){throw 'Native head must be captured before IK or ownership guards.'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'head-attachment-native.inc'),$native)
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'head-attachment-final.inc'),$final)
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $KitRoot -OutDir $OutDir -Sources @('test-head-attachment.cpp')
if($LASTEXITCODE -ne 0){throw 'Native head attachment regression failed.'}
