# Liberty City VR — source build kit

> **0.9.17 Release Candidate covers Quest 3 and Windows PCVR. Linux PCVR, Quest 2, and Pico 4 / 4 Pro standalone targets are experimental.**
>
> Start with **Liberty City VR Setup** from the latest decoupled **`launcher-v*`**
> release (`Liberty-City-VR-Setup-v1.2.1-win-x64.exe` on Windows or
> `Liberty-City-VR-Setup-v1.2.1-linux-x64` on Linux; see
> [Setup & Launcher changelog](tools/LAUNCHER_CHANGELOG.md#121)). The slim offline installer
> deploys the **Universal Liberty City VR Launcher** (`launcher/`, `tools/`,
> plus configurable `pcvr/` and `standalone/` storage folders) and cleans up its temporary folder on exit. Inside the
> Launcher, download or import PCVR release archives (`v0.9.14+`, latest `v0.9.17`) or GitHub's
> `Source code` archive for standalone headset APK builds, and supply your legally
> owned GTA III PC files (Steam or original CD version) or Original Xbox US 1.0
> disc image. A source checkout can also start the Launcher directly with
> `LAUNCHER.bat` / `./LAUNCHER.sh` and the .NET 10 SDK.
>
> Downloads of portable build tools retain pinned SHA256 checks. SDK package
> installation requires explicit license consent. Game data comes only from
> your local GTA III PC files (obtained from Steam or the original CD version) or a supported Original Xbox US 1.0 disc image. Existing app data and saves
> are preserved; an incompatible Quest signing key stops APK installation.
>
> See the [Setup guide](tools/setup/README.md) for first-time setup. Open
> `LAUNCHER.bat` or `./LAUNCHER.sh` for the [Liberty City VR Launcher](tools/manager/README.md)
> (Avalonia desktop GUI), or `CLI.bat` / `./CLI.sh` for headless commands, tests,
> and automated builds.

> [!TIP]
> **[Join the Flat2VR Discord!][flat2vr-discord]** Development updates, player
> feedback, testing, and discussion of the mod take place there.

> [!NOTE]
> Liberty City VR can also be tracked on the official
> **[UnflatVR website][unflatvr]**. Huge thanks to the UnflatVR team for adding
> the project for shoutout and tracking!

[flat2vr-discord]: https://discord.com/channels/747967102895390741/1574137259706548284
[unflatvr]: https://unflatvr.com/game/quest/liberty-city-vr-kornacious/

Liberty City VR brings GTA III to VR using re3, OpenXR and the bundled librw
Vulkan renderer. The project covers **standalone Meta Quest 3**, **Windows PCVR**,
and experimental **Linux PCVR**, **Quest 2**, and **Pico 4 / 4 Pro** in one source repository:
[github.com/kornacious/liberty-city-vr](https://github.com/kornacious/liberty-city-vr).

| Target | Status in 0.9.17 Release Candidate |
| --- | --- |
| Quest 3 / Android ARM64 | Release candidate with finishable main missions. |
| Quest 2 / Android ARM64 | Experimental installation using XR2 Gen 1 baseline defaults. Launch, gameplay and performance await hardware validation. |
| Pico 4 / Android ARM64 (PICO OS 5.9+) | Experimental, initial hardware validation. Maintainer testing on a personal Pico 4 device (PICO OS 5.13.8) confirmed clean boot with game data, eye-level flatscreen menus, Pico sRGB rendering, XR2 Gen 1 baseline defaults, completion of the first mission, and save reloading across restarts; full story progression and sustained benchmarks await further testing. |
| Pico 4 Pro / Android ARM64 (PICO OS 5.9+) | Experimental installation using XR2 Gen 1 baseline defaults. Launch, gameplay and performance await hardware validation. |
| Windows PCVR / x64 / OpenXR + Vulkan | Release candidate. In 0.9.5 the maintainer completed the main story, all payphone missions and the off-road missions with Original Xbox assets and Upstate Liberty enabled. |
| Linux PCVR / x64 / OpenXR + Vulkan | Experimental. Earlier native CachyOS/WiVRn testing covered build, launch, PC/Xbox audio, first mission and saving. A later Linux playtest confirmed the crowded-scene audio fix. The mission fixes await a native retest. See [validation scope](docs/PLATFORMS.md). |

Manager/editor host support and PCVR game support are validated separately.
See [platform scope and roadmap](docs/PLATFORMS.md)
for the shared architecture and target boundaries, and [BENCHMARKS](docs/BENCHMARKS.md)
for the captured Quest workload profile.
Developers can build the [shared desktop game and renderer diagnostic](overlay/desktop/README.md).
The game uses separate local data/save directories; the diagnostic requires no game data.
In the manager, select **Windows PCVR** or **Linux PCVR** on the matching host under **Build and install**, then use
**Launch PCVR** or **PCVR diagnostics**. See the [PCVR manager workflow](tools/manager/README.md#windows-pcvr).
The game also opens a [desktop eye preview](overlay/windows/README.md#desktop-preview-and-input)
with ImGui/F1–F12 display controls and keyboard/mouse/PC gamepad input.
Captured Quest workload profiles and local matched replay comparisons are available;
see [benchmark setup and measurement limits](docs/BENCHMARKS.md).
Standalone and PCVR installations can use a complete PC files base (obtained from Steam or the original CD version) or an Original Xbox base. Install either or both, then
select **Appearance > Asset Source** and restart to switch. The Xbox base supplies its
own scripts, collision, animations, models, textures and audio. The [vehicle editor](tools/vehicle-editor/README.md#quest-and-pcvr-targets)
authors wheels, vehicle HUD/dashboard panels, radio/music and speedometer placement
using shared templates and separate Quest/PCVR personal overrides, with transfer
previews, backups and live reload acknowledgement.

Android positional sound effects use the full listener-relative 3D position
for distance attenuation. Gain stays full inside the supplied minimum range,
falls quadratically to silence at the maximum range, and updates as sources
move. The existing effects/fade controls and 2D audio paths remain in effect.

Swinging-door motion and aircraft destruction sequences follow elapsed
game time with their original 30 FPS reference behavior. Pickup partitions,
population/world cleanup, garage checks, siren yielding and distant train/plane
updates use a separate 30 Hz gameplay clock that respects pause and slow motion.
Crossed schedule phases are processed when a frame spans multiple ticks.

The **0.9.17** release fixes standalone Quest save-path persistence so saves
live outside replaceable variant folders and stay isolated between **Classic /
Xbox** (`gamedata/`) and **Upstate Liberty** (`gamedata/upstate-liberty-1.1.2/`),
aligns `SaveProvider.java` with profile-scoped URIs, makes **HD Pause Map**
generation target-strict (**2048×2048/tile** for PCVR, **1024×1024/tile** for
Standalone), and reorders PCVR and Quest installs so **Tri-Pack III** and
**Upstate Liberty** are installed before **BC7 / ASTC** texture cache encoding.
Pair with decoupled **Setup & Universal Launcher `launcher-v1.2.1`**
([Launcher changelog](tools/LAUNCHER_CHANGELOG.md#121)) for side-by-side **ZIP
Backup & Restore** (PCVR & Standalone Headset), single **`.b` save file
import** with profile validation and overwrite confirmation, and **Rebuild
ASTC** / **HD Pause Map (Standalone)** controls in Appearance.

The **0.9.16** release refines PCVR real-time **CSM sun shadows** (VR
player/hand casting, hybrid blob handoff, building shadow-caster toggle,
`mirrorOnly` casters, and 3D scope/UI `Im3D` shadow exemption), reorganizes the
in-game **VR and LovePad PDA settings menus** into logical categories, aligns
OpenXR `XrTime` with `CLOCK_MONOTONIC` (`VrFrameClock`) to prevent `CTimer`
freezes on runtimes such as WiVRn, extends **Tri-Pack III** to **Linux PCVR**,
and adds **Upstate Liberty / Tri-Pack III / custom mod / HD menu map** texture
encoding to the PCVR **BC7** and Quest/Pico **ASTC** caches. Pair with decoupled
**Setup & Universal Launcher `launcher-v1.2.0`**
([Launcher changelog](tools/LAUNCHER_CHANGELOG.md#120)) for optional separate
**PCVR** and **Standalone** storage folders, forward-only Launcher updates with
a local repair cache (`tools/cache/launcher/`), build completion audio cues and
system notifications, and in-Launcher **HD menu map** generation.

The **0.9.15** release brings a major tactile gameplay, engine, audio, and
modding leap: full-arsenal physical manual reload with Stage-2 action cycling
(pump, charging handle, bolt), detailed 3D motion-synced cabin controls, live
hand-grab vehicle mirror aiming, VR turret aiming, a 3D Dodo flight cluster,
world interaction physics (dropped-weapon bounce, thrown stun, directional
1/2-hand ped shoves, pickup grabbing), optional arc **Teleport** locomotion,
interactive 4-step **VR Onboarding**, the LovePad **Pager Inbox** app, and a
crisp OpenXR **PDA Compositor Layer**. It adds **PlayStation VR2 Sense**
controller support, procedural **PCM** and Touch Pro thumb haptics, OpenXR
**Pose Late-Latching**, **Dynamic Resolution Scaling (DRS)**,
`XR_EXT_eye_gaze_interaction`, `XR_FB_COLOR_SPACE` on Quest, PCVR Vulkan
3-cascade **Sun Shadow CSM**, 5-mip Kawase **HDR Bloom**, **Contact AO
(GTAO)**, depth-raymarched SSR, PCVR bindless MDI, **Positional Depth Layer**
transition fixes, upgraded stable **ragdoll physics** (degenerate `Smid` rig
fixes, elbow-plane arms, post-death lock, resuscitation release), a **lock-free
real-time HRTF audio mixer** with live head orientation, continuous cabin
occlusion, and 2-speaker 3D car radio, plus unified **`VrSettingsStore`**,
configurable **`VrRuntimePools`**, generic **`VrModLoader`** + embedded
**CLEO/Lua** runtime (with cycle-collecting GC), and PCVR **BC7 Texture Cache**
support. Pair with decoupled **Setup & Universal Launcher `launcher-v1.1.0`**
([Launcher changelog](tools/LAUNCHER_CHANGELOG.md#110)) for the Custom Mod
Manager (`.zip`/`.7z`/`.rar` import, drag-drop load order, PCVR ↔ Standalone
transfer), automated PCVR BC7 cache generation, manual Folder/LAN Save Sync,
and upgraded Manage Music.

The **0.9.14** release delivers four phases of Vulkan GPU/CPU optimizations
(per-draw Xbox Neo gating, `OpaqueMeshBatch` `MatFX::DUAL` and
`SHADER_WORLD_ARRAY_DUAL` array batching, 2×/4× MSAA direct-to-swapchain
resolve, in-GMEM local PostFX, FP16 shaders, batched Im2D/Im3D and throttled
aliased mono wrist panels, split world vertex streams, `mat3x4` skinning,
packed 40 B `WorldArrayVertex`, stereo super-frustum `ScanWorld` culling,
offline `LCVASTC2` alpha-weighted mipmaps with 4×4/6×6/8×8 tiering, Forsyth
vertex-cache optimization, lazy QEM auto-LODs, and distant foliage impostors),
fixes the **Pico 4** (PICO OS 5.13.8) startup crash and Android 10 `libsigchain`
signal loop (validated through the first mission and save reload), wires
`PhysicsDirector` and cached HRTF filter keys, fixes Xbox converter `TRISTRIP`
handling, removes the Android APK internet update-check option, and pairs with
the decoupled slim offline **Setup & Universal Launcher (`launcher-v1.0.0+`)**
and lean PCVR game archives.

The **0.9.13** release brings major Vulkan renderer and OpenXR upgrades (16 MiB
slab sub-allocator, 1× mono auxiliary pass, lazy mobile depth, mipmapped/BC
array batching, bindless table, 360° horizon sky dome, 16 dynamic lights, sun
shadows, optional PCVR HDR/ACES bloom, RCAS sharpening, wet-road puddle
reflections & SpaceWarp fixes, eye-tracked foveation, PCVR VRS, `LOCAL_FLOOR`,
palm pose, and Touch Pro haptics), upgraded spatial audio (minimum-phase HRTF,
native Android stream mixer, FDN room reverb, Hermite resampling, audio
occlusion, 90–120 Hz Doppler, ducking, and sub-bass haptics), interactive cabin
sandbox immersion (physical handbrake lever, overhead siren switch, and door
grab-and-pull), continuous physical IRL crouching for Classic and Xbox
skeletons, unified two-handed weapon aim/Virtual Stock and stereo 3D sniper
scope fixes, new cheats (**INFINITE AMMO**, **REPAIR CAR**, **ENEMIES IGNORE
PLAYER**), LovePad Map autorotate, comfort vignette, atomic manual saves,
persistent crash logs, MVVM Launcher/Setup refactoring, and portable
`llvm-mingw` / `CMakePresets.json` build infrastructure.

The **0.9.12** release built on the Avalonia **Liberty City VR Launcher** with
specialized Setup-deployed profiles (**PCVR Lite** at `<InstallRoot>/launcher/`
with `<InstallRoot>/LAUNCHER.bat`/`.sh`, in-launcher PC Classic / Original Xbox
variant installation, and one-click lightweight `app/` + `launcher/` self-updates
that preserve `data/` and `user/`; plus **Headset Companion** at
`<Workplace>/HeadsetLauncher/` with `<Workplace>/HEADSET-LAUNCHER.bat`/`.sh`),
clearly differentiated **`Liberty City VR (PCVR)`** and **`Liberty City VR
(Standalone headset)`** desktop shortcuts, and portable MSYS2 keyring
initialization fixes for Windows CI builds.

The **0.9.11** release replaced the legacy terminal Manager with the cross-platform
Avalonia **Liberty City VR Launcher** (`LAUNCHER.bat` / `./LAUNCHER.sh`) and
dedicated headless **`LibertyCli`** (`CLI.bat` / `./CLI.sh`), adding
pre-launch **PC Classic / Original Xbox** and **Stock / Upstate Liberty**
switching, a dedicated **Tri-Pack III** appearance configuration tab, unified
standalone headset refresh with APK downgrade protection, **Quick-Save Anywhere**
(with a LovePad 2001 PDA **SAVE** tab), configurable **VR Damaged Hood** modes,
**HTC Vive / WMR / HP Reverb G2** OpenXR controller profiles, **VR Comfort
Presets**, differentiated driving/radio haptics, selectable **HRTF head-size
profiles** with `.sofa` → `.hrir` conversion, **diegetic 3D dashboard radio**
and cabin audio occlusion, persistent **`VkPipelineCache`** +
**`XR_META_local_dimming`** + **`XR_META_foveation_eye_tracked`**, portable
**`llvm-mingw`** Windows/cross-platform builds, and a unified CI & visual
regression harness.

Please report mission progression issues, VR comfort problems and compatibility bugs
in the [Flat2VR Discord][flat2vr-discord]. See
[the changelog](CHANGELOG.md#0917--release-candidate) for changes since 0.9.16
and the [Setup & Launcher changelog](tools/LAUNCHER_CHANGELOG.md#121) for
`launcher-v1.2.1` installer and launcher updates.

The port started from **Vice City VR v0.5.6**. **v0.6.0** marks the port of that
foundation from GTA Vice City to GTA III. **v0.7.0** covers the features and fixes
added to Liberty City VR after the 0.6.0 port baseline, including full-body IK
and weapon calibration improvements, physical scopes, custom music and the
vehicle radio board, safer autosaves, and rendering, audio and gameplay fixes.
**v0.8.0** introduced the cross-platform manager, bidirectional save transfer,
headset playlist management, tracked spatial audio, the vehicle placement editor
and calibrated defaults, PC files/Original Xbox models, dual wielding, immersive
speedometers, train/camera/mission fixes, and expanded graphics/profiling tools.
**v0.8.5** adds local Original Xbox ISO import, tracked Xbox body/camera improvements,
hands-up surrender, shared native/VR settings, curated Upstate Liberty management
and engine integration, Neo materials/particles/audio, rendering debug views and
sniper overlay fixes. It also establishes the planned Windows PCVR scope and
updates the official repository URL. PCVR was planned at that release.
**v0.9.0** adds buildable Windows and Linux PCVR games, sharing SDL3 window/input/
audio output and FFmpeg media decoding for maintainability alongside the existing
shared game, OpenXR integration and Vulkan renderer. It adds portable versioned
PCVR installations, independent PC files/Original Xbox asset variants, PCVR Upstate
Liberty, matched replay benchmarks, vehicle authoring improvements and gameplay,
audio, rendering and manager fixes through `6f13a4b`. **v0.9.7–v0.9.9** added
Tri-Pack III modset support, hardware foveated rendering and GPU Hi-Z world
occlusion, the 3D world-space **LovePad 2001 (LoveOS 3.1)** multi-app VR PDA
with 5-language localization, rigged **PolyOne Studio** VR hands (`UXRH` v2),
and HD pause-menu maps. **v0.9.10** added experimental standalone **Pico 4 / 4
Pro** support, multi-controller input profiles with live preview diagrams,
2000s car radio dashboards with unified touch/laser input, adaptive GPU Hi-Z
occlusion, ASTC 6x6 array batching, and verify-and-skip asset management. See the
[0.9.0 release notes](CHANGELOG.md#090--release-candidate) for the earlier PCVR baseline changes.
See the [gameplay guide](overlay/docs/QUEST_GAMEPLAY.md),
[spatial audio notes](overlay/docs/SPATIAL_AUDIO.md),
[model guide](overlay/docs/QUEST_MODELSETS.md),
[vehicle editor guide](tools/vehicle-editor/README.md) and
[capture guide](overlay/docs/PERFORMANCE_CAPTURE.md) for details.
Existing graphics and calibration preferences are preserved. See
[the changelog](CHANGELOG.md) for the release history and
[performance notes](docs/PERFORMANCE.md) for the inherited rendering optimizations.

It intentionally contains **no APK, complete re3 source tree, GTA III PC
files, saves, logs or Original Xbox assets**. Build the application for your target and supply one complete local asset base.

## Updating an existing installation

For Windows or Linux PCVR, run **Build and install** again for the same target. Leave
both asset variants unchecked for an application-only update. To refresh converted
Xbox models, select **Install Original Xbox variant** and reimport the ISO.

For Quest, choose **Update** in the manager. It fetches official main, requires a clean
fast-forward, checks the version floor, reuses cached tools, rebuilds the updated
manager and replaces only the APK. Local changes, divergent history, asset-update
requirements and incompatible signatures stop the update. Use **Dry run** for
local checks, **Build only** to skip deployment, and **Release** with your private
`LIBERTYVR_RELEASE_SIGNING_PROPERTIES` when updating a release-signed application.
The workplace in **Settings** selects the tool/dependency cache.

Quest mission autosaves use `autosave.b` with a separate backup. PCVR uses
`GTA3sfautosave.b` in the persistent user directory, alongside the manual slots.
Upstate Liberty keeps its own save folder.

## What is included

| Path | Contents |
|---|---|
| `overlay/` | Shared VR/OpenXR integration, Android and SDL3/FFmpeg desktop services, and tooling |
| `patches/` | Split subsystem patches (`01`–`05`) applied to the pinned user-supplied re3 checkout |
| `librw/` | MIT-licensed librw fork with the shared Quest/PCVR Vulkan backend |
| `tools/` | Cross-platform .NET manager, embedded auxiliary tools and native fixtures |

Modified upstream re3 files are distributed as patches, not as a second copy
of the re3 repository. The only bundled runtime art is the credited CC BY 4.0 VR
hand asset under `overlay/gamefiles/models/vrhands/`.

## Custom music and radio board

Choose **Manage music** in the manager to browse headset tracks, inspect metadata,
import your own audio and drag tracks into playlist order. **Perform** saves the
order; **Cancel** discards pending changes. The adjustable
vehicle-mounted radio board provides station, volume and custom-track controls.
See [Custom radio](overlay/docs/CUSTOM_RADIO.md) for formats, limits, calibration,
placement sharing, and the ADB/ffprobe prerequisites.

## Desktop vehicle placement editor

Choose **Vehicle editor** in the manager to build, test and package the standalone non-VR editor.
It reads your local GTA III models, edits virtual wheel and dashboard-panel
placements per vehicle/modelset, and exports or transfers template and personal
packs to Quest or a local PCVR installation. See the [editor guide](tools/vehicle-editor/README.md) for
dependencies, import/deployment, and preview limitations.

## Required external source

The exact patch base comes from the public upstream re3 project:

<https://github.com/mrxenginner/re3>

The tested public `master` commit is
`b050e1cc63b1869e6b514ab2f1a00ef4969e0c84`. The assembly action never modifies
that checkout: it copies it to a new directory, applies the subsystem patch
series in `patches/` (`01`–`05`), and adds the port overlay and bundled librw
fork. The patch series contains shared and platform-guarded changes for every
target; see [patch maintenance](patches/README.md).
No private repository is required or referenced.

Complete prerequisites and copy-paste commands are in
[docs/BUILDING.md](docs/BUILDING.md).

Use the manager's **Build and install** page for the guided build workflow on Windows and Linux.

If Options shows missing labels, reinstall the affected PC or Xbox variant through
**Build and install**. For a legacy Quest installation with PC files directly under
`gamedata`, **Repair game files** refreshes the replacement text and frontend assets.

The source-only maintainer checks are in [docs/RELEASING.md](docs/RELEASING.md).

## VR gameplay and rendering on Quest and PCVR
- Room-scale movement, physical weapons, two-hand support, holsters, scoped
  aiming and physical steering for cars and boats.
- Multi-controller input profiles for Quest Touch (including Touch Pro/Plus),
  Valve Index, PlayStation VR2 Sense, Pico 4 / 4 Pro, HTC Vive, Windows Mixed
  Reality (WMR), and HP Reverb G2 controllers with semantic action / split
  vehicle remapping and live Left + Right controller preview diagrams
  (`CTRL -> VIEW`), plus a swapped-hands layout and per-weapon and per-seat
  calibration.
- Hands-up surrender: while wanted and on foot, hold both tracked hands at
  head height or higher, within 65 cm of each other, for three seconds. A law
  enforcement officer attacking Claude within 15 metres and with clear sight
  triggers the normal Busted sequence. Lowering either hand, losing tracking,
  opening a menu or leaving combat resets the hold.
- The Dodo uses powered fixed-wing flight. Hold the right trigger to
  build runway speed, then gently pull the left stick back to take off. Use
  left/right to bank, forward/back to pitch, and the left trigger to reduce
  power for landing. Car motion/physical-wheel modes do not affect aircraft.
- In-headset controls, calibration, categorized cheats, traffic, ragdoll,
  graphics and asset source selection.
- Native Main/Pause menu Options and the in-game VR overlay share categorized settings
  implementation, including audio volume, subtitles, language and player skins.
  See [VR settings](overlay/docs/QUEST_SETTINGS.md).
- Player cheats include Flight and Noclip. In Flight, move with the left stick,
  hold A to rise, B to descend, and the right index trigger (R2) for a speed boost.
  Noclip alone retains roads and terrain; combining it with Flight bypasses
  all collision. Leaving the map returns the player to the Town Hall forecourt
  on Staunton Island and turns both modes off. Traversal is suspended in
  vehicles, cutscenes and scripted control sequences.
- Optional articulated ragdolls respond to bullets, explosions, cars and nearby world geometry.
  Body weight, car braking, grip and bullet response can be tuned in the menu.
- Optional vehicle deformation affects opaque body panels, bumpers and grilles.
  It is a bounded visual effect; severe repeated impacts can open component seams.
- Stereo cutscenes with selectable staged cameras, with CINEMA also available.
- Generated texture mipmaps without modifying the player's TXD files;
  OFF/2X/4X multisampling and spatial antialiasing.
- Optional dynamic lights, vehicle reflections, modern water and PS2-style
  two-pass alpha. These increase GPU work and remain off by default.
- Stereo-aware and authored building culling, with an OFF fallback. Authored
  culling is experimental; select STEREO SAFE or OFF if geometry disappears.
- Physics Director V2 with an ORIGINAL/OFF fallback; separate pedestrian and
  vehicle density controls from OFF to 300%. OFF prevents new spawns rather
  than deleting existing traffic.
- GTA III PC files (obtained from Steam or the original CD version) or Original Xbox as the active asset source. A full restart applies
  the selection to game data, visuals and audio together.

Quest 3 and Pico 4 Pro default to 100% render scale and request sustained CPU/GPU performance hints; Pico 4 and Quest 2 use an XR2 Gen 1 default optimization baseline.
The Graphics menu offers 50% render scale on standalone headsets and PCVR. Restart the game to apply it.
Ragdolls and vehicle deformation default to OFF; saved preferences take precedence.
Normal frontend and save loading are used on startup. Experimental temporal AA,
SGSR and runtime-only foveation remain disabled.

The Quest/standalone runtime and storage layout are documented in
[QUEST_PORT.md](overlay/docs/QUEST_PORT.md). See
[QUEST_GAMEPLAY.md](overlay/docs/QUEST_GAMEPLAY.md) for gameplay changes,
[QUEST_RAGDOLL.md](overlay/docs/QUEST_RAGDOLL.md) for ragdoll behavior and limits,
[QUEST_VEHICLE_DEFORMATION.md](overlay/docs/QUEST_VEHICLE_DEFORMATION.md) for
body deformation, and [QUEST_MODELSETS.md](overlay/docs/QUEST_MODELSETS.md)
for PC files / Original Xbox asset selection.
The [asset guide](overlay/docs/QUEST_MODELSETS.md) also describes the current
local preparation from a user-provided Original Xbox US 1.0 ISO,
including conversion requirements and renderer/cutscene compatibility limits.

## Game data locations

On Quest, the manager installs the selected base under
`/sdcard/Android/data/com.libertyvr.quest/files/gamedata/variants/`. On PCVR,
the configured data directory contains `variants/pc` or `variants/xbox`, and the
user directory holds saves across application and asset updates. See the
[build guide](docs/BUILDING.md#build-and-install) for installation and the
[asset guide](overlay/docs/QUEST_MODELSETS.md) for startup selection and repair.

## Tools and third-party dependencies

The [tools inventory](tools/README.md) covers compilation, signing, publishing,
ADB deployment, FFmpeg/FFprobe audio conversion, native Xbox ISO extraction,
editor dependencies and optional authoring/diagnostic utilities. See
[NOTICE.md](NOTICE.md) and the [manager notices](tools/manager/NOTICE.md) for
licenses and locked transitive dependencies.

Liberty City VR builds **GTA III/re3**. Vice City VR and reVC references in the
credits describe the original VR foundation. The old Vice City save converter,
script installers, HD-pack downloader and incompatible test fixtures have been
removed; active build compatibility aliases remain where required.

## Credits and Acknowledgments

- **GeT_RiCh** — Original author (based on his Discord account) of the [vice-city-vr-quest](https://github.com/dubrovskiy-yevhen-stakelogic/vice-city-vr-quest) VR port for the major implementation made for GTA Vice City using the reVC engine as a contribution for VR support.
- **whachuvr** — For the full body IK implementation fork on top of GeT_RiCh's repository ([whachuvr/vice-city-vr-quest](https://github.com/whachuvr/vice-city-vr-quest)).
- **re3 and reVC teams** — Huge thanks for their amazing effort and groundbreaking reverse-engineering work.
- **[noxxUY](https://github.com/noxxUY) ([CoopIII](https://github.com/noxxUY/CoopIII))** — Architectural inspiration for Liberty City VR's V3 distributed client-authoritative multiplayer design (ambient population seams, native `STATUS_PHYSICS` vehicle custody, police/wanted handoff concepts, and locomotion blend sync). All multiplayer networking, VR replication, and game modes in Liberty City VR were implemented independently from scratch (no CoopIII source code is included).
- **Gemini 4 Argon and Gemini 3.8 Flash** — Huge thanks for porting GeT_RiCh and whachuvr's work from reVC / Vice City to re3 / GTA 3.
- Their collective work offered a huge contribution for a solid starting point for the GTA III VR for standalone Quest porting efforts.
- **UnflatVR team** — Huge thanks for adding Liberty City VR for shoutout and
  tracking on the official [UnflatVR website][unflatvr].
- **OpenAI Codex** — Assisted with earlier Liberty City VR development,
  including implementation, debugging, regression testing and documentation.
- **Gemini 4 models** — Used for ongoing Liberty City VR development since 0.9.7,
  and currently handling planned development under the project maintainer's
  direction and review.

## Planned development with Gemini 4

Gemini 4 models have been used since 0.9.7 and currently handle the ongoing
coding-assistance and planned development role for Liberty City VR across its
Quest and Windows/Linux PCVR targets, with priorities and changes directed and
reviewed by the project maintainer. Planned work includes:

- Fixing reported gameplay, audio, save-system and VR interaction issues.
- Refining tracked controls, vehicle interactions and cutscene comfort.
- Improving Quest rendering performance and stability, including Vulkan resource
  handling and visual correctness.
- Expanding runtime/controller coverage and performance validation of the
  Windows and Linux OpenXR/Vulkan games, manager integration and captured Quest
  workload profile; see [platform scope](docs/PLATFORMS.md).
- Maintaining regression coverage, source assembly, build/update tooling and
  contributor documentation as features evolve.

These are future work areas, not completed features or a release schedule.
Implementation and validation will happen through maintainer-directed development
sessions; headset behavior and performance still require local device testing.

## Distribution boundary

Do not upload assembled source trees, APKs, GTA III PC files, saves, prepared
asset variants or signing keys to this repository. Publish only this
build kit. Each player must obtain re3 and their own GTA III PC files (from
Steam or the original CD version) or Original Xbox US 1.0 disc image separately
and perform the documented build locally.

## No affiliation

This is an unofficial fan project. It is not affiliated with or endorsed by
the publishers or developers of GTA III, Meta, Pico, Valve, Khronos, Qualcomm or
NVIDIA. All trademarks belong to their owners.
