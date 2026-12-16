# Liberty City VR platform scope

Liberty City VR 0.9.15 Release Candidate is a GTA III VR project built on re3,
OpenXR and the bundled librw Vulkan renderer. Its official repository is
[kornacious/liberty-city-vr](https://github.com/kornacious/liberty-city-vr).

| Game target | Status | Current workflow |
| --- | --- | --- |
| Standalone Quest 3, Android ARM64 | Release candidate | Slim offline Setup installs the Universal Launcher; the Launcher downloads the release `Source code` archive (or uses a local checkout), assembles sources, builds the offline APK, and installs it locally over ADB. |
| Standalone Quest 2, Android ARM64 | Experimental installation, pending hardware validation | The Launcher builds the shared standalone APK and accepts Quest 2 for deployment. Launch, gameplay and performance await headset testing. |
| Standalone Pico 4, Android ARM64 (PICO OS 5.9+) | Experimental, initial hardware validation | The Launcher builds the shared standalone APK (`minSdk 29`, Khronos OpenXR loader, `pvr.app.type=vr`) and accepts Pico 4 for deployment. Maintainer testing on a personal Pico 4 device (PICO OS 5.13.8) confirmed clean launch with game data, eye-level flatscreen menus, Pico sRGB swapchain rendering, XR2 Gen 1 baseline defaults, completion of the first mission, and save reloading across restarts; full story progression and sustained performance benchmarks await further testing. |
| Standalone Pico 4 Pro, Android ARM64 (PICO OS 5.9+) | Experimental installation, pending hardware validation | The Launcher accepts Pico 4 Pro for deployment using the shared standalone APK and XR2 Gen 1 (Pico 4 / Quest 2) graphics defaults (90 Hz). Launch, gameplay and performance await headset testing. |
| Windows PCVR, x64, OpenXR + Vulkan | Release candidate | Slim offline Setup deploys the Universal Launcher (`launcher-v1.0.0+`), which downloads lean PCVR release archives (`v0.9.14+`) or builds from source, prepares isolated data/saves, launches, and runs runtime diagnostics. |
| Linux PCVR, x64, OpenXR + Vulkan | Experimental, pending native retest | Uses the same Universal Launcher and lean PCVR release layout, with native builds, separate data/save settings, and XDG runtime discovery. |

Windows and Linux currently host the manager and authoring tools. The desktop
vehicle placement editor is a non-VR tool. Neither establishes PCVR support.
The shared desktop build also includes a headset-independent
[renderer debug viewer](../overlay/desktop/RENDER_DEBUG.md), with flycam, ImGui
controls and batch camera-path rendering. Its measurements describe the desktop
device; native runtime validation must be reported separately for each host.
The `QUEST_*.md` filenames predate PCVR. The gameplay and asset guides also cover
the desktop games. Android storage, APK installation and ADB apply to standalone Android headsets (Quest and Pico).

The shared [desktop implementation](../overlay/desktop/README.md) uses SDL3 for
windows, input, Vulkan surfaces and audio output, plus FFmpeg audio decoding.
Windows and Linux reuse the same game, renderer, XR integration and spatial
mixer. Windows builds use the portable `llvm-mingw` (UCRT x64) toolchain on
either Windows or Linux hosts. Linux builds under WSL do not establish native
Linux VR support.

In 0.9.5 the maintainer completed the main story, all payphone missions and the
off-road missions on Windows PCVR with Original Xbox assets and Upstate Liberty enabled.
The reported mission blockers were fixed and the affected missions were completed.

Earlier native Linux PCVR validation was confirmed by the maintainer on 2026-11-14
using CachyOS and WiVRn: the game builds and launches, PC and Original Xbox
audio play correctly, and the first mission can be completed and saved.
This validates the tested configuration; other distributions, display backends,
runtimes, controllers, later missions and save loading need separate coverage.
A subsequent native Linux PCVR playtest confirmed clean audio in dense pedestrian
and vehicle traffic after the mixer fix. The shared mission progression fixes still await a native Linux retest.

The source kit includes a standalone
[desktop diagnostic executable](../overlay/desktop/README.md) for Windows and Linux. It compiles the same
librw Vulkan sources and shaders as Quest, uses shared stereo transforms, and
implements runtime/device negotiation, stereo diagnostic rendering and basic
controller grip/select actions. The separate game target reuses the re3
game loop, tracked VR interactions, menus and spatial audio mixer. Neither bundles game assets.

## Shared architecture and implementation

Keep all game targets in this repository, sharing re3 patches, VR gameplay,
menus, semantic input actions, librw Vulkan rendering, shaders and diagnostics.
Maintain reusable build/shader definitions
and common OpenXR frame, view and action handling from the Android integration.
Keep platform startup, logging, file paths, audio-device integration and optional
runtime extensions behind platform-specific boundaries.

The implemented sequence is:

1. Extract shared build, renderer and OpenXR functionality while keeping Quest working.
2. Bring up a Windows OpenXR/Vulkan stereo scene and tracked controller input.
3. Integrate the game, audio, local data paths, menus and VR interactions.
4. Extend the existing manager with explicit target selection, Windows toolchain
   checks, desktop installation/launch and OpenXR runtime diagnostics.
5. Add matched replay benchmarks and a desktop Quest compatibility profile;
   consider PC-specific graphics features after feature parity is validated.

The shared Vulkan/game source builds, logging/timing boundary, stereo math,
OpenXR game lifecycle/input and desktop diagnostic/game entry points are implemented.
Menus, New Game, tracking, music and clean engine/siren playback have been confirmed
through VirtualDesktopXR.
Manager target selection, Windows toolchain checks, versioned local installation,
launch and runtime diagnostics are implemented. Windows builds never invoke APK
installation or ADB. A desktop eye preview provides ImGui/F1–F12 display options
and focused keyboard/mouse/XInput input alongside VR controls; the user confirmed
the preview options and desktop controls work through VirtualDesktopXR. The
[Setup packaging workflow](../tools/setup/README.md#build-and-package-setup)
produces portable desktop kits. Captured Quest workload profiles and matched
replay reporting are implemented and validated with three completed runs on each
target, matching source/content/settings and no dropped recorder rows. PCVR
gameplay at 120 FPS was confirmed after correcting a headset optimizer limit;
see [benchmark workflow and limits](BENCHMARKS.md). Broader runtime/controller
compatibility and any fallback for unavailable Vulkan features need validation;
OpenXR alone does not establish support for every headset/runtime combination.

Standalone headsets (Quest / Pico) and both PCVR targets can install a complete Original Xbox base from the same
verified local conversion. The vehicle editor uses shared per-vehicle/modelset
templates with separate Quest/PCVR personal overrides, conflict-aware transfer
and live reload acknowledgements. See the [editor workflow](../tools/vehicle-editor/README.md#quest-and-pcvr-targets).

## Configuration, validation and compatibility

Keep host OS, game target and graphics/test profile as separate choices. Use
separate target build outputs and settings/save locations, with explicit save
transfer rather than shared writable saves. Preserve existing Quest application
IDs, storage paths, signing identities and manager configuration locations.
Existing checkout folders may retain their old names after the repository rename.

The Quest workload profile matches captured settings, output extent, MSAA and
benchmark stereo geometry with explicit platform-format and capability limits.
It reports actual execution-device measurements. Calibrated estimates and broader
capability emulation remain future work. A slowed desktop GPU
does not emulate Quest GPU architecture, drivers, memory behavior or thermals;
synthetic frame pressure and estimated timings must be labeled accordingly.
Measure Quest improvements on Quest and PCVR improvements on the tested PC/runtime.

Run target-appropriate compilation and automated checks when implementation
changes. Continue Quest deployment rules in [AGENTS.md](../AGENTS.md); each
target's validation must be reported separately. All original game data stays
local, and personal device identifiers remain private on all targets.
