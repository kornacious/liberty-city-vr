param(
    [string]$KitRoot=(Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))),
    [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('lcvr-posture-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$source=[IO.File]::ReadAllText((Join-Path $KitRoot 'overlay/src/peds/VrBodyIK.cpp'))
if($source -notmatch '(?s)ApplyTrackedPosture\(ped,hier,mats,upperBody,visualBody,authoredDrop\);.*?CMatrix desiredWorld\[2\]'){
    throw 'Posture must be applied before tracked arm targets are solved.'
}
& (Join-Path (Split-Path -Parent $PSScriptRoot) 'Invoke-NativeTest.ps1') -KitRoot $KitRoot -FixtureDir $PSScriptRoot -OutDir $OutDir -Sources @('test-body-posture.cpp')
if($LASTEXITCODE -ne 0){throw 'Body posture regression failed.'}
