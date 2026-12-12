param(
 [string]$KitRoot=(Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))),
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('lcvr-train-transitions-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$fixture=Join-Path $KitRoot ('.cache/train-transitions-kit-'+[Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($fixture)
Copy-Item (Join-Path $PSScriptRoot 'test-vehicle-seat-recenter.cpp'),(Join-Path $PSScriptRoot 'test-head-attachment.cpp'),(Join-Path (Split-Path -Parent $PSScriptRoot) 'ragdoll-test-vector.h') $fixture
foreach($name in @('test-ragdoll.ps1','test-vehicle-seat-recenter.ps1','test-head-attachment.ps1')){
 $runnerPath=Join-Path $KitRoot ('tools/embedded/tools/tests/'+$name)
 if(-not (Test-Path $runnerPath)){throw "Missing embedded native test runner: $name"}
 $runner=[IO.File]::ReadAllText($runnerPath)
 if($name -eq 'test-vehicle-seat-recenter.ps1'){
  # Ensure the runner extracts the real hand visibility predicate alongside
  # the production train policy, native exit handoff and renderer tracking code.
  if(-not $runner.Contains('AreTrackedHandsEnabled')){
   $marker='$handPolicy = [regex]::Match'
   if(-not $runner.Contains($marker)){throw 'Seat runner hand-policy seam changed.'}
   $extra=@'
$handEnabled = [regex]::Match($weapons, '(?m)^bool AreTrackedHandsEnabled\(\).*').Value
if(-not $handEnabled){throw 'Missing production tracked-hands predicate.'}
$code += 'namespace OculusVR {' + "`n" + $handEnabled + "`n}`n"
'@
   $runner=$runner.Replace($marker,$extra+"`n"+$marker)
  }
 }
 [IO.File]::WriteAllText((Join-Path $fixture $name),$runner)
}
$patch=(Get-ChildItem (Join-Path $KitRoot 'patches') -Filter '*.patch' | Sort-Object Name | ForEach-Object { [IO.File]::ReadAllText($_.FullName) }) -join "`n"
if($patch -notmatch '(?s)ped->SetPosition\(posAfterExit\).*?veh->RemovePassenger\(ped\).*?OculusVR::FinishQuestXboxTrainExit\(ped, veh\)'){
 throw 'Exit heading handoff must run after native platform placement and passenger removal.'
}
& (Join-Path $fixture 'test-head-attachment.ps1') -KitRoot $KitRoot -OutDir ($OutDir+'-head')
& (Join-Path $fixture 'test-vehicle-seat-recenter.ps1') -StageRoot $KitRoot -OutDir ($OutDir+'-seat')
