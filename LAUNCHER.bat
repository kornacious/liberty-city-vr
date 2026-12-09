@echo off
setlocal
set "ROOT=%~dp0"
if exist "%ROOT%out\launcher-windows\LibertyVRLauncher.exe" (
  start "" "%ROOT%out\launcher-windows\LibertyVRLauncher.exe" %*
  exit /b 0
)
if exist "%ROOT%Setup\LibertyVRLauncher.exe" (
  start "" "%ROOT%Setup\LibertyVRLauncher.exe" %*
  exit /b 0
)
if exist "%ROOT%tools\manager\bin\Release\net10.0\LibertyVRLauncher.exe" (
  start "" "%ROOT%tools\manager\bin\Release\net10.0\LibertyVRLauncher.exe" %*
  exit /b 0
)
rem Build once in a hidden PowerShell process and launch the WinExe detached so no console window lingers.
set "LCVR_LAUNCHER_ARGS=%*"
start "" powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -Command ^
  "$root = '%ROOT%'.TrimEnd('\'); $proj = Join-Path $root 'tools\manager\LibertyVRLauncher.csproj'; $exe = Join-Path $root 'tools\manager\bin\Release\net10.0\LibertyVRLauncher.exe'; & dotnet build $proj -c Release | Out-Null; if ($LASTEXITCODE -eq 0 -and (Test-Path $exe)) { $argStr = $env:LCVR_LAUNCHER_ARGS; if ([string]::IsNullOrWhiteSpace($argStr)) { Start-Process -FilePath $exe -WorkingDirectory $root } else { Start-Process -FilePath $exe -ArgumentList $argStr -WorkingDirectory $root } } else { Add-Type -AssemblyName PresentationFramework; [System.Windows.MessageBox]::Show('Could not build LibertyVRLauncher. Install the .NET 10 SDK or download a release kit.', 'Liberty City VR Launcher') }"
exit /b 0
