param(
    [string]$KitRoot = (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))),
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) ('lcvr-neo-rim-' + [Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference = 'Stop'
# Reuse the Manager's native compiler setup; compile the production header and
# the same scalar ramp included by both Vulkan vertex shaders.
$fixture = Join-Path $KitRoot ('.cache/neo-rim-' + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($fixture)
Copy-Item (Join-Path (Split-Path -Parent $PSScriptRoot) 'unit/test-neo-rim.cpp') $fixture
& (Join-Path (Split-Path -Parent $PSScriptRoot) 'Invoke-NativeTest.ps1') -KitRoot $KitRoot -FixtureDir $fixture -OutDir $OutDir -Sources @('test-neo-rim.cpp')
if ($LASTEXITCODE -ne 0) { throw 'Neo rim regression failed.' }
