param(
    [Parameter(Mandatory=$true)][string]$StageRoot,
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('lcvr-ped-damage-' + [Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
# Compile the actual patched damage-record function with small entity adapters.
$physical=[IO.File]::ReadAllText((Join-Path $StageRoot 'src/entities/Physical.cpp'))
$m=[regex]::Match($physical,'(?m)^void\s+CPhysical::SetDamagedPieceRecord\([^)]*\)\s*\{')
if(-not $m.Success){throw 'Missing production damage-record function.'}
$end=$m.Index+$m.Length;$depth=1
while($depth -gt 0 -and $end -lt $physical.Length){
    if($physical[$end]-eq'{'){$depth++}elseif($physical[$end]-eq'}'){$depth--};$end++
}
if($depth-ne0){throw 'Unterminated production function.'}
$function=$physical.Substring($m.Index,$end-$m.Index)
foreach($mode in @('fixed','legacy')){
    $prefix=if($mode-eq'fixed'){"#define FIX_BUGS`n"}else{''}
    [IO.File]::WriteAllText((Join-Path $PSScriptRoot 'ped-vehicle-damage-production.inc'),$prefix+$function,[Text.UTF8Encoding]::new($false))
    & (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $StageRoot -OutDir ($OutDir+'-'+$mode) -Sources @('test-ped-vehicle-damage.cpp')
    if($LASTEXITCODE-ne0){throw "Pedestrian vehicle damage fixture failed: $mode"}
}