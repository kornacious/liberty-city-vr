# Liberty City VR Setup

Use Setup on a Windows x64 or Linux x64 computer. A prebuilt PCVR kit installs
the desktop game on this computer. Standalone VR headsets (Quest / Pico) build the APK locally.
Source kits also support local PCVR builds. Bring
your own GTA III PC files (from Steam or the original CD version), Original Xbox US 1.0
disc image, or both.

1. Extract the entire Setup kit to a writable folder. On Windows, open
   `Setup/LibertySetup.exe` or use `SETUP.bat`. On Linux, open
   `Setup/LibertySetup`. Linux needs the
   X11, ICE, SM, and fontconfig libraries and uses XWayland in a Wayland session.
   If the window doesn’t open, use the package manager to install the missing
   libraries. On Debian or Ubuntu, the packages are `libx11-6`, `libice6`,
   `libsm6`, and `libfontconfig1`. On Arch or CachyOS, install `libx11`,
   `libice`, `libsm`, and `fontconfig`.
2. Choose **Standalone VR headset** for Quest 3, experimental Quest 2, or experimental Pico 4 / 4 Pro installation,
   or choose your computer’s **PCVR** target. Linux PCVR
   is experimental. For standalone headsets, enable Developer Mode / USB debugging, connect the headset by USB
   and accept the USB debugging prompt inside the headset. Select **Install Upstate
   Liberty** to add the map expansion. Enabling it may reduce performance on standalone headsets.
