# Liberty City VR Setup & Launcher Changelog

Setup and Launcher releases (`launcher-v*.*.*`, tracked in `tools/LAUNCHER_VERSION`)
are versioned and published independently from Liberty City VR game releases
(`v*.*.*`, tracked in `overlay/VERSION`). Existing Installed Launchers can
self-update in **Configuration → Version & Update** without re-running Setup.

## 1.2.1

Decoupled Setup & Universal Launcher release (`launcher-v1.2.1`), supporting
Liberty City VR game releases **`v0.9.14` and newer** (recommended for
**`v0.9.17`** features: isolated Quest Classic/Xbox vs. Upstate Liberty save
folders, standalone ZIP & single-file `.b` save backup/restore, standalone
**Rebuild ASTC** & 1024×1024 **HD Pause Map** generation, and mod-before-cache
installation ordering).

### Transfer & Saves — Standalone ZIP Backup/Restore, Single `.b` Import & Profile Isolation

- Added **ZIP Backup & Restore (Standalone Headset)** side-by-side with **ZIP
  Backup & Restore (PCVR)** (`Export Selected (.zip)`, `Export All (.zip)`,
  `Import from .zip…`), with checksum validation, Classic/Upstate profile
  enforcement, automatic backups, and byte-for-byte read-back verification with
  rollback on headset writes.
- Added **Import Save File (`.b`)…** to both PCVR and Standalone Headset ZIP
  Backup & Restore cards, visible only when **exactly one slot** is selected on
  that side. Imports any valid `.b` file into the chosen target slot regardless
  of source filename, validates Classic/Xbox vs. Upstate Liberty profile match,
  and shows a Yes/No overwrite confirmation dialog when the target slot is
  occupied.
- Separated PCVR and Standalone Headset slot selections (`Select All` / `Clear`
  per card), moved **Headset ↔ PC Transfer** into a full-width section between
  ZIP Backup & Restore and Folder / LAN Save Sync, and wired **Classic / Xbox**
  ↔ **Upstate Liberty** profile switching to refresh Standalone Headset slots
  automatically against `SaveProvider`'s profile-scoped URIs (`/slot/<N>` vs.
  `/upstate/slot/<N>`).

### Standalone Appearance — Rebuild ASTC & Target-Strict HD Pause Maps

- Added **Rebuild ASTC** / **Build ASTC Cache** on **Appearance → Standalone
  Headset** (`VariantInstaller.BuildAndDeployAstcForHeadsetVariantAsync`),
  encoding tiered ASTC textures locally (including Upstate Liberty, Quest HD
  pause maps, and compatible custom mods) and pushing `texture-cache-astc.bin`
  with SHA-256 verification.
- Added **HD Pause Map (Standalone)** status detection and generation/regeneration
  on **Appearance → Standalone Headset** (`HdMenuMapGenerator.GenerateForQuestAsync`),
  pushing `menu_map_quest.txd` / `menu_map_upstate_quest.txd` to the headset
  and refreshing the active variant's ASTC cache when present.
- Made `generate-hd-menu-maps.py` target-strict (`--target pcvr|quest|all`):
  PCVR generates only the **2048×2048/tile** variant, while Standalone generates
  only the **1024×1024/tile** variant.

### Mod-Before-Cache Installation Ordering

- Reordered PCVR (`PortablePcvrSetup`, `PcvrPortableUpdater`, `PcvrWorkflow`)
  and Standalone Quest (`Workflows`) installations so **Tri-Pack III** and
  **Upstate Liberty** are installed/prepared **before** PCVR BC7 and Quest ASTC
  texture cache encoding, ensuring newly installed mod textures are included in
  a single cache pass.

## 1.2.0

Decoupled Setup & Universal Launcher release (`launcher-v1.2.0`), supporting
Liberty City VR game releases **`v0.9.14` and newer** (recommended for
**`v0.9.16`** features: Linux PCVR Tri-Pack III, mod & HD menu map texture
caching, separate PCVR/Standalone storage folders, local Launcher repair cache,
and build completion audio/notifications).

