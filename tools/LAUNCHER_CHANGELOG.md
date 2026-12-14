# Liberty City VR Setup & Launcher Changelog

Setup and Launcher releases (`launcher-v*.*.*`, tracked in `tools/LAUNCHER_VERSION`)
are versioned and published independently from Liberty City VR game releases
(`v*.*.*`, tracked in `overlay/VERSION`). Existing Installed Launchers can
self-update in **Configuration → Version & Update** without re-running Setup.

## 1.0.0

First decoupled Setup & Universal Launcher release (`launcher-v1.0.0`), targeting
Liberty City VR game releases **`v0.9.14` and newer**.

### Slim Offline Setup (`LibertySetup`)

- Rebuilt `LibertySetup` as a **100% offline**, self-contained `.NET 10`
  single-file executable for Windows x64 (`Liberty-City-VR-Setup-v1.0.0-win-x64.exe`)
  and Linux x64 (`Liberty-City-VR-Setup-v1.0.0-linux-x64`).
- Extracts its bundled Launcher runtime (`payload/launcher.zip`) and native helpers
  (`xbox-convert`, `7za.exe`/`7zz`, licenses/notices) into a temporary directory
  and automatically cleans up that temp directory on exit.
- Performs no network calls, no GitHub version checks, and no ADB headset checks;
  asks only for the starting platform (**PCVR**, **Standalone VR headset**, or
  **Both**), install location, Desktop shortcut, and optional auto-launch.

### Universal Installed Launcher (`LibertyVRLauncher`)

- Evolved the installed Launcher (`LauncherMode.Installed`, isolated via
  `launcher/launcher-profile.json` and `launcher/config/settings.json`) to manage
  **both PCVR and Standalone Headsets** inside one organized root (`launcher/`,
  `tools/`, `pcvr/`, `standalone/`) without cross-version `%APPDATA%` bleed.
- Downloads and verifies **lean PCVR game archives** (`app/`, `port-files/`,
  `RELEASE-MANIFEST.json`) and GitHub's automatic **`Source code (.tar.gz/.zip)`**
  release archives (or local archive imports) directly inside the Launcher, with
  no local or remote Git checkout required.
- Added independent **Launcher Updates (`launcher-v1.0.0+`)** and **Game Releases
  (`v0.9.14+`)** management with optional `MIN_LAUNCHER_VERSION` compatibility
  enforcement.
- Added single-directory standalone build reuse (`standalone/build/`), cached
  ASTC/variant staging (`standalone/staging/`), **Clean Build Cache**, and
  non-destructive **Import / Migrate Existing PCVR Install**.
- Removed the Android APK in-game update-check toggle so locally built standalone
  APKs remain strictly offline without `android.permission.INTERNET`.

### Packaging, Tooling & Reliability Fixes

- Staged `vehicle_placements.bundled.ini` inside PCVR `port-files/` and guarded
  missing baselines when refreshing variant overlays.
- Kept 7-Zip auto-managed in Installed mode so full `7z.exe` handles `.rar`
  archives (such as Tri-Pack III) while bundled `7za.exe` handles `.7z` archives.
- Fixed managed `ffmpeg`/`ffprobe` discovery in `.tools/ffmpeg-*/bin/` when bare
  binaries are not on `PATH`.
- Allowed `Toolchain.DownloadFile` to overwrite existing cached `.sha256`/asset
  files cleanly during repeat installs.