3. For PCVR, choose the installation folder on the target screen. Setup puts
   the game in `app`, prepared content in `data`, and saves, settings and logs
   in `user`. To copy from an earlier install, select its install root or app
   folder on the game files screen. Select your GTA III files and follow the
   checklist. Prebuilt PCVR kits need a working Vulkan driver and OpenXR
   runtime. The Windows game bundle is built with `llvm-mingw` (UCRT) with its
   C++/unwind/winpthreads runtime statically linked, so no separate Visual C++ redistributable is required.
   Prebuilt Setup fetches and verifies
   only the required port assets and uses FFmpeg and ffprobe for Xbox
   disc imports. Setup downloads verified FFmpeg tools when working executables
   are unavailable. Windows Setup release kits include a converter that runs
   without a C++ compiler, CMake or Ninja. If building PCVR from source, see the
   [desktop build prerequisites](../../overlay/desktop/README.md#dependencies).
   If you selected Upstate Liberty, choose the official v1.1.2 `UL.7z` or leave
   the archive field blank for the verified download.
   If a check fails, open **Setup help** and use **Check again** after resolving the item.
   If an Xbox image has all required files and reports the North American GTA III
   title and region but fails the retail US 1.0 fingerprint check, Setup offers
   **Continue with unverified ISO** or **Cancel**. Continue only if you trust the
   image. The import still requires successful conversion.
   For Quest, review Google's Android SDK license terms on the checklist and
   select the acceptance checkbox to enable **Install**.
4. Select **Install**. The first install can take a while. For PCVR, open the
   game in the install folder or create a desktop shortcut on the ready screen.
   You can move the complete folder and recreate its shortcut. For Quest, open
   Liberty City VR under Unknown Sources in the app library.
   If the headset installation is pending, connect or authorize the headset and retry.
   Use **Settings → Assets → Upstate Liberty** to enable or disable an installed
   mod. Fully quit and reopen the game to apply the change. Each engine keeps its
   own save profile.

Setup reads the existing manager’s configuration and applies help-page changes
for the current session. Reuse the same build folder and signing key on Quest
when reinstalling. Setup preserves your original files and uses the manager’s
existing install and save locations. The progress screen can open a local,
sanitized setup log if you need technical details.

On Linux, open **Setup help** and choose **Add Setup to app menu** to use the
Street Marker launcher. If you move the kit, use the button again to update the
launcher’s location.

Use the [Liberty City VR Launcher](../manager/README.md) (`LAUNCHER.bat` / `./LAUNCHER.sh`) for launching tracked PCVR versions, managing mods, custom radio music, saves/ZIP backups, updates, and build settings. Use [LibertyCli](../cli/LibertyCli.csproj) (`CLI.bat` / `./CLI.sh`) for headless commands, Tools & Tests, diagnostics, and release installer creation.

## Build and package Setup

The easiest way to build GitHub release Setup kits is via the out-of-the-box CLI command:

```text
CLI.bat create-installers
# or on Linux:
./CLI.sh create-installers
# or build both Windows & Linux kits:
CLI.bat create-installers --all
```

From a clean release checkout it builds and tests the portable PCVR game and Xbox converter, publishes self-contained `LibertySetup` and the Avalonia `LibertyVRLauncher`, stages pinned 7-Zip `26.06` (or custom supplied 7-Zip files) with licenses and source archive, and writes `Liberty-City-VR-<tag>-Windows-PCVR-x64.zip` and/or `Liberty-City-VR-<tag>-Linux-PCVR-x64-experimental.tar.gz` with matching `.sha256` checksums. On Windows x64, the Linux installer can be created directly via an x86_64 WSL distribution (with .NET 10 SDK, CMake, Ninja, C++, `tar`/`xz` and Linux SDL3/FFmpeg dev packages); on a Linux x64 host it builds the Linux installer natively and can cross-build the Windows x64 installer using portable `llvm-mingw` (UCRT).

You can also run [New-PcvrSetupRelease.ps1](New-PcvrSetupRelease.ps1) directly from a clean release
checkout, once on native Windows x64 and once on native Linux x64. Pass
`-ReleaseTag`, the Manager build settings JSON via `-SettingsFile`, the native
standalone 7-Zip executable, license and matching source archive via
`-SevenZip`, `-SevenZipLicense` and `-SevenZipSource`, and
`-OutputDirectory`. Use a separate workplace in the build settings. The
starter builds and tests the portable game and converter, publishes the .NET
tools, and creates a Windows ZIP or experimental Linux tarball for manual
upload. Both archives include the source kit for the Quest option.

From the checkout with the .NET 10 SDK, run
`dotnet run --project tools/setup -c Release --artifacts-path out/setup-local-build`.
Use a native Windows or Linux x64 host to verify its release build.

```text
dotnet publish tools/setup -c Release -r win-x64 --self-contained true -p:RestoreLockedMode=true -o out/setup-win-x64
dotnet publish tools/setup -c Release -r linux-x64 --self-contained true -p:RestoreLockedMode=true -o out/setup-linux-x64
```

For each release archive, start with the tracked files of the corresponding
source tag and put that target’s complete publish output in a top-level
`Setup/` folder. Keep the launchers at the archive root. Make
`Setup/LibertySetup` and `Setup/LibertyVRLauncher` executable before creating the Linux tarball. The Windows
kit is a ZIP. Include the runtime license and third-party notices described in
the [release checklist](../../docs/RELEASING.md). Each archive contains the installer
and source kit. A prebuilt PCVR kit also contains the matching desktop CMake
install under `PCVR/win-x64/app` or `PCVR/linux-x64/app`.

Run [Stage-SetupTools.ps1](Stage-SetupTools.ps1) on the native host for every
release kit. Pass the Release `xbox-convert` built from the same source revision,
the upstream standalone 7-Zip console executable (`7za.exe` from 7-Zip Extra
on Windows or `7zz` on Linux), and its license. The script tests the tools and
writes the SHA-256 manifests into `Setup/tools/<rid>`.

For a source-build kit, also pass the native SDL3/FFmpeg installation prefix
produced by `tools/desktop/build-deps`, the release tag, and a directory for
release assets. The script packages the prefix and writes the pinned download
entry into the kit. Attach the generated archive to that release alongside the
Setup kit. Preserve Linux library symlinks and executable modes in the tarball.
Assembled re3, original game files, prepared variants, and saves stay local.
