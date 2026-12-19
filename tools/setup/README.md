# Liberty City VR Setup

`LibertySetup` is a slim, **100% offline**, self-contained `.NET 10` single-file installer for Windows x64 (`Liberty-City-VR-Setup-<tag>-win-x64.exe`) and Linux x64 (`Liberty-City-VR-Setup-<tag>-linux-x64`).

## What Setup does

1. Extracts its bundled runtime and payload to a temporary directory on startup and **automatically cleans up that temp directory on exit**.
2. Performs **no network calls**, **no GitHub version checks**, and **no ADB headset checks**.
3. Asks only:
   - **Starting platform** (**Windows/Linux PCVR**, **Standalone VR headset**, or **Both**)
   - **Launcher install location** (for example `C:\LibertyCityVR` on Windows or `~/LibertyCityVR` on Linux) and optional separate **PCVR** (`app`, `data`, `user`) and **Standalone headset** (`source`, `build`, `apks`) storage folders
   - Whether to create a **Desktop shortcut** and **automatically start Liberty City VR Launcher** when finished
4. Installs the **Universal Liberty City VR Launcher** and essential bundled native helpers (`xbox-convert`, `7za.exe` / `7zz`, and third-party licenses/notices) into a clean, isolated directory layout:

```text
<InstallRoot>/
├── LAUNCHER.bat / LAUNCHER.sh    # Quick start wrapper
├── launcher/                     # Self-contained Universal Launcher + launcher-profile.json + config/ + logs/
├── tools/                        # Shared tools (bundled/, cache/launcher/, .downloads/, .tools/, .android-sdk/)
├── pcvr/                         # Default PCVR app/, data/, user/ (or custom PCVR folder)
└── standalone/                   # Default Standalone re3/, source/, build/, apks/, staging/ (or custom Standalone folder)
```

Everything after installation — downloading or importing PCVR release archives (`.zip` / `.tar.gz`), downloading or importing GitHub release source archives (`.tar.gz` / `.zip`) for standalone APK builds, preparing PC Classic / Original Xbox game assets, standalone ASTC / PCVR BC7 texture caching, radio conversion, curated & custom mods (Upstate Liberty / Tri-Pack III / `.zip`/`.7z`/`.rar` packages), saves/sync/migration, updates, and ADB deployment — is handled by **Liberty City VR Launcher**.

On Linux, Setup and Launcher need the X11, ICE, SM, and fontconfig libraries (via XWayland in a Wayland session): `libx11-6`, `libice6`, `libsm6`, `libfontconfig1` on Debian/Ubuntu, or `libx11`, `libice`, `libsm`, `fontconfig` on Arch/CachyOS.

## Build and package releases

Setup & Launcher releases (`launcher-v*.*.*`, tracked in `tools/LAUNCHER_VERSION` and [tools/LAUNCHER_CHANGELOG.md](../LAUNCHER_CHANGELOG.md)) are decoupled from Game releases (`v*.*.*`, tracked in `overlay/VERSION`). Build either track via `LibertyCli`:

```text
# 1. Decoupled Setup & Launcher release (default tag from tools/LAUNCHER_VERSION, e.g. launcher-v1.2.1)
CLI.bat create-installers --launcher --windows
# or both Windows & Linux:
CLI.bat create-installers --launcher --all

# 2. Lean PCVR Game release archive (default tag from overlay/VERSION, e.g. v0.9.17)
CLI.bat create-installers --pcvr --windows
# or both Windows & Linux:
CLI.bat create-installers --pcvr --all
```

Outputs (+ `.sha256` checksums) are written into `<workplace>/releases/<tag>`:

1. **Launcher Release (`launcher-v1.0.0+`):**
   - **Slim offline single-file Setup executable:** `Liberty-City-VR-Setup-v<ver>-win-x64.exe` / `Liberty-City-VR-Setup-v<ver>-linux-x64` (embedding self-contained `launcher.zip` + bundled `xbox-convert` and `7-Zip`).
   - **Launcher self-update archive:** `Liberty-City-VR-Launcher-v<ver>-win-x64.zip` / `Liberty-City-VR-Launcher-v<ver>-linux-x64.tar.gz` — used by Installed Launchers (both PCVR and Standalone-only) to self-update in place without touching game data or saves.
2. **Game Release (`v0.9.14+`):**
   - **Lean PCVR Game archive:** `Liberty-City-VR-<tag>-Windows-PCVR-x64.zip` / `Liberty-City-VR-<tag>-Linux-PCVR-x64-experimental.tar.gz` (`app/`, `port-files/`, and `RELEASE-MANIFEST.json`, without duplicating the Launcher runtime).
   - **Standalone headset builds** use GitHub's automatically generated `Source code (.tar.gz/.zip)` archive from the same `v*` GitHub Release entry (or a local `.tar.gz`/`.zip` import).
