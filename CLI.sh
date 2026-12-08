#!/bin/sh
set -eu

cli_root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$cli_root"

if [ -x "$cli_root/out/cli-linux/LibertyCli" ]; then
    exec "$cli_root/out/cli-linux/LibertyCli" "$@"
fi

if ! command -v dotnet >/dev/null 2>&1; then
    printf '%s\n' 'Install the .NET 10 SDK or publish the Linux CLI to out/cli-linux.' >&2
    exit 127
fi

exec dotnet run --project "$cli_root/tools/cli/LibertyCli.csproj" -c Release -- "$@"
