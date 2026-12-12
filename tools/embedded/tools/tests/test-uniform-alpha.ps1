param([string]$OutDir)
$ErrorActionPreference='Stop'
$kit=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$source=[IO.File]::ReadAllText((Join-Path $kit 'librw/src/vulkan/vkpipe.cpp'))
$match=[regex]::Match($source,'(?m)^selectAtomicAlphaPasses\(')
if(-not $match.Success){throw 'Missing production uniform-alpha selector'}
$brace=$source.IndexOf('{',$match.Index);$depth=1;$end=$brace+1
while($depth-gt0-and$end-lt$source.Length){if($source[$end]-eq'{'){$depth++};if($source[$end]-eq'}'){$depth--};$end++}
if($depth-ne0){throw 'Unclosed production uniform-alpha selector'}
$raster=[IO.File]::ReadAllText((Join-Path $kit 'librw/src/vulkan/vkraster.cpp'))
$bounded=[regex]::Match($raster,'(?ms)^bool32\r?\nrasterHasNormalizedAlpha\(.*?^\}')
if(-not $bounded.Success){throw 'Missing production normalized alpha texture proof'}
$setter=[regex]::Match($source,'(?m)^void setMaskedAlphaPassSkipEnabled\([^\r\n]+').Value
$getter=[regex]::Match($source,'(?m)^bool32 getMaskedAlphaPassSkipEnabled\([^\r\n]+').Value
if(-not $setter -or -not $getter){throw 'Masked-alpha toggle API missing'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'uniform-alpha-production.inc'),
    ($setter+"`n"+$getter+"`n"+$bounded.Value+"`nstatic uint32`n"+$source.Substring($match.Index,$end-$match.Index)),[Text.UTF8Encoding]::new($false))
$match=[regex]::Match($source,'(?m)^useOpaqueWorldPipeline\(')
if(-not $match.Success){throw 'Missing production opaque-world selector'}
$brace=$source.IndexOf('{',$match.Index);$depth=1;$end=$brace+1
while($depth-gt0-and$end-lt$source.Length){if($source[$end]-eq'{'){$depth++};if($source[$end]-eq'}'){$depth--};$end++}
[IO.File]::AppendAllText((Join-Path $PSScriptRoot 'uniform-alpha-production.inc'),
    ("`nstatic bool`n"+$source.Substring($match.Index,$end-$match.Index)),[Text.UTF8Encoding]::new($false))
# Exercise the ordinary lookup and its alpha/depth state. Other submission
# paths between these statements use their own independent test harnesses.
$alphaState=[regex]::Match($source,'(?s)const uint32 savedAlphaFunction = gstate.alphaTestFunction;.*?const bool profileAlphaTest = gstate.alphaTestFunction != ALPHAALWAYS;')
$lookup=[regex]::Match($source,'(?s)flushPendingCrossArray\(\);\s*VkPipeline pipeline = getPipeline\(shader,.*?;')
$restore=[regex]::Match($source,'gstate.zWriteEnabled = savedZWrite;\s*gstate.alphaTestFunction = savedAlphaFunction;\s*if\(pipeline == VK_NULL_HANDLE\)')
if(-not ($alphaState.Success -and $lookup.Success -and $restore.Success)){throw 'Missing ordinary atomic alpha/depth lookup or restoration'}
$lookupBody=$lookup.Value.Substring($lookup.Value.IndexOf('VkPipeline'))
$restoreBody=$restore.Value.Substring(0,$restore.Value.IndexOf('if(pipeline'))
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'opaque-world-pipeline.inc'),
    ($alphaState.Value+"`n"+$lookupBody+"`n"+$restoreBody),[Text.UTF8Encoding]::new($false))
$shader=[IO.File]::ReadAllText((Join-Path $kit 'librw/src/vulkan/shaders/rw_world.frag'))
foreach($rule in @('if(colour.a < reference)','else if(colour.a >= -reference)')){
    if(-not $shader.Contains($rule)){throw 'Shader alpha rules changed; update the differential coverage test'}
}
$skip=$source.IndexOf('if(!(alphaPasses&(1u<<gsPass)))continue;')
$foliage=[regex]::Match($source,'(?ms)^\s*if\(foliageCutout && masked && gsSplit &&.*?\+\+gAlphaBoundStats\.foliageFaintSkipped;\s*\}')
if(-not $foliage.Success -or $foliage.Index-ge$skip){throw 'Missing foliage pass decision before submission'}
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'foliage-alpha-production.inc'),$foliage.Value,[Text.UTF8Encoding]::new($false))
$state=$source.IndexOf('if((vehicleAlphaPass && wantsBlend && !vehicleSplit)')
if($skip-lt0-or$skip-ge$state){throw 'Empty-pass rejection must precede render-state changes'}
if(-not $source.Contains('(gsPass==firstGsPass?DrawProfile::Mesh:DrawProfile::Extra)')){
    throw 'The surviving faint half must count as the primary mesh pass'
}
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -OutDir $OutDir -Sources @('test-uniform-alpha.cpp')
if($LASTEXITCODE-ne0){throw 'Uniform alpha regression failed'}
