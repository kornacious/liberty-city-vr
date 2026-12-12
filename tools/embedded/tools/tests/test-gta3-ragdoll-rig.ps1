param(
 [Parameter(Mandatory=$true)][string]$StageRoot,
 [string]$GameDataRoot='',
 [string]$OutDir=(Join-Path ([IO.Path]::GetTempPath()) ('gta3-ragdoll-rig-'+[guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
$ped=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/peds/Ped.cpp')).Replace("`r`n","`n")
$world=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/core/World.cpp'))
$game=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/core/Game.cpp'))
$entity=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/entities/Entity.cpp'))
if(-not $ped.Contains("#endif`n`n`t// Override both rigid PC frames and skinned Xbox/Mobile matrices.`n`tVrRagdoll::Apply(this);")){throw 'Rigid NPC presentation hook missing or skin-only.'}
$preRender=$ped.Substring($ped.IndexOf('CPed::PreRender(void)'))
if($preRender.IndexOf('VrRagdoll::Apply(this);') -gt $preRender.IndexOf('if(bBodyPartJustCameOff')){throw 'Ragdoll pose must precede native detached-head hiding.'}
if(-not $world.Contains('if(VrRagdoll::SkipBulletCollision((CPed*)e)) continue;')){throw 'Native bullet proxy exclusion missing.'}
if(-not $game.Contains('VehicleDeformation::Update();')){throw 'Offscreen deformation update missing.'}
if([regex]::Matches($entity,'VrRagdoll::GetBounds').Count -lt 3){throw 'Ragdoll entity centre/radius hooks missing.'}
if(-not $entity.Contains('VehicleDeformation::Release(this);')){throw 'Base entity must release private geometry before clump destruction.'}
# Exercise the actual native fall/evasion/getup callback chain as well.
function RecoveryDefinition([string]$name) {
 $match=[regex]::Match($ped,'(?m)^void\s+CPed::'+$name+'\([^)]*\)\s*\{')
 if(-not $match.Success){throw "Missing native recovery function: $name"}
 $end=$match.Index+$match.Length;$depth=1
 while($depth -gt 0 -and $end -lt $ped.Length){if($ped[$end]-eq'{'){$depth++}elseif($ped[$end]-eq'}'){$depth--};$end++}
 if($depth-ne0){throw 'Unterminated native recovery function.'}
 return $ped.Substring($match.Index,$end-$match.Index)
}
$definitions=@('SetFall','ClearFall','Fall','PedEvadeCB','PedGetupCB') | ForEach-Object { RecoveryDefinition $_ }
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'ragdoll-recovery-production.inc'),($definitions -join "`n"),[Text.UTF8Encoding]::new($false))
$getupDefinitions=@('SetGetUp','PedGetupCB') | ForEach-Object { RecoveryDefinition $_ }
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'ragdoll-getup-production.inc'),($getupDefinitions -join "`n"),[Text.UTF8Encoding]::new($false))
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'gta3-recovery-animations.inc'),[IO.File]::ReadAllText((Join-Path $StageRoot 'src/animation/AnimationId.h')),[Text.UTF8Encoding]::new($false))
$fight=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/peds/PedFight.cpp'))
if($fight.Contains('VrRagdoll::BeginFall(this);')){throw 'Vehicle callback bypasses centralized evasion/recovery admission.'}
$previous=$env:GTA3_TEST_GAME_DATA
try {
 if($GameDataRoot) { $env:GTA3_TEST_GAME_DATA=[IO.Path]::GetFullPath($GameDataRoot) }
 & (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $StageRoot -OutDir $OutDir -Sources @('test-gta3-ragdoll-rig.cpp','test-ragdoll-recovery.cpp','test-ragdoll-getup.cpp')
} finally { $env:GTA3_TEST_GAME_DATA=$previous }
