# Local privacy checks

## Installer diagnostics

The Windows and Linux build, model-install and game-file repair tools keep ADB
device discovery local. Device menus show numbered model names. Target status
uses **personal Quest 3 device**, **personal Quest 2 device**, **personal Pico 4 device**, or **personal Pico 4 Pro device**. ADB output is captured and device identifiers
are replaced before console output, diagnostic logging or error reporting.
Windows logs use explicit sanitized messages rather than transcript headers,
which can include a private `-Serial` launch argument.

If several eligible devices are connected, use the manager's numbered target selection or connect only the intended headset. Never include identifiers in support reports.

Logs created by older versions are not rewritten. Keep those local and generate
a fresh diagnostic log with the updated tools when requesting support.

## Repository checks

Before committing or pushing from any new clone, run with the .NET 10 SDK:

```text
dotnet run --project tools/manager -c Release -- --privacy install-hooks
```

This configures the repository's tracked pre-commit, commit-msg and pre-push
hooks and remembers the .NET host locally. Existing custom hook paths
require review rather than being silently overwritten. Run installation again
after moving a clone or changing .NET installations.

The commit hooks inspect the complete staged tree and the proposed message.
The push hook checks all reachable file versions and commit/tag metadata for
the exact outgoing tips, including binary blobs. It also blocks publishing
local checkpoint refs. These checks reject Quest device serial patterns and
private Tailscale hostnames without printing matched content or filenames.

For other personal identifiers (such as Pico 4 / 4 Pro serials), put one private value per line in the local
Git metadata file `info/privacy-denylist` (normally `.git/info/privacy-denylist`).
Never commit that file or copy its contents into a shared command or report.
Values are checked case-insensitively. Store only intentional private values;
short or common words can block legitimate changes. Keep old repository
backups and replacement lists local, outside the published history.

Manual checks:

```text
dotnet run --project tools/manager -c Release -- --privacy staged
dotnet run --project tools/manager -c Release -- --privacy message PATH_TO_LOCAL_MESSAGE_FILE
dotnet run --project tools/manager -c Release -- --privacy history
dotnet run --project tools/manager/tests -c Release
```

The history command checks all local refs, which can include private checkpoint
history absent from the branch being pushed. A failed check prints no matched
values. Diagnose locally; share only sanitized counts and locations.

Hooks need installation in each clone, including cloud development clones.
They can be bypassed and do not replace review or a credential scanner such as
Gitleaks. They do not sanitize ADB output: capture device selection locally and
report only the approved headset labels, as required by AGENTS.md.
