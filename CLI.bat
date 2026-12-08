@echo off
setlocal
if exist "%~dp0out\cli-windows\LibertyCli.exe" (
  "%~dp0out\cli-windows\LibertyCli.exe" %*
  exit /b %errorlevel%
)
dotnet run --project "%~dp0tools\cli\LibertyCli.csproj" -c Release -- %*
exit /b %errorlevel%
