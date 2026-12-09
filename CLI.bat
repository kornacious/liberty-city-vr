@echo off
setlocal
if exist "%~dp0out\cli-windows\LibertyCli.exe" (
  "%~dp0out\cli-windows\LibertyCli.exe" %*
  exit /b %errorlevel%
)
where dotnet >nul 2>nul
if errorlevel 1 (
  echo Install the .NET 10 SDK or publish the Windows CLI to out\cli-windows. 1>&2
  exit /b 127
)
dotnet run --project "%~dp0tools\cli\LibertyCli.csproj" -c Release -- %*
exit /b %errorlevel%
