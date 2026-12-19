# Liberty City VR Launcher (`tools/manager`)

The Liberty City VR Launcher (`LibertyVRLauncher`, release track `launcher-v1.2.1`; see [Launcher changelog](../LAUNCHER_CHANGELOG.md#121)) is a .NET 10 **Avalonia 12.2.1** desktop
GUI application sharing `LibertyCore` (`tools/core`). It runs in two primary modes:

- **Universal Installed Mode (`launcher-profile.json` → `Mode: "Installed"`):** Deployed offline by the slim single-file `LibertySetup` installer with isolated configuration under `<InstallRoot>/launcher/config/`. Manages **both PCVR and Standalone Headsets** inside one organized folder (`launcher/`, `tools/`, `pcvr/`, `standalone/`) purely from **GitHub Release archives** (verified PCVR `.zip`/`.tar.gz` + GitHub automatic `Source code (.tar.gz/.zip)`) or local archive imports — without requiring a local or remote Git checkout. Includes optional non-destructive **Import / Migrate Existing PCVR Install**, single-build-directory reuse (`standalone/build/`), cached ASTC/variant staging (`standalone/staging/`), and a **Clean Build Cache** action.
- **Developer / Repository Mode (`LAUNCHER.bat` / `./LAUNCHER.sh` inside a Git checkout):** Tracks local Git checkouts, builds PCVR/Standalone/Vehicle Editor/Renderer Debug directly from source, and supports Tagged Releases or Bleeding Edge (`main` HEAD) switching.

- **Launcher Home**: Auto-checks GitHub updates on startup (decoupled **Launcher Releases ≥ `launcher-v1.0.0`** + **Game Releases ≥ `v0.9.14`** in Installed mode, or **Tagged Releases ≥ `v0.9.14`** / **Bleeding Edge `main` HEAD** in repo mode), switches cleanly between **PCVR** and **Standalone Headset** without layout shifts, tracks installed PCVR versions right next to the **Play** button, provides **Pre-Launch Assets & Mode** switchers (**PC Classic ↔ Original Xbox**, **Stock ↔ Upstate Liberty**, and standalone **Original ↔ ASTC Cache** textures, defaulting to ASTC Cache when available), and provides a unified **↻ Refresh Headset** action (APK version + downgrade guard, installed variants, active config, and Upstate status).
- **Configuration View**:
  - **Build & Install**: Focused build options (GPU/audio tests moved to `LibertyCli`; PCVR app/data/saves and SDL3/FFmpeg prefix are auto-managed). Automatically redirects to **Settings** with red per-field highlights if an enabled PC or Original Xbox game asset path is missing or invalid.
  - **Appearance**: Validates installed **PC Classic** / **Original Xbox** variants, switches Base Assets (`ModelSet`) and **Stock ↔ Upstate Liberty** mode before launching (preserving all unrelated `vr_settings.ini` keys), toggles and rebuilds standalone **ASTC Cache** (defaulting ON when cached) and PCVR **BC7 Cache** (`texture-cache-bc7.bin`, including mod & HD menu map textures), generates target-strict optional **HD pause-menu/LovePad maps** (2048×2048/tile for PCVR, 1024×1024/tile for Standalone), and provides a **Tri-Pack III** secondary tab on both Windows and Linux PCVR exposing all 10 in-game HD asset pack & vehicle options.
  - **Mods**: Locked curated layers with color-coded status pills and direct action buttons for **Upstate Liberty** and **Tri-Pack III**, plus a full **Custom Mod Manager** (`.zip`/`.7z`/`.rar` import with automatic `mod.json` wrapping, drag-and-drop load order, file-override conflict detection, unsafe `.asi` rejection, and SHA-256 diffed **PCVR ↔ Standalone Headset** transfer).
  - **Manage Music**: Full-height two-pane playlist editor and importer for both **PCVR** (`<PcvrData>/mp3`) and **Standalone Headsets**, with drag-and-drop track reordering, OS file drop to queue imports, auto-refresh on apply, and non-destructive **PCVR ↔ Headset** cross-platform music sync.
  - **Transfer & Saves**: Auto-resolves saves from the active PCVR install and connected Standalone Headset with isolated **Classic / Xbox** vs. **Upstate Liberty** profile switching, independent 9-slot occupancy & selection grids, side-by-side **ZIP Backup & Restore** (partial/full `.zip` export & import plus single `.b` save file import into the selected slot with overwrite confirmation) for both **PCVR** and **Standalone Headset**, **Headset ↔ PC** transfer, and optional manual **Folder / LAN Save Sync** (Newest Wins, Push, or Pull with checksum validation and automatic backups).
  - **Update**: In Installed mode, manages **Launcher Updates (`launcher-v1.0.0+`, forward-only upgrades + same-version Reinstall/Repair using `<InstallRoot>/tools/cache/launcher/` with GitHub Releases fallback)** and **Game Releases (`v0.9.14+`)** independently (enforcing optional `MIN_LAUNCHER_VERSION` compatibility checks). In Developer/Repo mode, lists eligible GitHub tags (**`v0.9.14` and newer**) plus **Bleeding Edge (`main` HEAD)**, checks out the chosen version safely, rebuilds, and restarts the Launcher automatically.
  - **Diagnostics**: OpenXR/Vulkan probes and redacted diagnostics bundle export.
  - **Settings**: Pinned **Game Assets** at the top with compact tool tabs below (including optional separate **PCVR Files Folder** and **Standalone Files Folder** roots in Installed mode, plus build completion audio/notification toggles) showing grayed-out auto-managed/detected paths instead of blank fields.

Use **`LAUNCHER.bat`** (Windows) or **`./LAUNCHER.sh`** (Linux) to open the GUI Launcher, or:

```text
dotnet run --project tools/manager/LibertyVRLauncher.csproj -c Release
```

For headless workflows, **Tools & Tests**, **Create Release Installers**, GPU/audio test
builds, privacy hooks, and developer commands, use **`CLI.bat`** / **`./CLI.sh`**
(`tools/cli/LibertyCli.csproj`):

```text
CLI.bat create-installers
CLI.bat tool --list
CLI.bat build-pcvr --gpu-tests --audio-tests
CLI.bat privacy install-hooks
CLI.bat dev doctor
```

## Windows PCVR

Windows PCVR defaults to the shared SDL3/FFmpeg backend. With the dependency
prefix left blank, **Build and install** builds the pinned SDL3 and FFmpeg
dependencies automatically at `repository/.cache/desktop-deps/windows` when
missing (using an installed MSYS2 with `make`/`diffutils`/`nasm`, or
automatically preparing pinned portable MSYS2 and NASM copies in the workplace
when tool downloads are enabled). A custom dependency prefix must already
contain a complete dependency build. You can also build dependencies manually
using the [desktop dependencies](../../overlay/desktop/README.md#dependencies)
script. The old backend remains a direct-CMake migration fallback.

### Linux PCVR

Select **Linux PCVR (experimental)** on a Linux x64 host. It shares the desktop
game, diagnostic, SDL3 window/input/audio implementation and FFmpeg decoding
with Windows. Linux has separate dependency-prefix, OpenXR source, install,
data and save settings; defaults use `workplace/linux-pcvr` and
`repository/.cache/desktop-deps/linux`. Target numbers in JSON requests remain
0 Quest, 1 Windows PCVR, with 2 added for Linux PCVR.

With the Linux dependency prefix left blank, Build and install builds the pinned
SDL3 and FFmpeg dependencies automatically when missing, reusing verified source
archives in `repository/.cache/desktop-deps`. Install the Linux development
prerequisites listed in [desktop dependencies](../../overlay/desktop/README.md#dependencies)
first. A custom dependency prefix must already contain a complete dependency build.

Build and install assembles fresh sources, builds Release, runs native checks
and publishes a versioned installation. Launch and diagnostics honor
`XR_RUNTIME_JSON` or XDG OpenXR runtime configuration without changing runtime
selection. Classic/Xbox and Upstate remain separate from Quest data/saves.
No desktop workflow installs an APK or invokes ADB. WiVRn and native X11 and
Wayland are acceptance targets; WSL compilation is not headset validation.

### Windows workflow

On a Windows x64 host, select **Windows PCVR** on **Build and
install**. Quest remains the default for existing settings. Changing targets
preserves unsaved options; Cancel discards them. The other headset asset/music,
repair and update actions remain Quest workflows. Update PCVR by building and
installing its target again; the **Update** page still updates official main and Quest.

For CMake (with CTest) and Ninja, the manager uses your configured **CMake** path,
system `PATH`, Android SDK's bundled CMake/Ninja, or automatically downloads and
extracts the pinned, SHA256-checked portable CMake (`3.31.11`) and Ninja (`1.13.2`)
into `workplace/.tools/cmake-3.31.11` and `workplace/.tools/ninja-1.13.2` when
pinned tool downloads are enabled. For the Windows C++17 compiler, the manager uses
`LLVM_MINGW_ROOT`, `x86_64-w64-mingw32-clang++` on `PATH`, or automatically
downloads and extracts the pinned, SHA256-checked portable `llvm-mingw` UCRT x64
toolchain (`20261202`) into `workplace/.tools/llvm-mingw-20261202` when pinned
tool downloads are enabled — no Visual Studio installation is required. The same
portable toolchain also allows cross-building Windows PCVR binaries and release
installers on a Linux x64 host (skipping native Windows CTest execution). For
Vulkan headers, loader library and `glslc`, the manager uses your configured
**Vulkan SDK directory**, an active `VULKAN_SDK` environment variable (or
installed system Vulkan headers/loader/`glslc` packages on Linux), or
automatically downloads and extracts the pinned, SHA256-checked portable LunarG
Vulkan SDK (`1.4.363.1`) into `workplace/.tools/vulkan-sdk-1.4.363.1` when
**Vulkan SDK directory** is blank and pinned tool downloads are enabled. On
Windows, extraction uses LunarG's `copy_only=1` core mode without modifying the
registry or system environment variables; a separate `glslc` path remains
optional. OpenXR uses the pinned, SHA256-checked 1.1.58 source loader and
includes its license notices. Choose a local complete OpenXR-SDK source
directory for offline builds, or allow the existing pinned download/cache
workflow.

The desktop build assembles fresh sources, compiles Release and always runs
CPU/CLI checks. **Build renderer debug viewer (slower build)** defaults off in
the manager to avoid compiling the extra viewer executables during normal PCVR
builds; enable it before using **Renderer debug viewer**. GPU and audio checks
are opt-in because they require an active Vulkan GPU/audio endpoint. Build only
skips installation and data preparation. It does not request Android licenses,
build an APK, or invoke ADB.

For a first playable install, select **Install PC variant**, **Install Original Xbox
variant**, or both in **Build and install**, and provide the enabled folder/ISO
paths. Leave both unchecked for an application-only update. Each complete source
is installed under `variants/pc` or `variants/xbox`; selection applies after restart.
An existing legacy PC data copy is preserved during migration. The default directories are separate:

| Contents | Default under workplace |
| --- | --- |
| Current executables, loader and notices | `windows-pcvr/app/current` |
| Archived builds | `windows-pcvr/app/versions/<build-id>` |
| Local prepared game data and preferences | `windows-pcvr/data` |
| Saves, audio cache and game diagnostics | `windows-pcvr/user` |
| Private assembled sources and build outputs | `windows-pcvr-builds/<build-id>` |

Custom app, data and save directories must be absolute, separate from each other,
retail data and source/build trees, and contain no linked paths. Data preparation
requires a new destination and writes its readiness marker last. If interrupted,
inspect the partial copy locally and select a new destination; nothing is erased
automatically. Routine installs reuse prepared data and refresh only authored port
assets. They preserve preferences, saves and previous versions. The new package is
assembled in the workspace and copied into a private incoming directory before
publication. Only after validation does the manager archive the old `current` and
promote the incoming package. Failed publication rolls back; interrupted publication
is recovered on the next installation attempt. Close the game before updating.
Existing `current.json` installations remain readable and migrate on the next
successful install, retaining all old versions. These
folders are local builds; no public binary package or Windows system installer is provided.

Both desktop targets use the same layout (substitute `linux-pcvr` on Linux).
Each new installed build includes `build-id.txt` and UTF-8 `pcvr-paths.ini`:

```ini
version=1
data=../../data
user=../../user
```

Paths are relative to the executable directory when on the same volume, absolute
otherwise. Archiving rebases these paths without changing their destinations.
Moving the whole workspace preserves relative paths. Explicit `--game-data` and
`--user-data` independently override the configuration. The normal game executable
selects the enabled Upstate engine, preserving package checks and separate saves.
Older binaries still require the manager or explicit path arguments.

The optional **Create/update desktop shortcut to current build** checkbox creates
a Windows `.lnk` or Linux `.desktop` file pointing at the stable current executable.
It defaults off and is disabled for build-only requests. A shortcut failure is a
warning after installation; leaving the option off leaves existing shortcuts alone.
Recreate the shortcut after moving the workspace to another location.

**PCVR diagnostics** checks the environment override (`XR_RUNTIME_JSON`) or active
x64 OpenXR registry runtime and its library, then runs Vulkan and XR session probes.
It never selects or changes the runtime. Connect through your PCVR software; an
ADB cable alone is insufficient. Missing headset, missing runtime/library, Vulkan
failure and probe timeout are reported separately. Probes time out after 60 seconds
and do not require game data. Passing them does not verify stereo presentation.

**Launch PCVR** checks the installed build, prepared data and runtime before
launching with the isolated data/save paths. The manager captures sanitized logs
and waits until the game exits. Quit in-game for a normal exit; Cancel forcibly
stops the game process. There is no manager-imposed playtime limit. The manager
can also run without build tools once the local package is installed.

The installed-version list reads `current` and `versions` from the configured app
root (the workspace default when blank). Selecting a build fills its executable,
data and save directories from its configuration; legacy entries use the configured
data/save paths and are labelled accordingly. Editing or browsing any launch path
clears selection. Refresh preserves manual paths. Launch overrides are saved
separately from the installation roots, so choosing an archive never redirects
future builds. JSON requests expose `PcvrDesktopShortcut`, `PcvrLaunchApp`,
`PcvrLaunchData` and `PcvrLaunchUser` in `Options`.

The game opens a desktop eye preview with ImGui controls and F1–F12 shortcuts,
plus focused keyboard/mouse and XInput gamepad input. See the
[preview controls](../../overlay/windows/README.md#desktop-preview-and-input).
Preview preferences are separate from Quest settings and stored in the PCVR user directory.
The optional **Quest profile** field selects a captured Quest rendering workload;
blank uses native PCVR. Restart to change profiles. `--benchmark-collect OUTPUT`
copies recent allowlisted diagnostics locally; `--benchmark-compare LEFT.run.csv
RIGHT.run.csv` reports matched workload checks and per-device measured timings.
See [benchmark workflow](../../docs/BENCHMARKS.md); desktop timings are not Quest estimates.
`--benchmark-inventory OUTPUT` compares local Quest/PCVR asset hashes;
`--benchmark-align-quest OUTPUT` creates a new verified Quest-aligned PCVR data/user
copy. Original data and saves are preserved; global launch paths remain unchanged.
These operations require local headset access and must never run against cloud
storage or publish original assets.

CLI callers use `--run BuildAndInstall REQUEST.json` with `Options.Target` set to 1 (Windows) or 2 (Linux) and
PCVR-specific flags `PcvrBuildOnly`, `PcvrBuildRenderDebug`, `PcvrGpuTests` and
`PcvrAudioTests`. `BuildOnly`, `Release`, `CopyGameData` and radio flags remain
Quest options. Select either or both `InstallPcVariant` / `InstallXboxVariant` and
provide `XboxIsoPath` for Xbox; PC uses `Settings.GameDirectory`. The old
`CopyGameData` and `PcvrPrepareData` flags are retained as PC-import aliases.
Use the same Settings object with `--run DiagnosePcvr REQUEST.json`
or `--run LaunchPcvr REQUEST.json`; launch optionally accepts `PcvrFrameLimit`
(0 means unlimited). Relevant settings are `VulkanSdk`, `PcvrShaderCompiler`,
`PcvrOpenXrSource`, `PcvrInstallDirectory`, `PcvrDataDirectory` and `PcvrUserDirectory`.
Old JSON requests without Target continue to build Quest.

Original Xbox installation is now part of **Build and install**, using the same
target selection as PC assets. The supported local ISO supplies a complete variant,
including scripts, gameplay data, animation and audio. It no longer installs an
overlay in `modern`. See the [asset guide](../../overlay/docs/QUEST_MODELSETS.md).

The vehicle editor shares authored templates across Quest/PCVR and keeps personal
overrides separate. Its bridge resolves manager PCVR paths and configured ADB;
see the [target transfer workflow](../vehicle-editor/README.md#quest-and-pcvr-targets).

## Actions

| Page | Configuration and behavior |
| --- | --- |
| Build and install | Select Quest standalone, Windows PCVR or experimental Linux PCVR. Quest retains debug/release APK builds, optional data/radio conversion and SDK consent. Windows builds Release with portable `llvm-mingw`/CMake/Ninja/Vulkan, runs checks, optionally prepares local data, and installs a versioned desktop build. Linux uses the native Linux toolchain and the same versioned layout (and can also cross-build Windows PCVR packages). |
| Release installers | Build GitHub release Setup kits (`Liberty-City-VR-<tag>-Windows-PCVR-x64.zip` and/or `Liberty-City-VR-<tag>-Linux-PCVR-x64-experimental.tar.gz`) with matching `.sha256` checksums from a clean checkout. On Windows x64, creates the Windows installer natively and can build the Linux installer via WSL x86_64; on Linux x64, builds the Linux installer natively and can cross-build the Windows x64 installer using portable `llvm-mingw` (UCRT) with PE64 import validation (native Windows runtime checks are skipped on Linux). Uses pinned 7-Zip `26.06` (`7za.exe` / `7zz`, license, and `7z2606-src.tar.xz`) when override fields are left blank and tool downloads are enabled. Headless CLI: `--run CreateInstallers REQUEST.json`. |
| Renderer debug viewer | Runs the desktop renderer with flycam controls or a batch scenario on Windows or Linux. See the [viewer guide](../../overlay/desktop/RENDER_DEBUG.md). |
| Launch PCVR | Validate installed files, prepared data and active runtime, probe Vulkan/OpenXR, then run the game with isolated saves. Quit in-game to return; Cancel stops the process. |
| PCVR diagnostics | Check the active x64 runtime manifest/library and run Vulkan and OpenXR session probes. Does not change runtime selection or require game assets. Each probe has a 60-second timeout. |
| Vehicle editor | Output folder and ZIP packaging. Configures CMake, builds the editor and its native test targets, runs CTest, installs and optionally packages. Includes the manager runtime for its device bridge. |
| Manage music | Browse headset music and file details. Select tracks, move entries up/down, or queue files for removal; Apply saves order/deletions and Cancel discards them. The import picker supports multiple files/folders, validation-only checks, and radio board export. Imports use ffprobe validation, duplicate hashes, and verified atomic commits. |
| Repair game files | Optional port `gamefiles` folder; otherwise obtains the pinned source. For legacy Quest data, repairs the allowlisted replacement text/frontend files. |
| Update | Dry run, build only, debug/release and SDK license consent. Verifies clean main, fetches official main, enforces version floor and asset requirements, fast-forwards without reset/stash, rebuilds the updated manager and updates only the APK. |
| Transfer save | Quest → PC or PC → Quest, checkbox multi-selection of slots 1–8 and Autosave, and PC save-folder browser. Validates every selected source and backs up destinations before writing, preserves save bytes and verifies Quest read-back. Native C# on Windows/Linux; requires ADB only. |
| Settings | Repository, workplace, retail folder, Android SDK, JDK, ADB, ffprobe, CMake, Vulkan SDK, PCVR tools/directories and optional auxiliary runtimes; pinned tool download preference. |
| Mods | Curated Upstate Liberty v1.1.2 for Quest, Windows PCVR or experimental Linux PCVR: validate a local `UL.7z` or download the pinned release, install, check status, enable, disable or delete mod files on the selected target. Requires installed 7-Zip (`7zz`/`7z`, or select its executable in Settings). |
| Tools and tests | Source authoring, placement transfer, capture analysis, RenderDoc export, archive utilities, HRTF generation, artwork, regression adapters and optional librw packaging tools. Legacy save-transfer modules are hidden; use Transfer save. |

The [curated mod guide](../../overlay/docs/QUEST_MODS.md) documents package handling
and the runtime protocol. Current APKs include a native Upstate engine adapter with
isolated engine limits and saves; headset gameplay/performance acceptance remains
experimental. Older APKs keep the package disabled until a compatible runtime
advertises support. Automatic enablement and re-enabling are gated by that
capability; Windows ASI binaries are excluded from device packages.

For PCVR, first build and install Windows PCVR and prepare its isolated data copy.
On **Mods**, select the Windows or Linux PCVR target, confirm the PCVR directories, and choose
**Install**. The package uses the same pinned archive and contains no Windows ASIs.
Close PCVR before installing, enabling, disabling or deleting a mod. Install enables
Upstate when the installed build includes the Upstate executable and its capability
record; older builds retain the package disabled until rebuilt. **Launch PCVR**
verifies the enabled package and selects the separate Upstate executable. The
native engine also verifies the pinned inventory before startup. Disable returns
launches to Classic/Xbox; delete removes only the managed mod payload. Base data,
archive cache and saves remain intact. Upstate saves use
`<PCVR user>/userfiles/upstate-liberty-1.1.2`, separate from Classic saves.
The 0.9.5 Release Candidate Windows playthrough covered the main story, all payphone missions
and the off-road missions with Upstate Liberty and Original Xbox assets enabled.
Linux PCVR awaits a native retest.

Headless example: `--run ManageMods REQUEST.json` with
`"Options":{"Target":1,"ModOperation":1,"ModId":"upstate-liberty","ModArchive":"C:\\Mods\\UL.7z"}`.
Use the same PCVR directory settings for Mods and Launch PCVR. `ModOperation:5`
validates and prepares the archive locally without accessing either game target.

Saved configuration lives in `%APPDATA%\LibertyCityVR\settings.json` on Windows
and `~/.liberty-city-vr/settings.json` on Linux. Action options are saved when
performed; SDK license acceptance must be explicit on each run. Shared settings
are saved with **Save**. Writes are atomic. A malformed configuration is reported
without silently replacing it. `LCVR_SETTINGS_DIR` or `--settings DIRECTORY`
selects a separate local configuration directory for testing.

The workplace defaults to `C:\LCVRBuild` or `~/LCVRBuild`, matching the old
tools. Keep it separate from the repository. Download caches, pinned source,
fresh build trees, model products, editor output and auxiliary snapshots are
kept there. Logs are under the configuration directory's `logs` folder.
The manager never persists device identifiers in settings or prints raw ADB
discovery/command output. Multiple eligible headsets require numbered selection;
headless runs require exactly one. Model queries have a deadline. An APK build
can succeed while deployment is skipped for missing ADB or an eligible device.
Signature/install failures stop without uninstalling or clearing application data.

The **Transfer save** page uses `GTA3sfN.b` in the chosen PC folder and the same
Quest slot N. Autosave uses `GTA3sfautosave.b` on PC and `autosave.b` on Quest.
Click or Space toggles a slot checkbox; Ctrl+A selects all nine. Its default PC
folder is `<workplace>/save-transfer/pc`. Existing
destinations are backed up under `<workplace>/save-transfer/backups` before
replacement. Close both games and other save-transfer tools first; the Quest
app is force-stopped and left stopped. Failed/interrupted Quest writes trigger
best-effort restoration with an independent recovery timeout. If the device
disconnects and recovery fails, the raw local backup remains available.
See [save transfer](../../overlay/tools/saves/README.md) for the supported format.

## Dependencies

See [NOTICE.md](NOTICE.md) for Avalonia, SkiaSharp, HarfBuzzSharp, and every locked transitive NuGet
package attribution, and the [root tools inventory](../README.md)
for tool roles, optional authoring packages and external licenses. FFmpeg and
FFprobe are user-installed external processes. Xbox extraction uses the native
XDVDFS reader plus librw/lzokay; extract-xiso and a downloaded HD pack are not needed.


Primary workflows run natively in C# and do not use the legacy script engines.
Build-tool downloads retain the original pinned versions and SHA256 checks:
Git for Windows 2.55.0.3, Temurin 21.0.11+10, Android command-line tools 15859902,
Gradle 8.13, Platform 35, Build Tools 34.0.0, NDK 27.2.12479018 and CMake 3.22.1.
Linux needs Git installed. Automatic portable tool downloads support x64;
other architectures need compatible configured tools. ffprobe is required for
music, and Linux model conversion needs a C++ compiler. The editor needs desktop
C++/OpenGL development tools (portable `llvm-mingw` UCRT x64 on Windows; C++, Ninja and X11/
GLFW dependencies on Linux). No game data is downloaded by the manager.

Auxiliary implementations and historical regression adapters live as real files
under `tools/embedded/` and are embedded into `LibertyCore` with their original
relative module names. They are **embedded modules, not C# rewrites**: the
selected module still needs Python 3, PowerShell 7 or Bash, plus any
tool-specific packages such as NumPy. Configure these executable paths in
Settings. Some original diagnostic/test adapters are platform-specific; exposing
them does not make their System.Drawing or PS2/Conan dependencies portable.

The host copies only Git-tracked public source into a fresh local workplace
snapshot and materializes the embedded modules there. It never copies untracked
retail data, saves, private build trees, caches or Git metadata. This preserves
relative imports, native test fixtures and authoring outputs for embedded tools. The desktop dependency builders and some newer test
scripts also ship as standalone files. Snapshots
and outputs remain local for inspection. Scripts referenced by Android itself
(the optional ASan wrapper) are generated only in the private assembled build.
Superseded script installers, the Vice City save converter and downloaded
HD-pack builder/tests have been removed from the resource. Build/update, repair,
music, save transfer and local retail ISO preparation use native C# services.
See the [tools audit](../README.md#removed-inherited-workflows).

## Command interface

`LibertyVRLauncher` (`tools/manager`) is the desktop Avalonia GUI (`--settings`, `--page`, `--profile`, `--mode`, `--install-root`).
Headless automation, privacy checks, maintainer commands, and auxiliary tools run through `LibertyCli` (`tools/cli`, `CLI.bat`, or `./CLI.sh`):

```text
dotnet run --project tools/manager -c Release -- --page Settings
dotnet run --project tools/cli -c Release -- --help
dotnet run --project tools/cli -c Release -- --list-tools
dotnet run --project tools/cli -c Release -- --tool tools/vehicle-editor/test_device_bridge.py -- -v
dotnet run --project tools/cli -c Release -- --privacy install-hooks
dotnet run --project tools/cli -c Release -- --dev doctor
```

Module names are resource identifiers; those paths need not exist on disk.
The old modules under `overlay/tools/saves/` have been removed. Use `--page TransferSave`,
`--page QuestToPc`, `--page PcToQuest` or the native `--run TransferSave` action.
Use **Tools and tests** to see parameters before running. Quote paths with spaces.
Device selection for auxiliary PowerShell tools with a Serial parameter is
injected locally by the manager; do not supply or share a serial argument.
Auxiliary tool outputs use the same sanitizing logger. Use the native manager
checks below to validate the active primary workflows.

For unattended native actions, pass `--run ACTION REQUEST.json`. The JSON has
`Settings` (shared `ManagerSettings` properties) and `Options` (`ActionOptions`).
For example, build only with an already installed SDK:

```json
{
  "Settings": {
    "Repository": "D:\\Projects\\GTAVR\\liberty-city-vr",
    "Workplace": "C:\\LCVRBuild"
  },
  "Options": { "BuildOnly": true }
}
```

## Build and verification

```text
dotnet build tools/LibertyTools.slnx -c Release -p:RestoreLockedMode=true
dotnet test tools/manager/tests -c Release --no-build
dotnet run --project tools/manager/tests -c Release -- --desktop
dotnet publish tools/manager/LibertyVRLauncher.csproj -c Release -r win-x64 --self-contained true -p:RestoreLockedMode=true -p:PublishReadyToRun=true -o out/launcher-windows
dotnet publish tools/manager/LibertyVRLauncher.csproj -c Release -r linux-x64 --self-contained true -p:RestoreLockedMode=true -p:PublishReadyToRun=true -o out/launcher-linux
```

Published platform binaries do not need an installed .NET runtime. Building the
Android application and updating the manager from source still need their listed
toolchains. Keep all generated binaries outside Git. No manager distribution
should contain an APK, original game data, saves or model packs.