### Separate PCVR & Standalone Storage Folders

- Added optional separate storage root configuration for **PCVR** (`app/`,
  `data/`, `user/`) and **Standalone Headsets** (`re3/`, `source/`, `build/`,
  `apks/`, `staging/`) in both initial **`LibertySetup`** (collapsible
  **Separate PCVR & Standalone storage folders** section) and **Launcher →
  Settings → Common Tools & General** (`PcvrRoot` / `StandaloneRoot` in
  `launcher-profile.json`, defaulting to `<InstallRoot>/pcvr` and
  `<InstallRoot>/standalone` when unset).
- Added overlap/symlink/drive-root validation across Setup and Settings, quick
  **Open PCVR Folder** / **Open Standalone Folder** shortcuts, same-volume
  atomic staging in `PcvrPortableUpdater` so cross-drive PCVR installs and
  updates move cleanly, and automatic preservation of custom roots across
  decoupled Launcher self-updates.

### Forward-Only Launcher Updates & Local Repair Cache

- Removed Launcher version rollback (`ReleaseUpdateChecker.CanInstallLauncherVersion`,
  `PcvrPortableUpdater`) so Launcher self-updates only allow **forward upgrades**
  (`>`) and **same-version reinstall / repair** (`==`).
- Added a self-contained local Launcher repair cache at
  `<InstallRoot>/tools/cache/launcher/` (populated by `LibertySetup` from
  `payload/launcher.zip` + `.sha256`, and refreshed/pruned on GitHub Launcher
  upgrades so only the current version is kept).
- Merged cached repair into the single **Reinstall / Repair** button under
  **Releases & Updates → LAUNCHER RELEASES** (with a **Cached** badge and
  offline availability): repairs verify the local cached archive first and
  automatically fall back to GitHub Releases if the cache is missing, invalid,
  or fails SHA-256 verification.

### Build / Install Audio Cues & System Notifications

- Added optional build and installation completion feedback
  (`BuildCompletionFeedback.cs`, embedded success/failure `.wav` chimes, and
  native Windows / Linux `notify-send` / `gdbus` / `kdialog` desktop
  notifications) with configurable toggles in **Settings**
  (`NotifyOnBuildComplete`, `PlaySoundOnBuildComplete`).

### Linux PCVR Tooling Parity, Mod Texture Caching & HD Menu Maps

- Extended **Tri-Pack III** installation, management, and pre-launch toggles to
  **Linux PCVR** alongside Windows PCVR (`PcvrTriPack.cs`,
  `prepare-tripack-pc.py`, Launcher Appearance & Mods).
- Extended **PCVR BC7** and **Quest / Pico ASTC** texture cache builders
  (`Bc7TextureCache.cs`, `AstcTextureCache.cs`, `VariantInstaller.cs`,
  `Workflows.cs`) to encode textures from **Upstate Liberty**, **Tri-Pack III**,
  custom mods, and optional **HD menu map TXDs**.
- Embedded `generate-hd-menu-maps.py` into `LibertyCore`
  (`HdMenuMapGenerator.cs`) with CLI (`hd-menu-maps`) and Launcher
  **Appearance** UI integration, automatic PCVR BC7 refresh, and preservation
  during legacy PCVR data migration.
- Fixed Linux PCVR tooling gaps (POSIX running-process guards,
  `linux-pcvr-builds` workplace pruning, target-aware error text) and clarified
  the standalone **Upstate Liberty** enable prompt to explain that every
  standard APK already includes Upstate support and only needs a one-time
  headset launch to register runtime capabilities.

## 1.1.0

Decoupled Setup & Universal Launcher release (`launcher-v1.1.0`), supporting
Liberty City VR game releases **`v0.9.14` and newer** (recommended for
**`v0.9.15`** features: Custom Mod Manager, PCVR BC7 Texture Cache, manual
Folder/LAN Save Sync, and upgraded Manage Music).

### Custom Mod Manager & PCVR ↔ Standalone Transfer (`Mods` tab & CLI)

