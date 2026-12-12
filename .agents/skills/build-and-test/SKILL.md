---
name: build-and-test
description: >-
  Use when compiling Liberty City VR, running C++ host tests, .NET manager tests,
  fuzz/modelsets/vehicle-editor/Java tests, building Windows or Linux PCVR targets,
  or cleaning old workplace build directories. Provides quiet, token-efficient commands.
---

# Build & Test Runbook (Token-Efficient)

Prefer the prebuilt CLI wrapper (`.\CLI.bat` on Windows, `./CLI.sh` on Linux) over `dotnet run --project tools/cli` whenever `out/cli-windows/LibertyCli.exe` (or `out/cli-linux/LibertyCli`) exists.

## 1. Fast Quiet Test Commands

All `test` subcommands default to **quiet mode**: full output goes to `out/test-logs/`, and stdout prints only a compact pass/fail summary (plus failure excerpts on error). Pass `--verbose` only when full logs are needed.

```text
CLI.bat test fast                       # patch-status + manager + host + fuzz
CLI.bat test host                       # standalone C++17 tests (out/host-tests)
CLI.bat test host -f weapon             # filtered CTest regex (builds matching targets only)
CLI.bat test manager                    # .NET xUnit suite (tools/manager/tests)
CLI.bat test manager -f Pcvr            # filtered xUnit suite (--no-build supported)
CLI.bat test fuzz                       # C++ parser fuzz smoke harnesses
CLI.bat test modelsets                  # xbox-convert self-tests
CLI.bat test vehicle-editor             # headless placement/speedometer tests
CLI.bat test java                       # standalone Java provider/variant checks
CLI.bat test patches --re3 <re3-dir>    # patch-status + clean git apply check
```

## 2. Direct CMake Presets

Portable `CMakePresets.json` files are provided for `tools/tests` (`host-tests*`), `tools/fuzz` (`fuzz-tests*`), `tools/modelsets` (`modelsets-tests*`), `tools/vehicle-editor` (`vehicle-editor-headless*`), and `overlay/desktop` (`windows-pcvr-dev`, `linux-pcvr-dev` for persistent cached PCVR builds). Machine-local overrides belong in gitignored `CMakeUserPresets.json`.

```text
cmake -S tools/tests --preset host-tests
cmake --build --preset host-tests
ctest --preset host-tests -R <regex>
```

Compiler caching (`sccache` or `ccache`) is auto-enabled by `overlay/cmake/LibertyBuildOptions.cmake` (`LIBERTYVR_COMPILER_CACHE=AUTO`).

## 3. Target Builds (Default: Host-Native PCVR)

- **Headless PCVR build only** (add `--quiet` to log to `out/build-logs/` and print only summary/errors):
  `CLI.bat build-pcvr --build-only --quiet`
- **PCVR build with Vulkan GPU / audio tests**:
  `CLI.bat build-pcvr --build-only --quiet --gpu-tests --audio-tests`
- **Refresh prebuilt local CLI binary** after changing `tools/cli` or `tools/core`:
  `dotnet publish tools/cli/LibertyCli.csproj -c Release -r win-x64 --self-contained false --no-restore -o out/cli-windows`
  (Drop `--no-restore` if package references changed.)
- **Environment check**:
  `CLI.bat dev doctor`

## 4. Workplace Pruning & Search Hygiene

- Prune old timestamped build/snapshot trees without touching `re3-public-*`, `.tools`, `.android-sdk`, `.sccache`, saves, or installed apps:
  `CLI.bat dev clean-workplace --keep 3 --dry-run`
  `CLI.bat dev clean-workplace --keep 3`
- Use `rg` and `fd` for codebase searches. Never recursively scan the external workplace (`LCVRBuild`) — inspect `patches/`, `overlay/`, `librw/`, and `tools/` in the repository instead.
- Embedded regression scripts (e.g., `test-current-sources.ps1`) live as real files under `tools/embedded/` and are embedded into `LibertyCore`; list runnable entries via `CLI.bat tool --list`.
