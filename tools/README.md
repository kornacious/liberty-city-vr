# Build, release and authoring tools

Use `LAUNCHER.bat` or `./LAUNCHER.sh` from the source-kit root. The launcher builds
Liberty City VR against the pinned GTA III **re3** source, not reVC. Original
Vice City VR/reVC credits describe the port's ancestry; they are not build inputs.
The interactive build/install page offers Quest, Windows PCVR and experimental Linux PCVR.
Windows uses portable `llvm-mingw` (UCRT x64), Ninja, CMake and Vulkan tools, with versioned local installation,
isolated game data/saves, launch and OpenXR diagnostics. Direct [Windows CMake
builds](../overlay/windows/README.md) and CLI source/data preparation remain available.
Public desktop binary packaging remains in [the platform roadmap](../docs/PLATFORMS.md).
PCVR launch can select a captured Quest workload profile. Local diagnostic
collection and matched replay comparison commands are described in
[BENCHMARKS](../docs/BENCHMARKS.md); desktop timings remain PC measurements.
See [BUILDING](../docs/BUILDING.md), [RELEASING](../docs/RELEASING.md) and the
[third-party inventory](../NOTICE.md).

| Workflow | Tools and libraries actually used |
| --- | --- |
| Launcher compilation and standalone publishing | .NET 10 SDK, MSBuild, NuGet, Avalonia 12.2.1 (`Avalonia.Desktop`, `Avalonia.Themes.Fluent`); self-contained publishes include the .NET runtime. See [launcher notices](manager/NOTICE.md). |
| Headless CLI (`tools/cli`, `LibertyCli`) | .NET 10 console app sharing `LibertyCore` for out-of-the-box Release Installers (`CLI.bat create-installers`), Tools & Tests, GPU/audio test builds, legacy Quest repair, privacy hooks, and maintainer commands. |
| Quest source assembly and APK | Git (portable MinGit on Windows if needed), re3, bundled librw, Temurin JDK 21, Gradle 8.13, Android Gradle Plugin 8.7.3, Android SDK/NDK, CMake, Ninja, Clang/LLVM, libc++, shaderc/glslc and SPIR-V tools; Khronos OpenXR loader and headers. |
| PCVR source build and local install | Native x64 C++ toolchain, CMake, Ninja, Vulkan tools, OpenXR loader, SDL3 and FFmpeg. See the [shared desktop build guide](../overlay/desktop/README.md). |
| Quest signing and local installation | JDK keytool, Android apksigner/zipalign and ADB; builder supplies their own private signing material. |
| Music metadata and station conversion | User-installed FFprobe and FFmpeg; metadata validation and AAC-LC/M4A encoding/decoding run as external processes. Neither executable is bundled or downloaded by the manager. See [custom radio](../overlay/docs/CUSTOM_RADIO.md). |
| Original Xbox ISO import | Native C# XDVDFS reader, CMake/Ninja, C++17, FFmpeg/ffprobe, bundled librw and MIT lzokay for LZO decompression. No extract-xiso, 7-Zip, Python, downloaded HD pack or texture compressor is required. See [converter notice](modelsets/TOOL_NOTICE.md). |
| Desktop vehicle placement editor | CMake/CTest/CPack, C++17 (portable `llvm-mingw` UCRT x64 on Windows, GCC/Clang on Linux), librw GL3, GLFW (3.3.8 fallback), Dear ImGui, ImGuizmo, stb and generated glad; platform OpenGL/window libraries. The transfer bridge uses Python 3. Quest transfer also requires ADB. See [editor guide](vehicle-editor/README.md). |
| Host regression and analysis tools | .NET manager checks; C++17 fixtures; Python 3, PowerShell 7 or Bash for retained embedded modules. Some checks need a freshly assembled re3 tree, JDK javac/java or NDK shader tools. See [test guide](tests/README.md). |
| HRTF table regeneration | Python 3, NumPy and locally supplied MIT KEMAR measurements; generated table is already included. |
| VR hand asset regeneration | UltimateXR MIT assets, external FBX2glTF, Python 3, Pillow and NumPy. Already baked meshes need none of these at runtime. |
| Artwork and GPU diagnostics | Windows System.Drawing for the embedded artwork utility; optional external RenderDoc/Meta Fork for captures. Only its MIT application API header is bundled. |

The retained IMG/TXD inspection, merge and injection utilities operate locally on
user-supplied files. The librw Conan/Premake/PS2 helpers belong to its upstream
multi-platform library; they are not Quest build prerequisites.

## Removed inherited workflows

The manager's native build/update/repair/music/save/ISO actions replace the old
script installers and root shell shortcuts. The old Vice City save converter
used a different binary layout and provider package. The downloaded Xbox Version
HD pack builder, its manifest, compressor binary/source and tests were retired
in favor of the local retail ISO importer. Those modules are no longer embedded
or selectable. No original game data was removed by this cleanup.

The five previously excluded test runners for developer culling, helicopter
bullets, model-set wheels, ragdoll visibility and vehicle drive-by, and their C++
fixtures, were removed because their adapters targeted missing modules, reVC
weapons/bikes or private historical snapshots. Their removal does not establish
coverage for those behaviors. Retained current-source tests, including known
adapter failures, remain explicit in [the test guide](tests/README.md).

Legacy CMake/Gradle options such as `MIAMIVR_DEV_TOOLS` and old environment
aliases remain for existing build configurations. Internal C++/GLSL code and
test adapters use `LIBERTYVR_DEV_TOOLS`. `Modern` model-set names and on-device
directories also remain as storage compatibility identifiers. Historical credits, changelogs and test reports keep
their original context. Runtime application/engine names and new signing examples
use Liberty City VR/re3.
