---
name: codebase-map
description: >-
  Use when locating subsystems, entry points, or key files across Liberty City VR
  (VR gameplay, OpenXR, Vulkan librw, audio, desktop/Android layers, .NET Launcher/CLI,
  or re3 patches) before running broad repository searches.
---

# Liberty City VR — Subsystem Map

Use this map to jump directly to the right directory or command instead of running broad scans. Note that `.rgignore` skips vendored/generated files (`overlay/vendor/`, `QuestHrtfData.inc`, `CHANGELOG.md`, `testreports/`) by default; pass `rg -u` if you explicitly need to search them.

## Core Engine & VR Port (`overlay/`, `librw/`, `patches/`)

| Subsystem | Location | Notes |
| :--- | :--- | :--- |
| **VR gameplay, weapons, IK, ragdoll, PDA** | `overlay/src/vr/` | `QuestWeaponVR.*`, `QuestPda{,Apps,Render}.cpp`, ragdoll, holsters, crouch, comfort, vehicle placement |
| **OpenXR session, input, compositor** | `overlay/src/xr/` & `overlay/android/app/src/main/cpp/` | Shared XR session/input helpers + Android OpenXR entry |
| **Shared desktop PCVR (SDL3 + FFmpeg + preview)** | `overlay/desktop/` | Shared by Windows and Linux PCVR (`overlay/windows/` forwards here; desktop CTests in `overlay/desktop/tests/`) |
| **Android / Quest Java & Gradle layer** | `overlay/android/app/src/main/java/com/libertyvr/quest/` | Scoped storage, `VariantFiles`, `PerfCaptureFiles`, save/music providers |
| **Audio & HRTF** | `overlay/src/audio/` | Spatial audio, AAudio/SDL3 mixer, `QuestHrtfData.inc` (generated) |
| **Rendering, HUD, particles, camera helpers** | `overlay/src/renderer/`, `overlay/src/control/`, `overlay/src/core/`, `overlay/src/peds/`, `overlay/src/vehicles/`, `overlay/src/save/` | Port-owned helpers compiled into assembled `re3` |
| **Android/VR skeleton & debug UI** | `overlay/src/skel/android/` | Modularized VR menu/API/profiler TUs (`vrdebug.cpp`, `VrMenuEnums.h`, `VrDebugInternal.h`, `VrMenuActions*.cpp`, `VrMenuPages*.cpp`, `VrSettingsPersistence.cpp`, `VrPublicApi.cpp`, `VrPdaBridge.cpp`, `VrDebugOverlayRender.cpp`, `VrRendererSettings.cpp`, `QuestProfiler{,Diagnostics}.cpp`) |
| **Vulkan RenderWare backend & GLSL shaders** | `librw/src/vulkan/` & `librw/src/vulkan/shaders/` | Pipelines, descriptors, suballocator, `vkim.cpp`, multiview shaders |
| **Shared CMake build options & toolchains** | `overlay/cmake/` | `LibertyBuildOptions.cmake` (`sccache`/ThinLTO/PCH), `llvm-mingw-x64.cmake` |
| **Project documentation** | `docs/` | `BUILDING.md`, `BENCHMARKS.md`, `PERFORMANCE.md`, `PLATFORMS.md`, `RELEASING.md` |
| **Upstream `re3` diffs** | `patches/01..05-*.patch` | Inspect one file with `CLI.bat dev patch-show <file>` instead of reading full patches |

## .NET Tools, Launcher, Setup & Tests (`tools/`)

| Subsystem | Location | Notes |
| :--- | :--- | :--- |
| **Shared C# core library (`LibertyCore`)** | `tools/core/` | Subfolders: `Core/`, `Toolchain/`, `Assets/`, `Music/`, `Saves/`, `Pcvr/`, `Quest/`, `Installers/`, `Benchmarks/`, `Dev/` |
| **Embedded auxiliary scripts** | `tools/embedded/` | Real `.ps1`/`.py`/`.sh` files embedded into `LibertyCore` (`CLI.bat tool --list`) |
| **Headless CLI (`LibertyCli`)** | `tools/cli/` | `CliRunner.cs` (command dispatch), `CliMaintenance.cs` (`test`, `dev patch-show`, `dev clean-workplace`, quiet logs) |
| **Desktop GUI Launcher (`LibertyVRLauncher`)** | `tools/manager/` | Avalonia 12 UI + `ViewModels/` |
| **Guided Setup (`LibertySetup`)** | `tools/setup/` | Avalonia setup wizard |
| **.NET xUnit test suite** | `tools/manager/tests/` | Run quietly with `CLI.bat test manager [-f FILTER]` |
| **Standalone C++17 host tests** | `tools/tests/` | `unit/` (CTest), `extracted/` (stage-extracted fixtures/scripts), `java/`, `bench/`; run with `CLI.bat test host [-f REGEX]` |
| **Fuzz / Xbox converter / Vehicle editor** | `tools/fuzz/`, `tools/modelsets/`, `tools/vehicle-editor/` | Run with `CLI.bat test fuzz\|modelsets\|vehicle-editor` |

## Large Files — Avoid Whole-File Reads

Always search these with `rg -n` and read targeted line ranges (`StartLine`/`EndLine`):
- `patches/01..03-*.patch` (200–300 KB each) → prefer `CLI.bat dev patch-show <filename>`
- `overlay/src/skel/android/android.cpp` (~130 KB) & `overlay/src/vr/QuestWeaponVR.cpp` (~125 KB)
- `tools/tests/README.md` (~47 KB) → prefer `.agents/skills/build-and-test/SKILL.md`
