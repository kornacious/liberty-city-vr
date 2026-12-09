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

built_exe="$launcher_root/tools/manager/bin/Release/net10.0/LibertyVRLauncher"
if [ -x "$built_exe" ]; then
    stale=""
    if [ -d "$launcher_root/tools/manager" ] && [ -d "$launcher_root/tools/core" ]; then
        stale=$(find "$launcher_root/tools/manager" "$launcher_root/tools/core" -maxdepth 2 \
            \( -name '*.cs' -o -name '*.axaml' -o -name '*.csproj' \) -newer "$built_exe" -print 2>/dev/null | head -n 1 || true)
    fi
    if [ -z "$stale" ]; then
        exec "$built_exe" "$@"
    fi
fi

if ! command -v dotnet >/dev/null 2>&1; then
    printf '%s\n' 'Install the .NET 10 SDK or publish the Linux launcher to out/launcher-linux.' >&2
    exit 127
fi

dotnet build "$launcher_root/tools/manager/LibertyVRLauncher.csproj" -c Release
exec "$launcher_root/tools/manager/bin/Release/net10.0/LibertyVRLauncher" "$@"
