# Release checklist

The **0.9.17 Release Candidate** covers Quest 3 and Windows PCVR. Pico 4 is
experimental with initial hardware validation (PICO OS 5.13.8: clean boot, first
mission completion, and save reload across restarts); Linux PCVR remains
experimental pending a native retest, and Quest 2 and Pico 4 Pro installations
await hardware validation. See
[the changelog](../CHANGELOG.md#0917--release-candidate) for changes since 0.9.16,
[Setup & Launcher changelog](../tools/LAUNCHER_CHANGELOG.md#121) for decoupled
`launcher-v1.2.1` changes, and
[platform scope](PLATFORMS.md) for gameplay validation.

Keep `overlay/VERSION` (which drives Android `versionName`, CMake project
versions, `VK_MAKE_VERSION` metadata, native/menu macros, and optional `MIN_LAUNCHER_VERSION`)
aligned for game releases (`v*.*.*`, minimum supported floor `v0.9.14`), and keep
`tools/LAUNCHER_VERSION` aligned for decoupled Setup & Launcher releases (`launcher-v*.*.*`,
minimum floor `launcher-v1.0.0`). Keep fallback defines in `overlay/src/vr/OculusVR.h` updated
when bumping game versions.

The local `liberty-city-vr-build` directory is a private development/build tree containing a
complete re3 checkout. **Never publish or archive that directory.** The public
release root is this `liberty-city-vr` repository only.

Before a tag or GitHub release:

1. Confirm `git diff --cached --name-only` contains no unexpected staged files.
2. Confirm the repository contains no APK/AAB/SO/DLL, signing key,
   `release-signing.properties`, game data, save, profiler CSV, log, prepared
   game variant, `.codex*`, `.claude`, `.agents`, `build`, `dist` or cache.
   Keep compiled installers in separately staged Setup release archives.
   Exclude host-generated test `.inc` files and local iteration reports;
   preserve authored librw shader/font includes and source regression tests.
3. Assemble from a clean public `mrxenginner/re3` `master` checkout at commit
   `b050e1cc63b1869e6b514ab2f1a00ef4969e0c84` into a new output directory.
4. Assemble a second time with git's line-ending conversion switched off, which
   is how every builder outside Git for Windows runs:

   ```powershell
   $env:GIT_CONFIG_SYSTEM = "<path to an empty file>"
   $env:GIT_CONFIG_GLOBAL = "<path to an empty file>"
   ```

   Git for Windows ships `core.autocrlf=true` in its system config, and that
   rewrites patch line endings during `git apply`. A patch that only works
   because of it fails for everyone else. Each hunk must carry the line endings
   of the file it targets as re3 stores it: every re3 source is LF except
   `premake5.lua`, which is CRLF.
   Compare both freshly assembled trees against the intended release sources,
   including the complete bundled librw and all overlay files. Do not replace
   newer source-kit changes with older files from a private build directory.
5. Build `:app:assembleDebug` from that new assembled tree with the toolchain
   listed in `BUILDING.md`. Do not treat an incremental `liberty-city-vr-build` build as the
   reproducibility test.
6. Inspect the generated APK locally. It should contain only application
   metadata/resources and the arm64 `liblibertyvr.so`, `liblibertyvr_classic.so`,
   `liblibertyvr_upstate.so`, `libc++_shared.so`, and Khronos OpenXR loader. Do not add the APK to this source repository.
7. Review [NOTICE.md](../NOTICE.md), [tools/README.md](../tools/README.md) and the
   manager and Setup lock files whenever dependencies change. Retain the actual
   .NET runtime, NuGet and native component license and notice files in each
   self-contained distribution. For Setup, include Avalonia and the target’s
   ANGLE or Linux native dependencies, plus SkiaSharp and HarfBuzzSharp notices.
   Use the pinned package metadata and the corresponding upstream license files
   when a restored package provides only a license identifier.
8. Publish the commit/tag only after reviewing the complete GitHub file list.
   Prepare the Windows x64 and Linux x64 [slim offline Setup executables and unified PCVR release archives](../tools/setup/README.md#build-and-package-releases)
   alongside GitHub's automatic source archive. Verify the single-file Setup installs the Universal Launcher cleanly and cleans up its temporary extraction folder on exit. Quest/Pico users build the standalone APK locally (strictly offline, without Android Internet permission) from the release source archive via the Launcher. Keep APKs, assembled re3, retail data, and prepared asset variants out of release attachments.

Use `LibertyCli` (`CLI.bat create-installers` / `./CLI.sh create-installers`) from a clean
source revision:
- **Decoupled Setup & Launcher release (`launcher-v1.0.0+`):** run
  `CLI.bat create-installers --launcher --windows` (or `--all`) to produce the slim offline
  single-file Setup executable (`Liberty-City-VR-Setup-v<ver>-<rid>`) and Launcher self-update
  archive (`Liberty-City-VR-Launcher-v<ver>-<rid>.zip/.tar.gz`) + `.sha256`. Tagging
  `launcher-v*.*.*` triggers `.github/workflows/release-launcher.yml` with `--latest=false`
  so GitHub's `/releases/latest` always remains on the latest game release.
- **Game release (`v0.9.14+`):** run `CLI.bat create-installers --pcvr --windows` (or `--all`)
  to produce the lean PCVR game archives (`Liberty-City-VR-<tag>-Windows-PCVR-x64.zip` and
  `Linux-PCVR-x64-experimental.tar.gz`) + `.sha256` without duplicating the Launcher runtime.
  Tagging `v*.*.*` triggers `.github/workflows/release.yml`.
On Windows x64, Linux artifacts can be built inside an x86_64 WSL distribution; on Linux x64,
Windows x64 artifacts can be cross-built with portable `llvm-mingw` (UCRT).
Verify the extracted executables and library resolution. Test the Windows
converter on a clean system without compiler tools or a system-wide VC++
redistributable. Document the Linux build baseline and any limits on runtime
testing. For source-build kits, stage the dependency manifest and attach its
matching desktop library archive.

For the Windows PCVR RC, build the desktop game and run its CTest checks on
Windows with the [desktop build workflow](../overlay/desktop/README.md). Record the
OpenXR runtime and gameplay coverage separately for each tested target.

The CLI assembles into a fresh output directory. Release signing fails unless
the builder supplies their own private keystore configuration. Build and test the
tools with `dotnet build tools/LibertyTools.slnx -c Release -p:RestoreLockedMode=true` and
`dotnet test tools/manager/tests -c Release --no-build`; verify the
self-contained Windows/Linux publishes outside version control. Run the native
privacy history check described in `tools/PRIVACY.md` before publishing. Embedded
auxiliary resources must contain source only, never game data or private values.