- Added full **Custom Mod Manager** support (`ModPackageManager.cs`,
  `ArchiveExtractor.cs`, `LauncherWindow.CustomMods.cs`, and `LibertyCli` mod
  commands):
  - Import `.zip`, `.7z`, and `.rar` mod archives (or unpacked folders) with
    automatic `mod.json` wrapping for classic GTA III packs, `__MACOSX` junk
    stripping, and automatic asset classification (IMG, CLEO `.cs`, Lua `.lua`,
    FXT text, and PCVR-only `.dds` detection).
  - Drag-and-drop load-order priority management, enable/disable toggles,
    automatic file-override conflict warnings, and clean uninstall.
  - Locked curated layers (**Upstate Liberty**, **Tri-Pack III**) so managed
    curated mods cannot be overwritten or deleted as custom mods, plus strict
    rejection of unsafe Win32 `.asi` plugins and zip-slip path traversal.
- Added **PCVR ↔ Standalone Headset Mod Transfer** (`ModTransfer.cs`) with
  SHA-256 diffing and automatic platform compatibility filtering (preventing
  PCVR-only `.dds` mods from being pushed to standalone headsets).

### PCVR BC7 Texture Cache & Standalone ASTC Cache Defaults

- Added an automated native C# **PCVR BC7 Mode 6 Texture Cache** pipeline
  (`Bc7TextureCache.cs`, `RenderWareTextureDecoder.cs`) generating `LCVBC7_1`
  (`texture-cache-bc7.bin`) with alpha-weighted mipmap synthesis and exact
  alpha range metadata during PCVR asset preparation (`VariantInstaller.cs`).
- Added **BC7 Cache** toggles in **Appearance** (`PreLaunchAssets.cs`,
  `LauncherWindow.Appearance.cs`) alongside standalone **ASTC Cache**.
- Defaulted standalone **ASTC Cache** texture preference to **ON** when cached
  and renamed UI labels to **ASTC Cache** across Launcher Home and Appearance.

### Manual Folder / LAN Save Sync

- Added optional **Folder / LAN Save Sync** (`SaveSync.cs`,
  `LauncherWindow.MusicAndSaves.cs`, and `LibertyCli` support) with **Newest
  Wins**, **Push Local → Sync**, and **Pull Sync → Local** policies.
- Keeps **Classic / Xbox** and **Upstate Liberty** save profiles strictly
  isolated (`classic/` vs. `upstate/`), validates GTA III save checksums,
  enforces symlink safety, supports dry-run planning, and backs up overwritten
  slots before writing.

### Upgraded Manage Music & Setup UI

- Upgraded **Manage Music** (`LocalMusicLibrary.cs`,
  `LauncherWindow.MusicAndSaves.cs`) into a full-height two-pane playlist
  editor and importer supporting both **PCVR** (`<PcvrData>/mp3`) and
  **Standalone Headsets**:
  - Auto-refresh after applying changes, drag-and-drop track reordering, and
    OS file drag-and-drop to queue imports.
  - Idempotent safe track filenames across repeated syncs, SHA-256 duplicate
    detection, stale-revision guards, and non-destructive **PCVR ↔ Headset**
    cross-platform music synchronization.
- Resized the `LibertySetup` window (`SetupWindow.axaml`) to `926×884` for
  comfortable spacing without clipped controls.

### Dependencies & Verification

- Updated **Avalonia** (`Avalonia.Desktop`, `Avalonia.Themes.Fluent`) from
  `12.1.6` to `12.2.1`, `Microsoft.NET.Test.Sdk` from `17.13.0` to `18.13.0`,
  and `xunit.runner.visualstudio` from `3.0.2` to `4.0.2`.
- Added xUnit verification suites covering Custom Mod Manager & headset mod
  transfer (`ModPackageChecks`), BC7 Mode 6 codec & `LCVBC7_1` container
  generation (`Bc7TextureCacheChecks`), Folder/LAN Save Sync
  (`SaveTransferChecks`), and PCVR/Headset music library & sync (`MusicChecks`).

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
