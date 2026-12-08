#!/bin/sh
set -eu

launcher_root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$launcher_root"

if [ -x "$launcher_root/out/launcher-linux/LibertyVRLauncher" ]; then
    exec "$launcher_root/out/launcher-linux/LibertyVRLauncher" "$@"
fi

if [ -x "$launcher_root/Setup/LibertyVRLauncher" ]; then
    exec "$launcher_root/Setup/LibertyVRLauncher" "$@"
fi

if [ -x "$launcher_root/tools/manager/bin/Release/net10.0/LibertyVRLauncher" ]; then
    exec "$launcher_root/tools/manager/bin/Release/net10.0/LibertyVRLauncher" "$@"
fi

if ! command -v dotnet >/dev/null 2>&1; then
    printf '%s\n' 'Install the .NET 10 SDK or publish the Linux launcher to out/launcher-linux.' >&2
    exit 127
fi

dotnet build "$launcher_root/tools/manager/LibertyVRLauncher.csproj" -c Release
exec "$launcher_root/tools/manager/bin/Release/net10.0/LibertyVRLauncher" "$@"
