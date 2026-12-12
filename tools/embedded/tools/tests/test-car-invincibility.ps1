param(
    [string]$StageRoot = (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('lcvr-car-invincibility-' + [guid]::NewGuid().ToString('N')))
)
# Exercise production vehicle protection ownership without game data.
$ErrorActionPreference = 'Stop'
$padPath = Join-Path $StageRoot 'src/core/Pad.cpp'
$pad = [IO.File]::ReadAllText($padPath)
$start = $pad.IndexOf('static bool gVrCarInvincibilityEnabled = false;')
$end = [regex]::Match($pad, '(?m)^static bool\r?\nIsVrCycleCarModel\(').Index
if($start -lt 0 -or $end -le $start) { throw 'Expected assembled Pad.cpp car invincibility implementation.' }
[IO.File]::WriteAllText((Join-Path $PSScriptRoot 'car-invincibility-production.inc'), $pad.Substring($start, $end - $start), [Text.UTF8Encoding]::new($false))
& (Join-Path $PSScriptRoot 'test-ragdoll.ps1') -KitRoot $StageRoot -OutDir $OutDir -Sources @('test-car-invincibility.cpp')
if($LASTEXITCODE -ne 0) { throw 'Car invincibility fixture failed.' }
Write-Host ('Pad.cpp SHA256: ' + (Get-FileHash -LiteralPath $padPath).Hash)
