# Changelog

The port started from Vice City VR 0.5.6. Liberty City VR 0.6.0 marks the
port from GTA Vice City to GTA III. Later entries describe Liberty City VR releases.

## 0.9.17 — Release Candidate

Changes since the 0.9.16 release (`3550c93` through `9edbf76`). Quest 3 and
Windows PCVR retain release-candidate status. Standalone **Pico 4** remains
experimental with initial hardware validation on a personal Pico 4 device
(PICO OS 5.13.8: clean boot, first mission completion, and save reload across
restarts); standalone **Pico 4 Pro**, **Quest 2**, and **Linux PCVR** remain
experimental.

Compatible with **Liberty City VR Setup & Launcher `v1.0.0` or newer**
(`MIN_LAUNCHER_VERSION=1.0.0`). Pair with decoupled **`launcher-v1.2.1`**
([Launcher changelog](tools/LAUNCHER_CHANGELOG.md#121)) for isolated Quest
Classic/Xbox vs. Upstate Liberty save slots, standalone ZIP & single-file `.b`
save import/export, standalone **Rebuild ASTC** & 1024×1024 **HD Pause Maps**,
and mod-before-cache installation ordering.

### Standalone Quest Save Path Fix & Classic / Upstate Isolation

- Fixed standalone Android/Quest builds leaving `DefaultPCSaveFileName` empty
  after `chdir(ModelSets::ContentRoot())`, which previously wrote saves inside
  the replaceable `gamedata/variants/<pc|xbox>/` directory instead of
  `gamedata/`, causing PCVR-transferred saves not to appear in-game and
  in-game saves to be lost on variant reinstalls (`DesktopSaveDirectory.h`,
  `android.cpp`).
- Added `desktopsave::PrepareQuest(...)` routing standalone Classic/Xbox saves
  to `<externalRoot>/gamedata/` and Upstate Liberty saves to
  `<externalRoot>/gamedata/upstate-liberty-1.1.2/` (matching PCVR's profile
  isolation), with one-time non-destructive migration of legacy saves and unit
  tests in `overlay/desktop/tests/save_directory_tests.cpp`.
- Extended `SaveProvider.java` with profile-scoped ADB content URIs
  (`/slot/<1..9>`, `/classic/slot/<1..9>`, `/upstate/slot/<1..9>`) so Launcher
  transfers, ZIP backups, and single `.b` imports stay isolated by profile.

### Texture Caching & HD Pause Map Generation

- Made `generate-hd-menu-maps.py` target-strict (`--target pcvr|quest|all`):
  PCVR generates only **2048×2048/tile** maps (`menu_map_pcvr.txd` /
  `menu_map_upstate_pcvr.txd`), and Standalone generates only
  **1024×1024/tile** maps (`menu_map_quest.txd` / `menu_map_upstate_quest.txd`).
- Reordered PCVR and Standalone Quest installations so **Tri-Pack III** and
  **Upstate Liberty** are installed/prepared before PCVR **BC7** and Quest
  **ASTC** texture cache encoding, ensuring newly installed mod textures are
  encoded in a single pass.

## 0.9.16 — Release Candidate

Changes since the 0.9.15 release (`8914077` through `82a9c8b`). Quest 3 and
Windows PCVR retain release-candidate status. Standalone **Pico 4** remains
experimental with initial hardware validation on a personal Pico 4 device
(PICO OS 5.13.8: clean boot, first mission completion, and save reload across
restarts); standalone **Pico 4 Pro**, **Quest 2**, and **Linux PCVR** remain
experimental.

Compatible with **Liberty City VR Setup & Launcher `v1.0.0` or newer**
(`MIN_LAUNCHER_VERSION=1.0.0`). Pair with decoupled **`launcher-v1.2.0`**
([Launcher changelog](tools/LAUNCHER_CHANGELOG.md#120)) for separate PCVR and
Standalone storage folders, forward-only Launcher updates with a local repair
cache, build completion audio/notifications, Linux PCVR Tri-Pack III, HD menu
map generation, and mod/HD-map texture caching.

### PCVR Real-Time Shadows (CSM) & Vulkan Rendering

- Refined PCVR real-time Cascaded Shadow Maps (**CSM**), VR player/hand shadow
  casting, hybrid blob-shadow handoff, and added a toggle for building shadow
  casters.
- Exempted 3D scope/UI `Im3D` draws from sun shadows and recorded `mirrorOnly`
  shadow casters (`librw/src/vulkan/shaders/rw_world.frag`, `vkim.cpp`,
  `vkpipe.cpp`).

### VR & LovePad PDA Settings Menus

- Reorganized the in-game VR settings and LovePad 2001 PDA settings menus into
  logical categories (`VrMenuPagesGraphics.cpp`, `VrMenuActionsGraphics.cpp`,
  `VrMenuEnums.h`, `QuestPdaLayout.h`, `QuestVrLocalization.cpp`), with
  updated layout and settings regression tests.

### OpenXR Frame Clock, Linux PCVR Parity & Texture Caching

- Added `VrFrameClock` (`overlay/src/skel/android/VrFrameClock.h`) aligning
  OpenXR predicted display time (`XrTime`) seamlessly with `CLOCK_MONOTONIC` to
  prevent `CTimer` freezes when `XrTime` lags monotonic time (such as on WiVRn)
  or wraps on large offsets, covered by host unit test `test-vr-frame-clock`.
- Extended **Tri-Pack III** visual pack support (CMake capabilities,
  `ModelSets.cpp`, VR graphics menus, and `prepare-tripack-pc.py`) to
  **Linux PCVR** alongside Windows PCVR.
- Extended **PCVR BC7** and **Quest / Pico ASTC** texture cache pipelines to
  encode textures from **Upstate Liberty**, **Tri-Pack III** (PC Classic),
  custom mods, and optional **HD pause-menu / LovePad map TXDs** (`hd-menu-maps`
  CLI and Launcher Appearance integration).
- Fixed Linux PCVR tooling gaps (POSIX running-process guards,
  `linux-pcvr-builds` workplace cleanup, target-aware error text, and
  preservation of HD menu map TXDs across legacy PCVR migrations).

## 0.9.15 — Release Candidate

Changes since the 0.9.14 release (`496fdc1` through `eb78bfa`). Quest 3 and
Windows PCVR retain release-candidate status. Standalone **Pico 4** remains
experimental with initial hardware validation on a personal Pico 4 device
(PICO OS 5.13.8: clean boot, first mission completion, and save reload across
restarts); standalone **Pico 4 Pro**, **Quest 2**, and **Linux PCVR** remain
experimental.

Compatible with **Liberty City VR Setup & Launcher `v1.0.0` or newer**
(`MIN_LAUNCHER_VERSION=1.0.0`). Pair with decoupled **`launcher-v1.1.0`**
([Launcher changelog](tools/LAUNCHER_CHANGELOG.md#110)) for the Custom Mod
Manager, PCVR BC7 Texture Cache builder, manual Folder/LAN Save Sync UI, and
upgraded Manage Music.

### Tactile VR Gameplay, Weapons, Vehicles & LovePad 2001

- **Full-Arsenal Manual VR Reload & Weapon Refinements**:
  - Expanded physical manual reload across the full firearm arsenal
    (`VrWeaponReload.h`, `VrWeaponVisuals.cpp`, `QuestWeaponVR.cpp`): Colt .45,
    Uzi, Shotgun, AK-47, M16, Sniper Rifle, and Rocket Launcher with custom 3D
    magazine, shell, and RPG warhead meshes plus Stage-2 physical action
    cycling (shotgun pump, AK/rifle charging handle, sniper bolt). Pistol and
    Uzi manual reload also work inside vehicles.
  - Fixed baseball bat two-hand grip pose and handle centerline alignment for
    both left- and right-primary hands under Body IK and floating hands.
  - Fixed swapped back-left and back-right holster coordinates.
- **3D Interactive Cabin Controls, Mirrors, Turrets & Dodo Flight Cluster**:
  - Upgraded in-car interactive controls (`QuestDrivingVR.cpp`,
    `VrDrivingVisuals.cpp`) with detailed 3D meshes synced to live vehicle
    motion at all speeds and in reverse, per-vehicle cabin offsets from
    `VehiclePlacement`, fixed exterior car door handle placement/interaction,
    and updated the overhead siren switch to toggle emergency sirens directly
    without triggering the horn.
  - Added live hand-grab vehicle mirror aiming (`QuestVehicleMirrors.h`), VR
    turret aiming with shortest-arc angle slew (`VrDrivingPhysics.h`), and a 3D
    Dodo cockpit flight cluster (`Speedometer.h`, `QuestSpeedometer.cpp`).
- **World Physics, Locomotion & VR Onboarding**:
  - Added world interaction physics (`VrWorldInteraction.h`,
    `VrWorldInteractionRuntime.cpp`): dropped-weapon wall/floor bounce and rest
    settling, thrown weapon ped stun, speed-scaled melee surface haptics, and
    direct pickup hand-grabbing.
  - Tuned ped knockdown thresholds to require forceful directional 1-hand or
    2-hand shoves (and firmer unarmed fist strikes) rather than light accidental
    taps, and raised road vehicle knockdown gating in `IsVrVehicleKnockdown` /
    `KillPedWithCar` to faster approaching vehicles (`>= 4.5 m/s`).
  - Added optional arc **Teleport** locomotion (`VrTeleportLocomotion.*`),
    hand-oriented movement yaw extraction (`QuestMovementDirection.h`), and an
    interactive 4-step **VR Onboarding** walkthrough (`VrOnboarding.h`).
- **LovePad 2001 PDA Upgrades**:
  - Added the GTA III **Pager Inbox** app (`QuestPagerInbox.h`) with Latin-1
    folding, color-code stripping, clock timestamps, consecutive deduplication,
    and unread badges, alongside layout and interaction refinements.
  - Added a dedicated **Crisp PDA Compositor Layer** (`XR_KHR` quad layer) with
    PDA pointer/finger/laser drawn cleanly over the quad layer
    (`QuestPdaRender.cpp`).

### Ragdoll Physics & Stability

- Upgraded `VrRagdollPhysics` (`VrRagdoll.cpp`, `VrRagdollPhysics.h`,
  `VrRagdollRig.h`) with natural human gravity (`11 m/s²`), decaying muscle
  tone, planted-foot upright resistance, momentum-conserving joint/hinge
  damping, rigid pelvis/ribcage clusters, symmetric multi-pass bone lengths,
  hip/shoulder-scaled forearm-vs-trunk self-collision, and gravitational-work
  energy conservation to eliminate ground fidgeting and self-launching.
- Added shared elbow-plane arm pose frames (`MakeArmFrames`) to prevent
  rubber-hose arm twist, and promoted degenerate GTA III `Smid` pivots (e.g.,
  trench coat and Triad models) to a virtual spine midpoint so pelvis frames
  stay upright without leg thrashing or flipping.
- Fixed resuscitated dead peds staying stuck in ragdoll state by releasing
  non-live slots and cutting off stale bounds/bullet hits as soon as a ped
  leaves `DyingOrDead()`, settled and locked dead ragdoll collision physics
  2.5–3.0 s after death while preserving paramedic resuscitation, and synced
  entity root position (shadow, collision capsule, getup/resuscitation spot) to
  the pelvis with wall/step/vehicle clearance and curb-safe `groundZ`.

### OpenXR, Controllers, Haptics & Vulkan Rendering

- **PSVR2 Sense, Semantic Input & Procedural PCM Haptics**:
  - Added **PlayStation VR2 Sense** OpenXR interaction profile, bindings, and
    controller diagram (`VrControllerProfiles.h`, `VrControllerDiagram.h`), plus
    Vive Focus 3 detection and semantic action / split vehicle remapping.
  - Activated procedural PCM haptic waveforms (`XR_FB_haptic_pcm`,
    `VrHapticProfiles.h`) across weapons, reloads, UI, holsters, and continuous
    steering-wheel engine/road texture feedback, plus localized Meta Touch Pro
    thumb actuator routing for UI, reload, and holster detents.
- **OpenXR Latency, Scaling & Color Space**:
  - Added OpenXR **Pose Late-Latching** (`VrLateLatch.h`), smooth **Dynamic
    Resolution Scaling (DRS)** with 16 px alignment and hysteresis
    (`VrDynamicResolution.h`), and **`XR_EXT_eye_gaze_interaction`** stereo UV
    projection and saccade/pursuit smoothing (`VrEyeGaze.h`).
  - Enabled `XR_FB_COLOR_SPACE` across Meta Quest as well as Pico runtimes.
- **PCVR Vulkan Visual Tier, Bindless MDI & Depth Layer Fixes**:
  - Added multi-cascade **Sun Shadow CSM** (`SunShadowCsm.h`, `vkshadow.cpp`:
    3× 2048 px cascades on PCVR, 1× 1024 px on mobile) with alpha-cutout and
    skinned shadow shaders.
  - Added PCVR post-processing tier (`vkpostfx_tier.cpp`): 5-mip Dual-Filter
    Kawase **HDR Bloom Pyramid** (calibrated threshold/intensity to avoid
    washing out world/menus/PDA or darkening world particles), half-res
    `R32_SFLOAT` depth resolve (1× and MSAA), half-res Horizon-Based **Contact
    AO (GTAO)** with bilateral blur, and depth-raymarched SSR.
  - Activated PCVR `VK_EXT_descriptor_indexing` bindless MDI world rendering
    (`vkbindless_slots.h`, `vkpipe.cpp`, `vkstate.cpp`) and upgraded
    `QuestCdStream` (`QuestCdStream.h`) to a multi-worker concurrent I/O pool.
  - Fixed **Positional Depth Layer** crashes after loading transitions across
    HDR/MSAA configurations (`vkspacewarp.cpp`, `rw_depthcopy.comp`, pre-pass
    resource prep, latched depth layouts) and added the `pcvr-depth-tier` GPU
    probe.
  - Defaulted standalone **ASTC Cache** texture loading ON when cached and
    renamed in-game menu labels to **ASTC Cache** (`ModelSets.cpp`,
    `VrMenuPagesGraphics.cpp`).

### Lock-Free Spatial Audio & Acoustic Realism

- Eliminated real-time audio thread mutex locking and 58 KB snapshots in
  `sampman_android.cpp` via a lock-free SPSC voice command ring and wait-free
  3-slot compact HRIR triple buffers (`QuestAudioRt.h`).
- Published live OpenXR HMD head orientation into `AtomicPoseRing`
  (`xr_vulkan_session.cpp`) for ~2–4 ms real-time HRTF azimuth/ITD updates on
  rapid head turns, and fixed spatial audio flickering/jumping between channels
  and positions.
- Unified `DesktopAudio.cpp` onto `NativeStreamMixer.h` (eliminating double
  soft-clipping and restoring desktop stream sub-bass haptics and spatial
  radio), tuned AAudio burst sizes, and added real-time stereo resampling for
  non-48 kHz headsets and DACs (`NativeAudioOutput.cpp`).
- Converted SFX/stream dialogue ducking, voice gain/LPF, and FDN room reverb
  probes to sample-rate-invariant per-sample ramps; upgraded occlusion to
  tiered building/vehicle/object line-of-sight with a fixed round-robin cursor
  and directional emitter cones (`04-re3-audio.patch`).
- Added continuous vehicle cabin occlusion (doors, ajar state, broken
  windscreen), 2-speaker KEMAR HRTF dashboard and exterior 3D car radio
  (default ON in VR), and stereo L/R frequency-modulated sub-bass haptics.

### Engine Architecture, ModLoader, CLEO/Lua & PCVR BC7 Texture Cache

- Added unified `VrSettingsStore` (`VrSettingsStore.h`) with automatic legacy
  migration (`vr_settings.ini`, `radio_board.ini`, cutscene anchors, persistent
  modes), change observers, and atomic batched writes; modularized
  `VrCutsceneCamera.cpp`, `VrAudioBridge.cpp`, and `VrDrivingTrainCamera.cpp`.
- Added configurable `VrRuntimePools` (`VrRuntimePools.h`), raising the default
  PCVR vehicle pool from 110 to 160 with safe min/max clamping.
- Added the generic **VR ModLoader** (`VrModLoader.h`) for priority-ordered
  `mods/<id>/mod.json` packages (loose file overrides, IMG archives, IDE/IPL,
  FXT text overrides, CLEO `.cs`, Lua `.lua`, per-mod save tags, path-traversal
  rejection) and an embedded **CLEO/Lua scripting runtime**
  (`VrScriptingRuntime.cpp`, `VrLuaVm.h`) with an instruction-budget watchdog
  and cycle-collecting GC (`eb78bfa`) to reclaim reference cycles in closures
  and tables without leaks.
- Added PCVR offline **BC7 Texture Cache** support (`QuestBc7Cache.h`,
  `LCVBC7_1` container with alpha-weighted mipmaps and exact alpha ranges, plus
  DX10 BC7 DDS parsing).

### Tests, Fuzzing & CI

- Added host unit test suites (`test-vr-haptic-profiles`, `test-vr-batch-b`,
  `test-vr-batch-c`, `test-vr-batch-d`, `test-vr-batch-e`), `bench-audio-dsp`,
  and expanded ragdoll/shove/vehicle/Lua GC regression tests.
- Added 4 C++ parser fuzz harnesses (`fuzz_astc_bc7_cache`,
  `fuzz_mod_manifest_lua`, `fuzz_save_inspect`, `fuzz_wav_decoder`), fixed
  Linux Lavapipe ICD discovery in CI, and updated GitHub Actions dependencies.

## 0.9.14 — Release Candidate

Changes since the 0.9.13 release (`4446b32` through `86f84b9`). Quest 3 and
Windows PCVR retain release-candidate status. Standalone **Pico 4** is
experimental with expanded hardware validation on a personal Pico 4 device
(PICO OS 5.13.8: startup crash fixed, first mission completed, and saves
reloaded across restarts); standalone **Pico 4 Pro**, **Quest 2**, and
**Linux PCVR** remain experimental.

Requires **Liberty City VR Setup & Launcher `v1.0.0` or newer**
(`MIN_LAUNCHER_VERSION=1.0.0`, published under decoupled `launcher-v*.*.*`
releases).

### Vulkan Renderer, Shaders & GPU/CPU Optimizations (Phases 1–4)

- **Phase 1 — Xbox Neo Gating, Opaque Batching & Texture Mips**:
  - Added early-depth SPIR-V variants for Xbox Neo world shaders and gated Neo
    fragment pipelines and Set 4/5 descriptor binds strictly per draw; re-enabled
    `OpaqueMeshBatch` (`MatFX::DUAL`), `WorldBackface` culling, and foliage
    cutout instancing (cap raised 96 → 512) for Original Xbox assets.
  - Preserved authored opaque DXT mip chains, scanned uploaded BC1/2/3 alpha
    envelopes to skip masked alpha passes, upgraded multi-level opaque textures
    to trilinear filtering, and used exact block-compressed `LayerBytes` in
    `StaticArrayBatch`.
- **Phase 2 — Tile Bandwidth, FP16 Shaders, Wrist/Im2D/Im3D & SGSR2 Batching**:
  - Added 2×/4× MSAA direct-to-swapchain resolve and in-GMEM local PostFX
    (`rw_local_postfx.frag`) for factorable colour filter, comfort vignette, and
    screen fade.
  - Migrated PostFX, SGSR2 convert, SpaceWarp, Sky, and Im2D colour/blending
    arithmetic to `mediump` FP16, removed dead `rw_motion.frag`, deduplicated
    SGSR layout barriers, direct-rendered wrist panels onto aliased mono rasters
    with per-panel cadence throttling, batched consecutive compatible Im2D/Im3D
    draws in `vkim.cpp`, and unlocked `WorldBackface`, `StaticInstances`,
    `FoliageCutout`, `StaticArrayBatch`, and `CrossArrayBatch` under SGSR2 with
    explicit zero dynamic motion in `rw_world.vert`.
- **Phase 3 — Split Vertex Streams, `mat3x4` Skinning, Bindless MDI & Super-Frustum `ScanWorld`**:
  - Split world GPU VBOs into position-only Stream 0 (12 B) + packed shading
    attributes Stream 1 (20 B: SNORM8 normal, UNORM8 color, FP32 UV0, FP16 UV1)
    via `VertexPack.h`, cutting Adreno binning and shadow vertex fetch from 44 B
    to 12 B per vertex.
  - Packed skinning bone palettes as `mat3x4` row-major affine matrices
    (48 B/bone) and capped VR ped LOD/fade distances to 110–125 m.
  - Wired a 4096-slot `VK_EXT_descriptor_indexing` bindless texture table with a
    device-local mega-VBO/IBO arena (`MegaArenaAllocator.h`) and
    `rw_world_bindless.{vert,frag}` Early-Z Multi-Draw Indirect path (gated OFF
    by default on Adreno after Quest 3 Adreno 740 matched-replay benchmarks
    showed `nonuniformEXT` wavefront waterfalling vs. wave-uniform
    `sampler2DArray`).
  - Packed `WorldArrayVertex` from 72 B to 40 B (-44.4% vertex memory/bandwidth)
    and added circular LOD-radius + conservative stereo super-frustum sector
    culling outside a 75 m 360-degree near-field safety bubble in
    `CRenderer::ScanWorld` (`02-re3-rendering-rw.patch`).
- **Phase 4 — ASTC v2 Alpha-Weighted Mips, Vertex-Cache Opt, Auto-LODs, Foliage Impostors & Xbox Dual Array Batching**:
  - Upgraded the offline Quest ASTC texture cache from `LCVASTC1` to `LCVASTC2`
    (`AstcPipelineVersion 2`) with full offline alpha-weighted mip synthesis for
    single-level Classic PC textures and `neo/neo.txd`, block-size tiering
    (4×4 UI/HUD, 6×6 world/vehicles/peds/Neo, 8×8 `LOD*` skyline), exact
    `minAlpha`/`maxAlpha` metadata, and full `LCVASTC1` backward compatibility.
  - Added Tom Forsyth 32-entry LRU post-transform vertex-cache optimization and
    lazy per-frame-budgeted QEM LOD1/LOD2 index slices (`MeshOptimize.h`,
    `lodIbo`) with boundary/UV-seam locking for unpaired high-poly static world
    meshes.
  - Enabled single-mesh `LOD*` skyline `CrossArrayBatch` seeding, added distant
    foliage canopy reduction and octahedral impostor shaders (`FoliageImpostor.h`,
    `rw_impostor.{vert,frag}`), added `SHADER_WORLD_ARRAY_DUAL`
    (`rw_world_array_dual.{vert,frag}`, compact 44 B `WorldArrayDualVertex`) for
    Original Xbox `MatFX::DUAL` lightmapped buildings, switched `vkpipe.cpp` to
    per-mesh Neo gating, allowed opaque `bDistanceFade` buildings into
    `StaticArrayBatch`, and raised block-compressed ASTC/BC array page sizing to
    512×512.

### Standalone Headsets (Pico 4, Pico 4 Pro & Offline APKs)

- **Pico 4 Startup Crash & Crash-Handler Fix (PICO OS 5.13.8)**:
  - Disabled `XR_META_foveation_eye_tracked` extension enablement and
    `xrGetSystemProperties` queries on Pico runtimes
    (`StandaloneDeviceProfile::AllowsMetaEyeTrackedFoveation`), fixing a
    startup `SIGSEGV` inside PICO OS `XRRuntime.apk` on non-eye-tracked Pico 4
    (`A8110`).
  - Rewrote `androidCrashHandler` (`platform_android.cpp`) to use `SA_SIGINFO`,
    restore prior handlers immediately, guard re-entry, hand off directly to
    Android `debuggerd`, and terminate via `_exit`, preventing Android 10
    `libsigchain` signal-recursion infinite loading hangs; added granular
    startup checkpoints (`xr/loader`..`xr/views`, `game/init`, `game/frontend`).
  - Verified on a personal Pico 4 device (PICO OS 5.13.8): clean boot with game
    data, completion of the first mission, and save reloading across same-session
    and restarted launches.
- **Pico 4 Pro Baseline & Strictly Offline Standalone APKs**:
  - Moved Pico 4 Pro (`A8150`) onto the XR2 Gen 1 graphics baseline.
  - Removed the Android APK in-game GitHub update-check option
    (`-PlibertyvrUpdateCheck` / `android.permission.INTERNET`) so locally built
    standalone APKs remain strictly offline; Desktop PCVR retains its in-game
    update check.

### Physics, Spatial Audio & Simulation Replay

- Wired `PhysicsDirector` hooks into `World.cpp` and `Physical.cpp`
  (`01-re3-core-platform.patch`).
- Cached quantized HRTF filter keys and skipped unused causal-ear Lagrange
  reconstruction at runtime (`QuestHrtf.h`, `sampman_android.cpp`).
- Fingerprinted active `ModelSets::ContentRoot()` in `SimulationReplay.cpp` with
  case-insensitive asset root matching (`BenchmarkIdentity.h`) and allowed 1:1
  cross-variant playback on portable routes when `MATCHED WORKLOAD` is OFF.

### Decoupled Setup & Launcher (`launcher-v1.0.0+`), Packaging & Xbox Converter

- **Decoupled Releases & Lean Game Archives**:
  - Decoupled Setup and the Universal Launcher into their own version track
    (`tools/LAUNCHER_VERSION` = `1.0.0`, `launcher-v1.0.0+`,
    [tools/LAUNCHER_CHANGELOG.md](tools/LAUNCHER_CHANGELOG.md),
    `.github/workflows/release-launcher.yml` with `--latest=false`) so GitHub's
    `/releases/latest` always points to the latest game release (`v0.9.14+`).
  - Made PCVR game release archives (`CLI.bat create-installers --pcvr`) lean
    (`app/`, `port-files/`, and `RELEASE-MANIFEST.json`, without duplicating the
    Launcher runtime); standalone headset builds download GitHub's automatic
    `Source code (.tar.gz/.zip)` archive from the game release.
  - Raised the Launcher minimum supported game floor to `v0.9.14` and added
    `MIN_LAUNCHER_VERSION=1.0.0` compatibility enforcement.
- **Original Xbox Converter**:
  - Restricted Forsyth vertex-cache optimization in `tools/modelsets/xbox-convert.cpp`
    to existing `TRILIST` mesh headers to fix retail Xbox `TRISTRIP` meshes
    (e.g., `bfinject.dff`), and added stale CMake cache cleanup in
    `OriginalXboxModels.cs`.
- **Tests**: Added Phase 1–4 Vulkan optimization suites, expanded HRTF,
  StandaloneDeviceProfile, simulation replay, and 43 Launcher/Setup xUnit checks.

## 0.9.13 — Release Candidate

Changes since the 0.9.12 release (`a045efd` through `1b856e6`). Quest 3 and
Windows PCVR retain release-candidate status. Standalone **Pico 4** is
experimental with initial hardware validation (PICO OS 5.13.8); standalone
**Pico 4 Pro**, **Quest 2**, and **Linux PCVR** remain experimental.

### Vulkan Renderer, Shaders & SpaceWarp

- **Sub-Allocator, 1× Mono Auxiliary Pass, Sky Dome & PCVR Visual Tier**:
  - Added a 16 MiB slab Vulkan device-memory sub-allocator (`vkmem_pool.h`,
    `vkmem.cpp`) for device-local buffers and images, packed skinning bone
    uploads (`vkskin.cpp`) to actual bone counts with 4 KB dynamic-UBO tail
    safety, and added a dedicated 1× mono multiview render pass
    (`gvk.monoRenderPass`) for vehicle mirrors, wrist panels, sniper scope, and
    LovePad camera.
  - Added lazy mobile depth allocation, mipmapped/BC texture array batching, a
    bindless descriptor table, sun shadows, a 360-degree horizon sky dome
    gradient (`rw_sky.vert`/`frag`), expanded dynamic lights (8 → 16), direct-to-swapchain
    passthrough PostFX bypass, optional PCVR HDR/ACES bloom and wet-road puddle
    reflections, optional 5-tap RCAS sharpening in `rw_postfx.frag`, and 16×
    default PCVR anisotropy (4× Android) while keeping static instancing/array
    batching active under effects for unaffected static geometry.
- **Sync, Caching, Staging & Validation Fixes**:
  - Added outgoing `VkSubpassDependency` on `sgsrConvertRenderPass`, opt-in
    `LIBERTYVR_VK_VALIDATION=1` validation layers, fixed 32-bit `surfaceProps.z`
    float bit-pack truncation, cached Neo gloss/mask textures and droplet
    descriptor views, kept `meshFrusta` culling and Hi-Z active with
    SGSR2/effects, shared persisted `VkPipelineCache` across compute, PostFX,
    SpaceWarp, and DesktopGpu paths, routed mip/block uploads through
    `allocateFrameStaging`, and pruned dead SGSR1/motion/BSS/PDA buffers.
- **SpaceWarp & Wet-Road Reflection Fixes**:
  - Added SpaceWarp dynamic object motion vectors and fixed Quest SpaceWarp
    flicker/desync, turn discontinuity, and `appSpaceDeltaPose`.
  - Enhanced Neo wet-road Fresnel sheen and fixed wet-road reflection
    gating/range, seamless chunks, chunk drops, hill slope cutoffs, puddle mips,
    near reflections, and normalized `dFdx`/`dFdy` tangents to eliminate
    near/angle cutoffs.

### OpenXR Runtime & Controller Input

- **OpenXR Features**: Added eye-tracked foveation, PCVR Variable Rate Shading
  (VRS), `LOCAL_FLOOR` reference space, layer settings, depth/cylinder/visibility
  mask support, palm pose, and Touch Pro haptics.
- **Input & Hand Posing**: Added radial stick curves, southpaw layout, full
  haptics, toggle grips, split action sets, and capacitive hand posing.

### VR Gameplay, Weapons, Scopes, Cheats, Comfort & Body IK

- **Interactive Cabin Sandbox Immersion (`VrSandboxImmersion.h`) & Driving**:
  - Added physical cabin gestures: a center-console drift handbrake lever with
    mechanical ratchet clicks, an overhead roof-console siren/lightbar switch,
    and interior/exterior car door handle grab-and-pull gestures to enter/exit
    vehicles.
  - Added steering caster, Dodo flight yoke controls, auto-holstering held
    weapons when entering a car in first-person Default driving mode, and
    defaulted forward vehicle fire to ON.
- **Two-Handed Weapons & 3D Physical Sniper Scope**:
  - Added weapon aim/throwing/recoil polish and moved Virtual Stock and
    per-frame cached aim smoothing into `BuildTwoHandRotation()` so the rendered
    mesh, laser, and bullets never diverge; fixed recoil pitch axis (`rotationY`)
    and Classic/Xbox flamethrower barrel axis.
  - Bound the stereo multiview pipeline during `gScopeLoadPass` lens replay so
    both eyes render in the 3D physical sniper scope, enabled one-handed scope
    activation, switched lens cap fitting to deterministic model-local bore, and
    expanded the eye alignment envelope.
- **Continuous Physical IRL Crouching, Body IK & Arrest Respawn Fixes**:
  - Added continuous gradual physical IRL crouching for both Classic PC and
    Original Xbox skeletons, guarded `UpdateRpHAnim` for non-skinned Classic
    player clumps, fixed Classic crouch forward detachment, Xbox physical crouch
    height lock, deep Xbox crouch spine flip, Xbox idle/crouch sway, and
    physical double-crouch during button crouch, and stabilized Classic/Xbox
    head/torso against walking bob when head bobbing is OFF.
  - Fixed arrest respawn crashes (`CPhoneInfo`, player ped deletion, and
    strict-aliasing UB).
- **Cheats, Comfort, HUD/PDA & Persistence**:
  - Added **INFINITE AMMO** (Weapons), **REPAIR CAR** (Vehicle Effects), and
    **ENEMIES IGNORE PLAYER** (General/Player; passive sight-scan only, still
    retaliates when provoked) cheats with 5-language localization.
  - Added comfort vignette, defaulted Full Physical movement direction to Head,
    re-tuned default Immersive wrist HUD layout (with one-time migration),
    defaulted LovePad 2001 PDA holster slot to Center Chest, added an
    upper-right PDA Map autorotate toggle with clipped rotated map tiles, fixed
    Optimizations menu subtitle overlap, and added atomic manual saves and
    persistent crash logs.

### Spatial Audio & Native Android Mixer

- **RT Mixer, Reverb, Occlusion & Haptics**: Fixed RT mixer locking and AAudio
  recovery; added FDN room reverb, Hermite resampling, dirty-skip HRTF
  optimization, audio occlusion, 90–120 Hz Doppler, audio ducking, and sub-bass
  haptics.
- **Minimum-Phase HRTF & Native Android Stream Mixer**: Upgraded HRTF filtering
  to minimum-phase (`QuestHrtf.h`) and added a native Android stream mixer
  (`NativeStreamMixer.h`).

### Launcher, Setup, Build System, CI & Modularization

- **Launcher & Setup**: Refactored Launcher and Setup to MVVM ViewModels with
  new `LibertySetup` xUnit tests, split large C# workflow classes into partial
  files, reorganized `tools/core` into domain subfolders and `tools/tests` by
  tier, resolved FFmpeg before local variant audio repair/prep, and
  distinguished radio AAC conversion from repair in asset logs.
- **Build System & Toolchain**: Added ThinLTO cache, re3 PCH, Android `-O3`
  tuning, single-source `overlay/VERSION` CMake integration
  (`LibertyVersion.cmake`), centralized .NET 10 configuration
  (`Directory.Build.props`, `Directory.Packages.props`, `LibertyTools.slnx`),
  portable `CMakePresets.json`, ReadyToRun publishing, opt-in Clang PGO, and
  retired legacy optional MSVC compatibility shims in favor of portable
  `llvm-mingw`.
- **Modularization, Testing & CI**: Modularized native VR/UI/profiler/PDA
  sources and `vehicle-editor`, extracted `QuestVrLocalization` tables,
  unpacked `EmbeddedTools.resx` into `tools/embedded`, consolidated deep root
  guides into `docs/`, wired 31 core C# tests into xUnit, promoted 11 host
  CTest suites, added C# parser fuzzing, C++ libFuzzer harnesses,
  Roslyn/clang-tidy checks, Java/CI tests, a Windows PCVR CI job, reusable re3
  assembly action, pinned Actions SHAs, Dependabot, Sigstore provenance, quiet
  CLI test/build/cleanup commands, `LibertyCli dev patch-show`, and fixed hunk
  line counts in `01-re3-core-platform.patch` and `04-re3-audio.patch`.

## 0.9.12 — Release Candidate

Changes since the 0.9.11 release (`ef65bd8` through `def16fa`). Quest 3 and
Windows PCVR retain release-candidate status. Standalone **Pico 4** is
experimental with initial hardware validation (PICO OS 5.13.8); standalone
**Pico 4 Pro**, **Quest 2**, and **Linux PCVR** remain experimental.

### Specialized Setup-Deployed Launcher Profiles & Lightweight PCVR Updates

- **Runtime Launcher Profiles (`LauncherProfile.cs`, `Program.cs`,
  `LauncherWindow.*.cs`)**: A single `LibertyVRLauncher` binary now supports
  three scoped runtime modes controlled by `launcher-profile.json` beside the
  executable (or `--profile` / `--mode` / `--install-root` CLI flags):
  - **`Full` (repository default)**: Unchanged all-in-one developer/builder
    Launcher covering both PCVR and standalone headsets.
  - **`PcvrPortable` (PCVR Lite)**: Deployed automatically by Setup into
    `<InstallRoot>/launcher/` with relative `installRoot: ".."` (keeping the
    entire install folder movable), isolated settings under
    `<InstallRoot>/user/configs/launcher`, and logs under
    `<InstallRoot>/user/logs/launcher`. Strictly scoped to that PCVR install —
    hides Standalone Headset/ADB, source builds, Manage Music, Vehicle
    Editor / Renderer Debug, and Builder Tool settings. Includes direct
    **Install PC Classic…** and **Install Original Xbox…** buttons on the
    **Appearance** page using bundled `xbox-convert` and `7za`/`7zz` so
    missing variants can be added later without re-running Setup.
  - **`StandaloneHeadset` (Headset Companion)**: Deployed automatically by
    Setup into `<Workplace>/HeadsetLauncher/` with isolated config/logs.
    Strictly scoped to standalone headset management over USB ADB — hides PCVR
    Play/builds, Tri-Pack III, PCVR Diagnostics, Vehicle Editor / Renderer
    Debug, and PCVR Builder Tools.
- **Convenience Wrapper Scripts & Target-Suffixed Shortcuts
  (`PortablePcvrSetup.cs`, `SetupInstaller.cs`, `PcvrShortcuts.cs`,
  `SetupWindow.axaml.cs`)**:
  - Setup writes a platform-appropriate wrapper script one folder above each
    deployed launcher: `<InstallRoot>/LAUNCHER.bat` (Windows) /
    `<InstallRoot>/LAUNCHER.sh` (Linux) above `launcher/`, and
    `<Workplace>/HEADSET-LAUNCHER.bat` / `<Workplace>/HEADSET-LAUNCHER.sh`
    above `HeadsetLauncher/`.
  - Desktop shortcuts are now clearly differentiated as **`Liberty City VR
    (PCVR)`** (pointing to `<InstallRoot>/launcher/LibertyVRLauncher(.exe)`)
    and **`Liberty City VR (Standalone headset)`** (pointing to
    `<Workplace>/HeadsetLauncher/LibertyVRLauncher(.exe)`), with both exposed
    on Setup's Ready screen.
- **Lightweight PCVR Update Archives & One-Click Self-Update
  (`PcvrPortableUpdater.cs`, `ReleaseInstallers.cs`, `CliRunner.cs`,
  `.github/workflows/release.yml`)**:
  - `LibertyCli create-installers` and the GitHub Release workflow now also
    package lightweight PCVR update archives
    (`Liberty-City-VR-<tag>-Windows-PCVR-x64-update.zip` and
    `Liberty-City-VR-<tag>-Linux-PCVR-x64-update.tar.gz` + `.sha256`)
    containing strictly `app/`, `launcher/` (+ helper tools & port overlays),
    `LAUNCHER.bat`/`.sh`, and `UPDATE-MANIFEST.json` — **never** `data/` or
    `user/`. Added `--update-only` and `--no-update-archive` CLI flags.
  - The **Update** page in **PCVR Lite** tracks GitHub releases, prefers the
    lightweight `-update` archive (falling back to the full Setup kit),
    verifies SHA-256 checksums, atomically swaps `<InstallRoot>/app/` with
    rollback, refreshes port overlay assets non-destructively while preserving
    original `data/` game files, mods, saves, and `vr_settings.ini`, and
    performs an OS handoff script swap + restart for `<InstallRoot>/launcher/`.

### Build & GitHub Actions Reliability

- **Portable MSYS2 Keyring Initialization in CI & Git Bash
  (`WindowsDependencyTools.cs`)**: Explicitly run MSYS2 post-install scripts
  and `pacman-key --init && pacman-key --populate msys2` (followed by
  `gpgconf --kill all`) when `/etc/pacman.d/gnupg/pubring.*` is missing or
  empty, fixing `Public keyring not found` / `keyring is not writable`
  failures on GitHub Actions `windows-latest` runners (and local Windows shells
  where `HOME` already points to an existing directory).

## 0.9.11 — Release Candidate

Changes since the 0.9.10 release (`4938972` through `0725f3a`). Quest 3 and
Windows PCVR retain release-candidate status. Standalone **Pico 4** is
experimental with initial hardware validation (PICO OS 5.13.8); standalone
**Pico 4 Pro**, **Quest 2**, and **Linux PCVR** remain experimental.

### Avalonia Liberty City VR Launcher, Dedicated `LibertyCli` & Streamlined Setup

- **Liberty City VR Launcher (`LibertyVRLauncher`, Avalonia 12.1.6)**: Replaced
  the legacy terminal Manager TUI with a native cross-platform desktop GUI
  (`LAUNCHER.bat` / `./LAUNCHER.sh`, hidden console startup on Windows,
  consistent `1400×1000` layout across PCVR and Standalone Headset modes).
  - **Launcher Home & Pre-Launch Asset Controls**: Auto-checks GitHub updates
    on startup (**Tagged Releases ≥ v0.9.11** or **Bleeding Edge `main`
    HEAD**), switches cleanly between PCVR and Standalone Headset without
    layout shifts, tracks installed PCVR versions right next to **Play**,
    provides one-click **Vehicle Editor** and **Renderer Debug** launch/build
    buttons, and adds direct **Pre-Launch Assets & Mode** controls for
    switching **PC Classic ↔ Original Xbox** (`ModelSet`), **Stock
    (Non-Upstate) ↔ Upstate Liberty**, and standalone **Original ↔ ASTC 6x6**
    textures before launching.
  - **Dedicated Appearance & Tri-Pack III Configuration (`PreLaunchAssets.cs`,
    `LauncherWindow.Appearance.cs`)**: Validates installed complete **PC
    Classic** and **Original Xbox** variants, updates `[VR]` keys in
    `vr_settings.ini` atomically without disturbing unrelated settings or
    comments (supporting standard `<data>/vr_settings.ini`, portable
    `<user>/configs/vr_settings.ini`, and standalone headset storage), and adds
    a PCVR-only **Tri-Pack III** secondary tab exposing all 10 in-game options
    (**HD Vehicles & Wheels**, **Police Car** Release/Beta, **Patriot Livery**,
    **Cuban Hermes Livery**, **Vehicle Data**, **HD HUD & Radar**, **HD
    Weapons**, **HD Fonts**, **HD Particles**, **HD Claude**) plus **Enable All
    HD** / **Disable All** presets.
  - **Unified Standalone Headset Refresh & APK Downgrade Guard**: Replaced the
    standalone check chip with an on-demand **↻ Refresh Headset** action that
    inspects the connected headset model, installed APK version (`versionName`
    / `versionCode`), installed PC/Xbox variants, active asset configuration,
    ASTC cache availability, and Upstate Liberty status in one pass. Prevents
    Android APK downgrades directly in the Launcher before builds start.
  - **Configuration Workflows**: Added auto-redirecting **Build & Install**
    game asset validation (jumping straight to **Settings** with red per-field
    highlights when an enabled PC or Xbox path is missing/invalid),
    color-coded **Mods** management, two-pane **Manage Music** (with `ffprobe`
    resolution fixes), dual PCVR/Headset **Transfer & Saves** with Upstate
    Liberty save format validation and partial/full ZIP export/import,
    **Update** (tracking tags `≥ v0.9.11` and `main` HEAD with safe checkout
    and restart), **Diagnostics** (with redacted diagnostics bundle export),
    and tabbed **Settings** with pinned Game Assets and auto-detected path
    indicators.
- **Extracted `LibertyCore` & Dedicated `LibertyCli`**: Factored shared domain
  logic into `tools/core/LibertyCore.csproj` and added headless
  `tools/cli/LibertyCli.csproj` (`CLI.bat` / `./CLI.sh`) covering
  `create-installers`, `build-pcvr` (including `--gpu-tests` / `--audio-tests`),
  `tool`, `privacy`, `dev`, `--vehicle-bridge`, `--hrtf`, and
  `--regression-check`.
- **Streamlined Graphical Setup (`LibertySetup`)**: Focused `LibertySetup` on
  guided first-time installation and updates, handing off post-install
  management cleanly to `LibertyVRLauncher`.

### Quick-Save Anywhere & VR Damaged Hood Gameplay

- **Quick-Save Anywhere (`bd5e1da`)**: Added quick-saving anywhere on foot or
  inside a vehicle with full pose and vehicle state restoration, integrated
  into the **LovePad 2001 (LoveOS 3.1) VR PDA** with a new **SAVE** tab
  alongside UI layout fixes.
- **VR Damaged Hood Setting (`307f61c`)**: Added configurable damaged hood
  visibility and behavior in first-person VR driving with **Cracked Latch**,
  **Breakaway**, and **Vanilla** modes.

### Expanded OpenXR Controllers, VR Comfort Presets & Differentiated Haptics

- **New OpenXR Controller Profiles (`e85cec2`)**: Added **HTC Vive**, **Windows
  Mixed Reality (WMR)**, and **HP Reverb G2** controller profiles alongside
  Quest Touch, Valve Index, and Pico 4 / 4 Pro.
- **VR Comfort Presets (`e85cec2`, `0e585e9`, `06e34ad`)**: Added selectable VR
  comfort presets surfaced in both the in-game VR Menu and the LovePad 2001
  PDA.
- **Differentiated Haptics (`e85cec2`, `cdfa544`)**: Added context-aware
  differentiated controller haptics wired into driving, vehicle interactions,
  and dashboard radio controls.

### Spatial Audio, HRTF Profiles, Custom `.hrir` & 3D Dashboard Radio

- **Selectable HRTF Head-Size Profiles & `.sofa` → `.hrir` Pipeline
  (`a421990`, `0e585e9`, `06e34ad`, `9111226`)**: Added selectable HRTF
  head-size profiles and custom `.hrir` table loading in the VR Menu and PDA,
  alongside an AES69 `.sofa`-to-`.hrir` converter tool, native validator, and
  `--hrtf` CLI workflow.
- **Diegetic 3D Dashboard Radio, Cabin Occlusion & Air Absorption (`c116798`,
  `cdfa544`, `0e585e9`, `06e34ad`, `4f17898`)**: Wired diegetic 3D dashboard
  radio panning, per-voice cabin occlusion low-pass filtering, soft-knee
  output limiting, and distance-based air absorption into spatial audio
  playback.

### Vulkan Rendering, OpenXR Extensions & Engine Modularization

- **Vulkan & OpenXR Enhancements (`6e996e8`, `4f17898`)**: Added persistent
  `VkPipelineCache`, bounded mipmap generation queue, lazy reflection render
  targets, lazy water normal texture creation, **`XR_META_local_dimming`**, and
  **`XR_META_foveation_eye_tracked`** support.
- **Modularization & Code Health (`d677eae`, `0b086d6`, `7528570`)**:
  Modularized monolithic XR, Vulkan, VR debug, weapon, and driving C++ units;
  split the re3 patch cleanly by subsystem (`patches/01-re3-core-platform.patch`,
  `02-re3-rendering-rw.patch`, `03-re3-gameplay-vr.patch`); eliminated
  nontrivial `memset` UB; silenced shader/enum warnings; and enabled
  `test-ragdoll-world`.

### Portable `llvm-mingw` Toolchain, Unified CI/CD & Visual Regression Harness

- **Portable `llvm-mingw` & Auto-Downloaded Build Tools (`4938972`, `f1fb982`,
  `33b61a9`, `48a7aaa`, `0f8ec7c`, `f73b6e4`, `7236e6e`, `0725f3a`)**: Migrated
  Windows PCVR, Original Xbox converter, Vehicle Editor, and test scripts from
  MSVC to portable **`llvm-mingw`** (UCRT x64), enabled Linux-hosted Windows
  x64 release installer cross-builds, added automatic SHA-256-verified portable
  CMake and Ninja downloads on Windows x64, and pinned `FfmpegTools` to a
  long-term retained end-of-month `FFmpeg-Builds` release
  (`autobuild-2026-11-30-12-45` / `ffmpeg-n9.1-7-gb19b76de55`) so clean Xbox
  ISO Setup installs no longer hit expired 14-day daily autobuild 404s.
- **Build System & Version Centralization (`7a1838b`)**: Deduplicated engine
  `OBJECT` libraries, added ThinLTO/sanitizers/compiler-cache build options,
  and centralized release metadata in `overlay/VERSION` (**0.9.11** / version
  code **911**).
- **Testing, Regression Harness & GitHub Actions CI/Release (`5d73d06`,
  `a389f18`, `67428d8`, `990aa30`, `28cbe17`, `2820c7c`, `1d64e26`,
  `0725f3a`)**: Added unified host CTest suite, xUnit `dotnet test` runner,
  visual/draw-call regression harness (`--regression-check`), native
  `--vehicle-bridge` and `--dev` maintainer CLIs, GitHub Actions CI jobs
  covering Privacy Guard, split patch verification, Linux PCVR + desktop test
  executables, and `.NET` suites, and a tag-triggered GitHub Release workflow
  that builds full Windows x64 and Linux x64 Setup kits via `LibertyCli
  create-installers` and drafts the release with `CHANGELOG.md` notes and
  auto-injected SHA-256 checksums.

## 0.9.10 — Release Candidate

Changes since the 0.9.9 release through `15ecc40`. Quest 3 and Windows PCVR
retain release-candidate status. Standalone **Pico 4** is experimental with
initial hardware validation (PICO OS 5.13.8); standalone **Pico 4 Pro**,
**Quest 2**, and **Linux PCVR** remain experimental.

### Standalone Pico 4 / 4 Pro Support & Baseline Profiles

- Lowered standalone Android `minSdk` from `32` to `29` (supporting PICO OS
  5.9+ on Android 10), marked `android.hardware.vr.headtracking` optional, and
  added `pvr.app.type=vr` in `AndroidManifest.xml`.
- Anchored the flatscreen theater quad in `LOCAL` (eye-level) space when
  available, added mutable sRGB swapchain selection with UNORM fallback, and
  enabled `XR_FB_color_space` (`XR_COLOR_SPACE_REC709_FB`) on Pico OpenXR
  runtimes for accurate color and brightness.
- Added `StandaloneDeviceProfile.h` and an XR2 Gen 1 default graphics and
  optimization baseline for **Pico 4** and **Quest 2** (Mipmaps OFF, Spatial AA
  OFF, FXAA Integer Stencil ON, World LOD Aggressive, Opaque Order Experiment
  ON, Classic Foliage Cutout ON, Occlusion Culling Aggressive, and a 140% Draw
  Distance baseline), while keeping **Pico 4 Pro** on Quest 3 defaults.
- Extended Manager, graphical Setup, Vehicle Editor (`device_bridge.py` /
  `main.cpp`), privacy rules, and tests (`test-standalone-device-profile.cpp`,
  Manager tests) for Pico 4 / 4 Pro standalone targets. Initial maintainer
  testing on a personal Pico 4 device (PICO OS 5.13.8) confirmed launch with
  game data, eye-level flatscreen menus, Pico sRGB rendering, and baseline
  in-game rendering; full campaign and sustained benchmarks await further
  testing.

### Multi-Controller Input Profiles & Preview Diagrams

- Added `VrControllerProfiles` registry supporting **Quest Touch** (including
  Touch Pro/Plus), **Valve Index**, and **Pico 4 / 4 Pro** controllers with
  immutable Default profiles, clone/remap/delete custom profiles, Valve Index
  force-gated grip, trackpad hysteresis, and `vr_input_profiles.ini`
  persistence.
- Extended OpenXR session bindings and interaction-profile detection
  (`xr_vulkan_session.cpp`) for Touch Pro/Plus, Valve Index, and Pico 4 / 4 Pro
  controllers.
- Added procedural Left + Right controller preview sketches with live binding
  callouts (`VrControllerDiagram.h`) in the Main/Pause Menu, VR Overlay, and
  LovePad 2001 PDA (`CTRL -> VIEW`), localized across all 5 supported game
  languages, plus unit tests (`vr_input_profiles_tests.cpp`,
  `test-pda-layout.cpp`).

### 2000s Radio Dashboard & Unified Touch / Laser Input

- Added `RadioBoardUi.h` with 1024x512 period-authentic 2000s car stereo
  themes (**LoveSonic CDX-2001 VFD** and **Maibatsu OEM double-DIN**) selected
  by vehicle model/class, rendered with textured stereo faceplates, 3D housing,
  and clean shutdown in `QuestRadio.cpp`.
- Removed the `InteractionMode` toggle so direct index-tip touch and Hold-X
  laser pointer coexist simultaneously on the radio board (matching the
  LovePad 2001 PDA), and updated `CUSTOM_RADIO.md` and radio/settings unit
  tests (`test-radio-ui.cpp`, `test-radio-touch.cpp`).

### Rendering, GPU Hi-Z Occlusion & ASTC Batching Optimizations

- **PCVR & Shared CPU/Upload Optimizations**: Added selective mirror culling,
  GPU `vkCmdBlitImage` mipmaps, pre-extracted frustum planes, deduplicated
  auxiliary checks, shared per-frame static buffer upload command buffers and
  persistent linear staging slabs, pipeline L1 caching, world backface
  early-out, `ProfileEntity` deduplication, view-filtered zero-allocation
  fading entity sorting, cached `VehiclePlacement` LiveStore metadata, and
  animation-gated `QuestRadio` VFD uploads.
- **ASTC 6x6 Static Array Batching & Pre-Render Hot Paths**: Enabled ASTC 6x6
  opaque textures as static array copy sources with format-segregated pages,
  inline O(1) `VulkanRaster` array-slot caching, raised
  `StaticArrayBatch::MaxPages` from `32` to `64` (keeping the 24 MiB total / 10
  MiB other VRAM caps) to eliminate page-count limit fallbacks, enabled UNORM
  compressed alpha analysis (`ASTC_6x6`, `BC1`–`BC3`) and D3D8 alpha-bounds
  caching on ASTC hits (`QuestAstcCache.h`), added `treepatch` to foliage
  cutout matching, replaced Upstate trait linear scans with O(1) caches,
  skipped distant/LOD tree shadows and wind bends, and added
  `GetPreRenderModelMask` + `PreRenderEntityFast` + contiguous alpha entity
  iteration.
- **Foliage Cutout Instancing & Visibility Fix**: Reset stale
  `ent->bDistanceFade = false` on solid `VIS_VISIBLE` returns in
  `CRenderer::SetupEntityVisibility` and `SetupBigBuildingVisibility`
  (`patches/01-re3-liberty-vr.patch`), extended `StaticInstances` to
  single-pass cutout foliage billboards (`<= 96` indices) with screen-disjoint
  crossing proofs, and eliminated unnecessary single-mesh cross-array batch
  fallbacks to restore repeated road instancing.
- **Adaptive GPU Hi-Z Occlusion**: Rewrote `rw_hiz_reduce.comp` as a
  cooperative 4-threads-per-cell reduction (`16x16` dispatch, `textureGather`
  on non-MSAA); scaled `HizDepthGuard` to infinite-far standard-Z with
  `HizMotionPad` and affine 3x4 Eye-0-first rejection; tightened in-vehicle
  `nearCutoff` (`3.5 m` -> `2.5 m`); and added `WorldOcclusion::AdaptiveGate`
  with weighted yield scoring, fast low-yield probe abort (`2+2` frames,
  stepped cooldown `45 -> 75 -> 120`), and pose/candidate-surge early wake.
- **Expanded WorldBackface Certification**: Added `OpenBottomOutward()` and
  `ViewerOutsideBox()` (`WorldBackface.h`) to certify buildings without
  underground floors, and independent opaque submesh certification
  (`isBackfaceOpaqueMesh()`) on mixed-alpha atomics.
- Verified across host unit suites, Windows PCVR CTest checks, and personal
  Quest 3 benchmark routes.

### Setup, Asset Verification, Update Checks & Updated VR Defaults

- **Verify-and-Skip Asset Pipeline & Settings Preservation**: Added variant and
  mod integrity verification with targeted repair across Windows PCVR, Linux
  PCVR, and standalone Quest/Pico installations (`AssetVerification.cs`), plus
  portable configuration routing and non-destructive INI merging
  (`IniMerge.cs`) for `vr_settings.ini` and `radio_board.ini`.
- **GitHub Release Update Checks**: Added release availability checks in
  graphical Setup, the terminal Manager, the PCVR in-game About screen, and
  opt-in standalone APK builds (`-PlibertyvrUpdateCheck`).
- **Adaptive Setup Step Indicator & Standalone Install Fixes**: Added an
  adaptive Windows XP-style vertical installation step sidebar in graphical
  Setup (`SetupInstaller.PlanSteps`, granular `InstallStage`/detail reporting
  across `PortablePcvrSetup` and standalone `Workflows.Build`). Replaced
  `adb shell chmod` and `mkdir -p` during standalone port refresh/repair with
  `SaveProvider` `mkdir` calls, fixed mixed-case `overlay/gamefiles` hash
  matching, and surfaced exact `INSTALL_*` ADB error tokens in Manager and
  Setup (`Workflows.FormatAdbInstallError`).
- **Updated Default VR Settings & Standalone Refresh Rates**: Enabled **Body
  IK**, **Sitting Body IK**, **Immersive Fall View**, and **Stereo Cutscene
  Mode** by default; disabled all-cars virtual wheel and vehicle grip
  highlights by default; enabled **Colt45 and SMG dual-wield** by default and
  removed the dual-wield toggle row from Weapons settings; displayed the legacy
  OpenXR About overlay on initial launch; preserved PC-first asset selection on
  standalone installs when PC or PC + Original Xbox are installed; kept
  **Upstate Liberty** disabled by default on standalone installs; recognized
  **Pico 4 Ultra** (`A9210`) alongside Pico 4 Pro for Quest 3 graphics
  defaults; and set default standalone refresh rates to **120 Hz** (Quest 3 /
  3S) and **90 Hz** (Quest 2, Pico 4, Pico 4 Pro, Pico 4 Ultra).

### Tooling, Diagnostics & Release Packaging

- Restricted `PerfCaptureProvider` `openFile` writes strictly to
  `replay/<timestamp>-<id>.sim.csv` inside `simulation-replays` for ADB-only
  Scoped Storage-compatible replay route uploads while keeping profiler
  captures, logs, RenderDoc dumps, and asset reports read-only.
- Updated Android, CMake, Vulkan, diagnostic, Manager, and in-game versions to
  **0.9.10**, with Android and OpenXR application version codes set to **910**.
- Unified README terminology around **PC files** (Steam or original CD
  version), added the **UnflatVR** project tracking link and team
  acknowledgment, and updated platform and setup documentation for Pico 4 / 4
  Pro standalone targets.

## 0.9.9 — Release Candidate

Changes since the 0.9.8 release through `36c8d46`. Quest 3 and Windows PCVR
retain release-candidate status. Linux PCVR and Quest 2 installation remain
experimental.

### LovePad 2001 (LoveOS 3.1) Multi-App PDA

- Extended the 3D world-space **LovePad 2001 (LoveOS 3.1)** into a multi-app VR
  PDA with a Home screen, physical bezel navigation (`Home`, `Prev/Next Page`,
  `Lock/Unlock` with thumbstick navigation and drowning/fallback auto-lock),
  persistent handheld app/page state, and touch collision stop at the screen
  glass.
- Added **Game** (New Game, Load with mission names, and Delete confirmation),
  **Map** (HD and Upstate Liberty TXD support, touch/ray panning, logarithmic
  zoom, `Track` toggle, center-once `Loc`, and `X` waypoint mark), **Logs**
  (`Stats` and `Brief` tabs), and a portable **Music** player (Radio + MP3 with
  an LCD dot-matrix visualizer and simultaneous playback in non-radio special
  vehicles).
- Added a **Camera** app with rear and mirrored `Front` selfie modes, player
  head and held-weapon visibility, zoom controls, multi-aspect PNG capture
  (`16:9`, `16:10`, `4:3`, `1:1`), and PDA-frustum entity un-culling.
- Added per-PDA **Screen Anti-Aliasing** (enabled by default) and localized
  strings across all 5 supported game languages for all new LovePad OS 3.1
  entries.

### VR Hands & Interactions

- Replaced the previous UltimateXR VR hand models with rigged **PolyOne Studio
  VR Hands** (CC BY 4.0) baked into a `UXRH` v2 3x3 pose grid (9 poses) to
  eliminate half-press finger shrinking and add a colinear index pointing pose.
- Added `UXRH` v2 support and forearm-anchored 2-bone wrist-bend skinning in
  `VRHandModel` and `VrBodyIK`.
- Enabled the pointing pose for PDA laser/proximity interaction and radio
  dashboard touch, with a fingertip-anchored PDA laser ray.
- Updated weapon grip defaults for the new hand grip pocket (shared across
  Classic, Original Xbox, and Tri-Pack III), tuned the PDA hold grip, refreshed
  and re-sealed existing managed Windows variants in
  `Workflows.RefreshWindowsPortFiles`, and updated CC BY 4.0 attribution in
  `NOTICE.md` and `overlay/gamefiles/models/vrhands/SOURCE.md`.

### Pause Map & Rendering

- Added target-specific HD pause-menu map TXD support (`1024x1024`/tile on
  Quest, `2048x2048`/tile on PCVR) with stock and Upstate Liberty variants,
  automatic fallback to `menu.txd`, shared `models/menu_map_*.txd` resolution
  across PC Classic and Original Xbox asset variants in `ModelSets`, trilinear
  mipmap filtering on Vulkan, clean TXD slot unloading, and the reproducible
  `tools/modelsets/generate-hd-menu-maps.py` generator script.
- Mapped VR Right Trigger/Grip to zoom in and Left Trigger/Grip to zoom out on
  `MENUPAGE_MAP`, updated the pause-map legend to VR controller labels, and
  fixed horizontal pause-map stretching on the 16:9 VR theater screen via
  `CMenuManager::GetMapSizeX()` across tiles, radar blips, waypoint placement,
  pan speed, and clamping.

### Release & Packaging

- Updated Android, CMake, Vulkan, diagnostic, Manager and in-game versions to
  **0.9.9**, with Android and OpenXR application version codes set to **909**.
- Updated project credits and planned-development documentation to note that
  **Gemini 4** models have been used since 0.9.7 and currently handle planned
  development.

## 0.9.8 — Release Candidate

Changes since the 0.9.7 release through `070dd3a`. Quest 3 and Windows PCVR
retain release-candidate status. Linux PCVR and Quest 2 installation remain
experimental.

### VR UI & Localization

- Added the 3D world-space **LovePad 2001 (LoveOS 3.1)** VR PDA menu as an
  in-world VR overlay replacer, with refined holster proximity, weapon
  priority, pause focus, and hand rotation.
- Translated VR settings and LovePad 2001 PDA menus across all 5 supported
  game languages.

### Gameplay & Calibration

- Calibrated VR 100% traffic and pedestrian density to match stock `re3`.
- Updated Android, CMake, Vulkan, diagnostic, Manager and in-game versions to
  **0.9.8**, with Android and OpenXR application version codes set to **908**.

## 0.9.7 — Release Candidate

Changes since the 0.9.6 release notes through `58f07fa`, plus updated default
rendering optimizations. Quest 3 and Windows PCVR retain release-candidate
status. Linux PCVR remains experimental. Quest 2 installation remains
experimental pending hardware validation.

### Tri-Pack III modset (Classic assets)

- Added **Tri-Pack III** modset support for Classic PC assets, including the
  60-vehicle pack with per-model VR cockpit, mirror, speedometer and radio
  calibrations, a Release or Beta Police Car choice, Tri-Pack weapon fits,
  an airport runway test scenario, and Setup/Manager installation workflows.
- Enabled Tri-Pack III alongside Upstate Liberty, fixed Tri-Pack particle
  transparency, kept Tri-Pack wheels out of reserved vehicle debris slots, and
  kept non-IMG `MODELFILE` assets resident across save loads.

### Rendering and runtime optimizations

- Added Vulkan/OpenXR renderer optimizations: hardware Fragment Density Map
  foveated rendering (`OFF`, `LOW`, `MEDIUM`, `HIGH`, `DYNAMIC`; defaults to
  `MEDIUM` on Android), GPU compute Hi-Z world occlusion culling across both
  eyes for all entities (buildings, vehicles, peds and objects) with
  compatibility for world backface culling, improved static instancing and
  texture-array batching, and experimental OpenXR SpaceWarp motion-vector
  frame synthesis (opt-in).
- Pre-enabled the high-impact rendering optimizations by default in VR
  settings: **World Occlusion** (GPU Hi-Z), **World Backface Cull**,
  **Static Instancing**, **Static Submission Cache**, **Static Mesh Frustum
  Cull**, **Static Texture Array Batching**, **Cross-Object Array Batching**,
  **Opaque Mesh Batch**, and **Masked Alpha Pass Skip**. Experimental
  SpaceWarp, Opaque Order Experiment and Classic Foliage Cutout remain opt-in.

### Setup, Manager and packaging

- Added Windows and Linux PCVR release installer creation to the Manager
  (native Windows ZIP and WSL-assisted experimental Linux tarball on Windows,
  native tarball on Linux).
- Improved PCVR builds with an optional desktop renderer debug viewer,
  portable Vulkan SDK support and persistent Windows dependency handling.
- Set Night Shift as the PCVR game icon and shortcut artwork.
- Updated Android, CMake, Vulkan, diagnostic, Manager and in-game versions to
  **0.9.7**, with Android and OpenXR application version codes set to **907**.

## 0.9.6 — Release Candidate

Changes since the 0.9.5 release notes through `a71b14b`. Quest 3 and Windows
PCVR retain release-candidate status. Linux PCVR remains experimental. Quest 2
installation is experimental, with launch, gameplay and performance still
pending hardware validation.

### Setup and installation

- Added graphical Setup for Windows and Linux. PCVR Setup supports both local
  source builds and prebuilt kits. Its portable layout puts the executable in
  `app`, prepared game content in `data`, and saves and settings in `user`.
- Setup can install Upstate Liberty and bundles the Xbox conversion tools in its
  release kits. Setup and the terminal manager support an explicit opt-in for a
  trusted US Xbox ISO that fails the retail fingerprint check, subject to title,
  region, required-file and conversion checks.
- Quest Setup asks for Android SDK license consent before installing missing SDK
  packages. Setup and the manager can deploy the shared Quest APK to Quest 2
  experimentally. See the [Setup guide](tools/setup/README.md).
- Updated the Flat2VR Discord channel link.

### Gameplay and VR controls

- Added individually adjustable first-person vehicle mirrors for PC and Original
  Xbox assets, with tracked-hand reflections and per-mirror aim, distance,
  resolution and update interval settings in VR and the vehicle editor.
  The editor also reads prepared PC and Xbox variants with matching placements.
- Added HUD notification visibility settings. Fixed HUD text clipping into
  geometry, kept the HUD inset consistent across fades, and corrected tutorial
  control labels for both asset bases.
- Made Show Car Windows work across Default, Motion and Immersive first-person
  driving. Restored the dashboard HUD in first-person Default, corrected
  third-person grip, handbrake and radio input routing, and moved forward
  drive-by shot origins to the driver seat.
- Applied weapon aim offsets and local rotation calibration to tracked weapons
  and guarded the VR camera during player outfit changes.
- Fixed wrecks and abandoned cars going to sleep in midair and corrected player
  body contact with unattended cars. Bounded collision-ray traversal to the
  world grid.

### Rendering and runtime

- Improved Quest world submission, stereo mesh culling, static road and building
  batching, and texture residency. Added replay metrics and reduced texture
  replacement scans by deferring searches until layers can be reused.
- Added optional Quest 3 ASTC texture caches and an opt-in Classic Foliage Cutout
  setting. See the [asset guide](overlay/docs/QUEST_MODELSETS.md#quest-3-texture-comparison)
  and [capture guide](overlay/docs/PERFORMANCE_CAPTURE.md).
- Added a 50% VR render scale preset and made OpenXR initialization prefer 1.1
  with a 1.0 fallback.
- Updated Android, CMake, Vulkan, diagnostic and in-game versions to **0.9.6**, with
  Android and OpenXR application version codes set to **906**.

## 0.9.5 — Release Candidate

Source-build release covering changes after the 0.9.0 release commit `4fea4ff`,
including the RC version update and subsequent PCVR mixer fix. Quest 3 and Windows PCVR share
release candidate status. The maintainer completed the main story, all payphone
missions and the off-road missions on Windows PCVR with Original Xbox assets and
Upstate Liberty enabled after the reported progression blockers were fixed. Linux PCVR
includes the shared fixes and remains experimental pending a native retest.

### Added

- Added a headset-independent desktop renderer debug viewer and manager workflow.
  It supports Classic/Original Xbox and Upstate worlds, ImGui flycam controls,
  synthetic stereo, rendering visualizations and statistics, and camera-path
  recording, playback and batch reports. It uses the game's production LOD
  distance policy. See [renderer debug viewer](overlay/desktop/RENDER_DEBUG.md).
- Added **Settings > Locomotion > Fall View**. The optional Immersive view follows
  the animated head through long falls, hard landings and recovery. Standard is
  the default.
- Added a VR cheat that blocks NPC entry and carjacking while the player drives,
  while preserving normal exit and mission lock behavior.

### Changed

- Updated package, CMake, diagnostic and in-game version strings to **0.9.5**,
  with Android and OpenXR application version codes set to **905**. The main
  menu and VR About page now show **Release Candidate**.
- Reworked the VR mission selector layout to show the selected category above
  its mission list and give the rows more room.
- The Audio and Radio settings keep PC station logos. Original Xbox stations
  use text labels while retaining station previews and selection highlighting.

### Removed

- Removed the experimental label from Windows PCVR in the manager and current
  platform documentation.
- Removed mismatched PC station artwork from the Original Xbox radio strip and
  redundant test-tool and script-table copy from the VR mission selector.

### Fixed

- Fixed effects crackling in crowded PCVR scenes. The mixer sums voices before
  clipping the stereo output. A native Linux PCVR playtest confirmed clean
  playback in dense pedestrian and vehicle traffic.
- Corrected VR mission selection and start locations, including off-road and
  remote-control missions. RC chase-camera effects now stay aligned with the
  remote vehicle.
- Credited kills made with the tracked Uzi during **Uzi Money**.
- Restored Predator, Rhino and Firetruck weapon input in both vehicle views and
  prevented the in-vehicle shortcut from opening the cheat menu.
- Restored fire truck water cannon range at VR refresh rates and made scrolling
  billboards advance at their intended speed at high frame rates.
- Corrected the flipped gameplay head UVs for Maria, Curly Bob and Catalina in
  the Original Xbox model conversion. Existing Xbox variants need a fresh ISO
  import to pick up the corrected models.
- Moved PCVR saves to the persistent user directory. Missing manual slots and
  autosaves migrate from legacy content directories without overwriting existing
  saves, with separate folders for the base game and Upstate Liberty.
- Stopped NPC taunts when the speaker dies.

## 0.9.0 — Release candidate

Source-build release covering all 31 commits after the 0.8.5 baseline
`6fbb67dd29`, beginning with Windows game integration `136ca86ef0` and ending
with `6f13a4b` (2026-11-14), plus the version and patch consolidation below.
Quest remains playable with finishable main missions; Windows and Linux PCVR
are available to build and play, with experimental desktop compatibility scope.
No APK, desktop binary release or original game assets are supplied.

### PCVR builds and shared maintenance

- Build Windows x64 PCVR on Windows and Linux x64 PCVR on Linux through the
  manager's Build and install, Launch PCVR and PCVR diagnostics pages, or the
  shared desktop CMake workflow. Outputs, dependencies, installations, game data,
  preferences and saves are isolated by target; desktop workflows do not use ADB.
- Migrated both desktop targets to **SDL3** for windowing, Vulkan surfaces,
  keyboard/mouse/gamepad input and audio output, and **FFmpeg** for media
  decoding. The game, OpenXR integration, librw Vulkan renderer, shaders and
  spatial/HRTF mixer remain shared; Quest retains its Android platform services.
  This replaces duplicated Windows-specific desktop services with a common
  implementation for maintainability. The old Windows backend remains an
  explicit CMake fallback while broader desktop acceptance continues.
- Added pinned, checksummed SDL3/FFmpeg source dependency builds and local
  packaging with libraries, notices, FFmpeg configuration and matching archives.
  Linux builds missing dependencies automatically at the default prefix;
  custom prefixes require a complete build. FFmpeg playback links its libraries
  directly, supports the existing ADPCM/ADF radio formats and common audio
  formats, and disables network protocols and unnecessary codecs.
- Added shared audio-output selection, OS-default routing, disconnected-device
  fallback/reconnection and silent recovery when no output exists. Fixed Linux
  build/header compatibility, linked OpenXR runtime manifest resolution and
  imported Xbox audio filename casing. Keep native X11/Wayland, other runtimes
  and device-routing acceptance distinct from compilation and dummy-audio tests.
- Recorded Windows/VirtualDesktopXR stereo, tracking, input and audio validation.
  Native Linux CachyOS/WiVRn build, launch, PC/Xbox audio, first-mission completion
  and saving were confirmed on 2026-11-14. This does not establish all Linux
  distributions, X11/Wayland combinations, later missions or save-loading coverage.
- Added portable `app/current` PCVR installations, recoverable archival/rollback,
  migration from legacy current pointers, build IDs and executable-relative
  data/save configuration. Installed-version selection, manual launch paths and
  optional Windows/Linux desktop shortcuts support launching outside the manager;
  enabled Upstate dispatch and separate expansion saves are preserved.

### Assets, gameplay, rendering and tools

- Added independent complete PC and Original Xbox asset variants on Quest and
  PCVR, imported from locally owned sources. Selection shares personal settings
  and saves within a target while preserving target isolation, verified staging,
  retained backups and existing legacy data. Required Xbox content comes from a
  local disc image. Updated bundled Xbox vehicle placement defaults.
- Fixed the Xbox camera tutorial freeze with controller-action aliases, bounded
  message substitution and bounded font token scanning.
- Fixed skinned hands and holstered weapons during vehicle entry/exit for PC and
  Xbox Claude; preserved native jumpsuit hands outside those transitions. Steering
  grips now survive dashboard interaction. Latest Neo road-gloss lighting uses
  the world sun direction instead of rotating highlights with the player's body.
- Fixed Xbox additive particle alpha/lifetime fades and render-state restoration;
  existing assets need no reconversion. Fixed car horn sample-rate pitch and
  asynchronously starting/looping PCVR music being cancelled prematurely,
  including the truncated Xbox mission-passed cue. The SDL/FFmpeg backend now
  supplies the common desktop media path; earlier Windows backends are described
  in the detailed integration record below.
- Fixed PCVR startup menus appearing at the wrong height before tracking is ready;
  the theatre remains view-relative until a focused valid head pose can anchor it.
- Restored the Weapons cheat submenu with individual weapon grants. Vehicle
  invincibility now applies to Claude's driven vehicle and restores its saved
  protection on disable, exit, vehicle change or deletion, preserving native
  mission/model protection. Fixed Upstate mission-retry checkpoint handling.
- Added both-grips + Y Simulation Replay and in-car both-grips + B cheats shortcuts,
  consuming held chords until release. Replay can prepare the recorded vehicle,
  seat the player, restore its start state and repeat 1–10 passes with independent
  reports/captures; stopping or failure cancels the remaining passes.
- Separated the FPS overlay from performance recording and removed duplicated
  PCVR statistics. Added detailed rendering/occlusion diagnostics, sampled native
  pass GPU timings, conservative clipped-polygon coverage, depth reuse and clipping
  fast paths, stereo previews, Quest depth-rejection/LRZ transition diagnostics,
  manual RenderDoc capture and persistent per-demo automatic capture at completed
  playback FPS minima. These diagnostics do not imply measured Quest speedups.
- Added target-aware PCVR Upstate Liberty installation/activation, matched
  Quest/PCVR replay benchmarks and workload profiles, cross-target vehicle-editor
  templates/transfers and live acknowledgement, desktop preview/input, color-space
  fixes and texture upload/streaming fixes, detailed below.
- Improved manager file-browser roots and synchronized tree navigation, and opened
  the Windows launcher in classic Console Host for Virtual Desktop touch taps.
  Updated agent guidance to separate host/target validation and local-only data.
- Set Android version name, shared native/menu version, desktop CMake and
  diagnostic text to **0.9.0**, and Android/OpenXR application version codes to
  **900**. Historical release entries and synthetic legacy-version fixtures stay
  unchanged.
- Consolidated all **90** build patches into `patches/01-re3-liberty-vr.patch`.
  Both the old stack and the flat patch produce byte-identical upstream source
  trees (678 files). Every target already uses the same guarded engine source,
  so a single diff avoids overlapping common/platform patch dependencies.
  Source fingerprints include patch bytes/names and versioned native inputs;
  regenerate matched benchmark captures on both targets for 0.9.0 rather than
  comparing them as source-identical to pre-consolidation builds.

### Detailed integration record

The following records the desktop integration work and validation as it landed;
shared SDL3/FFmpeg services and portable current installations above supersede
initial Windows-only backends and installation pointers.

- Recorded maintainer validation of native Linux PCVR on CachyOS/WiVRn:
  successful build and launch, PC and Original Xbox audio, first-mission
  completion and saving (2026-11-14).
- Fixed Upstate Liberty mission retry snapshots being skipped on Quest and
  PCVR because its scripts set the mission flag before the cutscene checkpoint.
  Replay saves now preserve that flag; ordinary quicksave restrictions remain.
- Fixed lowered Porsche-family car horn pitch with Original Xbox audio. The
  shared Quest/PCVR horn path now scales the PC vehicle tuning to the loaded
  sample's authored rate (32 kHz for Xbox versus 11.025 kHz for Classic), while
  preserving each car's pitch variation and Classic playback.
- Fixed Windows DAT `CDIMAGE` archives bypassing mod overlay resolution. Upstate
  map definitions could load while its geometry archive was never registered,
  leaving missing terrain/buildings. Added an archive-opening diagnostic that
  uses the production Windows streamer without requiring a headset.
- Extended Mods with a Windows PCVR target for pinned Upstate Liberty v1.1.2
  installation, status, enable/disable and deletion. Launch PCVR selects the
  separate expanded engine after verification; Classic/Xbox saves and base data
  remain separate. Added native package/early-exit and manager lifecycle/UI checks.
- Added Quest/Windows target selection for Original Xbox asset installation and
  reuse of fully verified prepared collections. PCVR uses checksummed local
  staging, rollback and retained backups; Quest backups are retained too. Staging
  and backups remain outside the active asset fingerprint roots.
- Fixed Windows asset-source preferences to use the active game-data INI rather
  than the executable directory, matching the VR menu and isolating installations.
  Windows data preparation/builds now copy the same bundled vehicle defaults as Quest.
- Extended the vehicle editor with PCVR import, preview, atomic installation,
  restore and live reload acknowledgements. Templates are shared; personal/legacy
  layers, review state and import baselines are separate by target. Added explicit
  selected-field copying between target overrides and optional shared-template
  replacement during import, retaining merge/conflict protection.
- Renamed the editor's Modern asset label to Original Xbox while preserving its
  calibration IDs and old preferences. Existing wheel, dashboard, HUD, radio/music
  and speedometer controls work with both target workflows. Added target/path CLI
  overrides, configured ADB fallback, a canonical embedded bridge source and
  synthetic local-transfer checks.
- Benchmark inventory/alignment commands can use an optional local request's
  settings, allowing separate Xbox benchmark directories without changing global paths.
- Validated Original Xbox visuals/audio and three matched replays on each target,
  with zero dropped capture rows and ~120 FPS PCVR delivery. Verified live PCVR
  vehicle-template acknowledgement with a zero-field-change deployment and backup.
- Added bounded Windows OpenXR pacing diagnostics separating wait, begin, local
  frame work, end/submission, predicted period and actual display refresh. Physical
  matched runs passed on both targets; PCVR's observed 90 FPS with reported 120 Hz
  was traced to a headset-side SideQuest optimizer profile limiting Virtual
  Desktop to 90 FPS. The user corrected that profile and completed three matched
  gameplay runs at 120 FPS. HEVC and H.264 were not the cause.
  The data-free renderer also reports rendered frame/submission timing so runtime
  pacing can be isolated from re3, assets, gameplay and desktop preview costs.
- Added local asset inventory and Quest-aligned benchmark preparation commands.
  SHA256-verified copies use a new isolated data/save directory, exclude PC-only
  benchmark assets and preserve originals. The Android read-only provider exposes
  only the scoped game-asset roots to authorized local root/shell callers.
- Replaced the performance recorder's contended producer mutex with a bounded
  single-producer/single-consumer queue. Samples are dropped only when full;
  ordered multi-wrap delivery and shutdown draining have regression coverage.
- Added captured Quest 3 rendering workload profiles: allowlisted in-memory settings,
  exact output extent/effective MSAA, stereo benchmark geometry, anisotropy and
  optional Vulkan feature restrictions. Manager launch and CLI select the profile
  independently of game target; blank restores native PCVR on restart. Saved
  graphics preferences are preserved. Desktop timings are explicitly PC measurements.
- Added matched route playback with fixed noon/sunny conditions, environment
  restoration, source/asset/tape identities and desktop mirror suppression during
  measurement. Canonical completed duration avoids frame-step-dependent report drift.
- Added local benchmark diagnostic collection and comparison commands. Comparisons
  reject mismatched/incomplete/dirty captures and report CPU/frame-interval
  percentiles plus deduplicated delayed GPU source samples, without predicting
  Quest performance from desktop timings. Ambient simulation remains nondeterministic.
- Routed Quest benchmark collection through the existing read-only Android
  diagnostics provider, extended its allowlist for numeric profile exports, and
  made missing/inaccessible captures an explicit error. Scoped-storage devices
  no longer silently produce an empty collection.
- Made replay status/help text visible on native settings pages and logged distinct
  vehicle-model, handling and asset-selection rejection reasons for failed starts.
- Added portable V3 replay handling metadata after the physical test exposed
  different Android/Windows handling hashes. Numeric compatibility checks bound
  rounding differences and require exact flags; legacy exact-matching setups can
  create upgraded copies while preserving original tapes. Matched playback now
  defaults on, with an explicit live-world option.
- Initialized the Windows profiler output directory before engine startup, fixing
  replay aborts when auto profile could not start. Physical PCVR playback and
  closed frame/session/profile/draw capture output were confirmed afterward.
- Separated runtime display-rate reporting from application/reprojection pacing,
  checked profile snapshots against recorded fingerprints, tolerated sub-millihertz rate rounding,
  and attributed recorder-row loss separately from rendering-state changes.
- Scoped source identities to native/shader/build/platform inputs and the pinned
  re3 base, normalizing line endings and excluding documentation so host checkout
  conventions and documentation edits do not invalidate equivalent code builds.
- Fixed adopted Vulkan device capabilities to reflect enabled features instead of
  all physically advertised features. Fixed desktop input adapter header ordering
  and updated the replay test fixture for the current native menu interfaces.
- Documented profile export, local route transfer, repeated measurements and limits
  in `BENCHMARKS.md`; added parser, settings-preservation and report regression checks.
- Added a Windows desktop eye preview with an ImGui controls panel and F1–F12
  shortcuts: eye selection, square/cropped framing, windowed/borderless/fullscreen
  modes, mouse capture, input toggles, statistics and reset. Pictures downscale
  without upscaling, with black borders around unused space; theatre menus retain
  their full aspect ratio. Preview preferences use the isolated PCVR user directory.
- Added focused desktop keyboard/mouse and XInput gamepad control of menus and
  movement/driving alongside tracked VR input. ImGui captures its own input;
  focus loss clears held controls and releases the cursor. The console stays open.
- Added same-device Vulkan preview rendering with nonblocking frame acquisition,
  resize handling, desktop-only UI and correct eye color interpretation. Included
  ImGui notices in installed packages and validated them before publication.
- Added preview sizing/input policy checks and a synthetic desktop GPU test for
  presentation, eye/framing/window shortcuts and focus recovery. All nine Windows
  checks passed; the user confirmed preview options and desktop controls work.
- Integrated Windows PCVR into the manager: Build and install now selects Quest
  or Windows, with separate options and output/data/save directories. Old settings
  retain Quest defaults; switching targets preserves draft options and Cancel
  discards edits. Existing Quest actions and Android identifiers are unchanged.
- Added Windows x64 MSVC/CMake/Ninja/Vulkan tool checks, clean pinned re3 assembly,
  Release compilation and CTest. GPU/audio checks are explicit options. The pinned
  OpenXR source loader supports local/offline sources and the existing download
  preference; Windows builds do not invoke Android tools or ADB.
- Added CMake local installation of the game, diagnostic, loader and notices.
  Manager installs are versioned and publish their current pointer only after
  required files pass validation. Previous builds, prepared assets and saves remain
  intact. First-time data preparation is explicit and requires locally owned assets.
- Added Launch PCVR and PCVR diagnostics pages and CLI actions. They validate the
  active x64 runtime without changing runtime selection and run bounded Vulkan/XR
  probes, with actionable missing-headset errors. Launch monitors the game until
  exit, uses isolated data/saves, and supports cancellation without a playtime limit.
- Added regression coverage for installation publication failures, path isolation,
  old settings, exact launch arguments, runtime manifests and probe cancellation.
  Added terminal UI checks for target switching, Cancel and PCVR action pages.
- Fixed compiler-header quoting for Ninja/MSVC builds and case-insensitive Windows
  compiler-environment lookup discovered while validating the manager workflow.
- Fixed black world textures after loading a save: large load/restart upload bursts
  could make desktop Vulkan drivers reject a frame submission with host-memory
  exhaustion. Submissions now contain at most 64 command buffers, preserving queue
  ordering and a final frame fence without per-batch GPU waits. Added a 4,096-upload
  stress test that reproduced the failure before the fix and verifies texture colors
  in both eye layers after it. The user confirmed normal world rendering after
  loading the same save through the manager-installed corrected build.
- Fixed a major discrete-GPU texture loading/streaming bottleneck: alpha-weighted
  mip generation no longer reads uncached Vulkan staging memory. When the actual
  upload allocation lacks HOST_CACHED, filtering uses temporary CPU memory and
  copies the finished chain into staging once. Cached allocations retain their
  existing path, and texture filtering/alpha behavior is preserved.
- Added a synthetic texture upload benchmark with GPU sampling/readback of
  alpha-weighted mip colors in both eyes. An initial matched local test of 80
  256x256 RGBA uploads fell from 2,876 ms to 78 ms CPU time on the RX 6700 XT;
  this measures that upload workload, not overall game or Quest performance.
  The user confirmed much faster loading and streaming across the tested Windows
  transitions. All seven Windows checks passed; the shared Quest APK also built
  and updated successfully on the personal Quest 3 device.
- Fixed washed-out Windows menus/gameplay and the incorrect color-space handoff
  contributing to dark-area banding. Windows now submits sRGB swapchains with
  mutable UNORM attachment views, preserving re3's display-encoded shading and
  blending while identifying the image correctly to the compositor. The CPU-uploaded
  overlay uses the same sRGB interpretation. Android retains its existing format policy.
  The user confirmed normal brightness and reduced banding through VirtualDesktopXR.
- Added a Vulkan GPU regression test that reads back nine encoded gray levels
  in both eye layers through the mutable sRGB/UNORM path, alongside stereo geometry
  checks. Windows now requires an advertised sRGB format instead of silently using
  the incorrect linear UNORM handoff.
- Added an experimental Windows x64 game executable using the shared re3 loop,
  OpenXR session/actions, tracked VR gameplay, wrist/theatre menus and renderer.
  Shared game-source definitions and Windows portability adapters preserve the
  Android lifecycle and platform services for Quest.
- Added manager CLI source assembly from clean pinned re3 and isolated Windows
  data preparation, rejecting existing/overlapping destinations and symbolic links.
  Original game files and saves stay untouched; desktop saves and generated audio
  caches use a separate user directory.
- Split native effects output from the shared spatial/HRTF mixer. Quest retains
  AAudio; Windows uses event-driven 48 kHz stereo WASAPI with MMCSS scheduling
  and aggregate buffer/mixing diagnostics, replacing the initial waveOut output
  after reports of crackling engines and sirens. The user confirmed clean playback
  with music preserved; the follow-up run recorded zero empty output buffers.
- Added Media Foundation music streams with seek/pause/loop/volume and duration
  handling. Fixed silent retail ADPCM music with local ACM decoding into a reusable
  PCM cache, preserving original files.
- Added Windows file/streaming and atomic-save adapters, optional injected RenderDoc
  support and local crash stack diagnostics. Fixed an exit crash by releasing
  frontend textures before closing the renderer.
- Added synthetic PCM/IMA playback, cache and duration checks and manager
  data-isolation coverage. Documented the experimental desktop game workflow.

- Added a Windows x64 CMake diagnostic executable using the existing librw
  Vulkan backend and GLSL/SPIR-V shaders. Extracted shared shader/backend build
  definitions from Android rather than creating a separate desktop renderer.
- Replaced backend Android-only logging and POSIX timing with a portable
  boundary that retains Android logcat and uses monotonic clocks on both targets.
  Extracted stereo projection and pose math for use by Quest and Windows.
- Added runtime-selected Vulkan GPU/device/session negotiation through
  `XR_KHR_vulkan_enable2`, explicit Vulkan 1.1/stereo multiview checks, supported
  feature negotiation without requiring ASTC, and array swapchain rendering.
- Added a tracked stereo triangle scene, basic controller grip/select bindings,
  session/focus handling, cleanup, bounded frame-count controls, and separate
  Vulkan-only, offscreen renderer and OpenXR negotiation probes.
- Added Windows host checks for pose inverses, asymmetric FOV, Vulkan clip/depth
  conventions, API ranges, graphics queues, optional features and CLI errors.
- Fixed invisible diagnostic geometry by initializing the backend's no-camera
  world-to-play transform. The offscreen GPU test now reads back both eye layers
  and rejects missing triangle pixels or incorrect stereo disparity, rather than
  treating successful command submission as proof of rendered geometry.
- Added Windows build/validation documentation and pinned, SHA256-checked
  Khronos OpenXR loader source fallback. Original game data is not required.
- The initial diagnostic deliberately serializes GPU submissions and is not a
  benchmark. Manager target selection, desktop packaging and captured Quest
  workload profiles were subsequently implemented as recorded above.

## 0.8.5 — Release candidate

Quest source-build release candidate. Changes since the 0.8.0 version commit
`ad84866`, including the project identity, repository and platform-scope update.
Windows PCVR is a planned target; this release does not include a PCVR game build.

### Project scope, repository and version

- Broadened the project identity to **Liberty City VR**, covering the implemented
  standalone Quest 3 target and planned Windows x64 PCVR using OpenXR and Vulkan.
  Keep shared re3 patches, VR gameplay, librw rendering and shaders in one repository.
- Renamed the official repository to `kornacious/liberty-city-vr`. Updated the
  manager's official update/clone URL and documentation examples. Existing local
  checkout names, application IDs, storage paths and signing identities remain valid.
- Added `PLATFORMS.md` with target status, platform separation, Windows bring-up,
  future manager target selection and a planned desktop Quest compatibility profile.
  Desktop estimates and synthetic timings are not measured Quest performance.
- Updated scope instructions, README, build/release guidance, manager and Quest
  documentation to distinguish host tools, implemented Quest support and planned PCVR.
- Set Android `versionName` and native About/menu text to **0.8.5**, Android
  `versionCode` to **805**, and current release references to 0.8.5. Historical
  release numbers and third-party dependency versions retain their original meaning.

### Original Xbox assets, body and camera

- Replaced the downloaded Xbox HD pack importer with local Original Xbox retail
  ISO conversion. Added native XDVDFS extraction and Xbox model/texture conversion;
  removed the retired HD-pack manifest, texture compressor and associated tests.
  Original game assets remain local and are not bundled or downloaded.
- Added Original Xbox audio and particles to restart-based Asset Source selection,
  plus Vulkan Neo material effects and optional rain droplets. Fixed explosion
  particle frame selection and pedestrian head/body rim lighting.
- Fixed Xbox Claude skin-hierarchy camera eligibility and head-bone axes. Attach
  the first-person view to the native head, correct tilt and eye placement, honor
  walking head bob and keep knockdown views attached to the head.
- Added tracked crouching, leaning and physical stepping for Xbox body IK. Align
  the body to the camera/head target, synchronize room-scale gameplay movement,
  plant standing feet, and correct pelvis balance, crouched stance and knee/foot
  targets. Stabilize body facing through physical turns and IK resets, and follow
  native car-entry facing.
- Corrected Xbox train window-facing passenger views and head following. Keep
  exit views facing outward and preserve facing through boarding/exit handoffs.
- Fixed jump launch direction after physical headset turns and physical-turn
  alignment during jumps and sniper locomotion.

### Gameplay, settings and menus

- Added tracked hands-up surrender into the native police arrest flow and a
  saved option controlling visibility of holstered weapons.
- Unified native Main/Pause Options and the VR overlay around shared categorized
  Quest settings. Restored original native menu typography, audio controls,
  radio previews and menu feedback; settings remain available through both routes.
- Moved Simulation Replay controls into live-game Graphics > Optimizations.
- Explain save slots from a different game configuration rather than presenting
  an unexplained incompatible slot. Existing saves and configuration are preserved.

### Upstate Liberty and manager

- Added curated Upstate Liberty v1.1.2 management: local archive validation or
  pinned download, install/status, enable, disable and delete, with verified
  staging, rollback, runtime capability gating and save preservation.
- Added the native Upstate engine adapter with expanded engine capacities,
  package/runtime validation and isolated mod saves. Windows ASI binaries are
  excluded from headset packages; map assets remain locally managed.
- Preserve the selected Original Xbox asset preference while Upstate is active
  and support Xbox assets beneath the Upstate overlay.
- Recorded local Upstate/Xbox gameplay acceptance in the relevant guides;
  this does not establish Windows PCVR or universal mission compatibility.
- Fixed manager updates to require and fetch official `main`, reject legacy
  `master`, and preserve local changes. Updated the active version-floor fixture
  for version code 805.

### Rendering, diagnostics and maintenance

- Adapted retained developer tools and culling diagnostics to Liberty's renderer.
  Removed obsolete inherited test runners/fixtures targeting missing modules,
  reVC-only behavior or private historical snapshots; documented coverage limits.
- Added live visualization controls for mesh/wireframe views, hidden-edge
  removal, diagnostic shading, xray/depth-tested mesh overdraw, category visibility,
  collision bounds/shapes and velocity vectors. Reset restores normal rendering;
  diagnostics do not change saved graphics preferences or simulation.
- Added live geometry/draw counters to the full profiler and host coverage for
  visualization topology, Vulkan pipeline isolation, deferred edge rendering
  and graphics-menu layouts. These diagnostics are not hardware invocation counts.
- Fixed sniper overlay coverage, per-eye alignment and depth, with host
  regression coverage for mask geometry, stereo projection and depth behavior.
- Clarified project licensing and toolchain attribution, and retired inherited
  Vice City workflows including the incompatible save converter. Historical
  credits and compatibility identifiers retain their context.

## 0.8.0 — Release candidate

Ready for public testing and playing, with finishable main missions. This is a
release candidate; feedback on mission progression, VR comfort and compatibility
is welcome. Distribution remains a source build requiring legally owned local
GTA III PC data.

Changes since the 0.7.0 version commit
`171c58921b5ddb9b442cc595edda703e08122bd4` through `2aa5753`
(the last gameplay change before this version bump).

### Missions, controls and VR gameplay

- Fixed garage camera overrides and mission delivery exit clearance, including
  room-scale eye position and reopening when the player returns during closure.
- Made Ammu-Nation entry and exit seamless: retain normal VR turning and bypass
  fades, staged teleports and control freezes while preserving purchases.
  Bypass ambient Belleville Park bathroom cameras and fixed stair camera zones.
- Fixed original-model cutscene actor camera selection and restored R3 cinematic
  switching. Refined train passenger eyes, neck clearance and boarding turns;
  retain the passenger body without its head, passenger IK and immersive HUD.
- Corrected crouch body/head alignment and recovery, directional locomotion
  animations, recenter heading and forward braking slides. Fixed ungripped hand
  flicker in moving vehicles and hide the body when tracked hands are disabled.
- Added optional pistol/SMG dual wielding with independent magazines. Restored
  rocket launch speed and require both hands to fire the launcher. Fixed weapon
  laser disabling, throwable overlays and NPC reactions to silent VR aiming.
- Scale physical melee strength by stroke speed and distance; allow blunt strikes
  with held guns. Added adjustable holster grab distance and independent front
  holster adjustment while keeping shoulder reach fixed.
- Enabled full fixed-wing flight physics for the Dodo. Added digital and analog
  immersive car speedometers with shared placement, immersive car-window
  visibility and separate Vehicles settings pages. Fixed emergency siren double
  taps, third-person steering animation, radar road masks and pedestrian step-down.
- Added Flight and Noclip cheats, Town Hall recovery, weather/time and mission
  countdown controls, paginated vehicle spawning and driver-seat selection.
  Improved cheat labels and toggle states; traversal boost uses the right
  thumbstick with a higher boosted speed and trigger boost control.
- Adapted ragdolls and visual vehicle deformation to GTA III native contacts,
  original and skinned NPC rigs and pre-impact motion. Preserve evasion/getup
  animations and allow NPC recovery beside cars when current geometry is clear.
  Pedestrian body contacts no longer damage vehicles.
- Centered startup branding and mapped Quest B to menu Back.

### Audio, models and placement tools

- Added tracked-listener spatial audio with measured HRTFs for world localization.
- Consolidated Classic and Modern (Xbox HD) model selection around a pinned GTA III
  Xbox Version HD re3 pack. Load matching world data and Claude skin, restore
  shared texture fallback, repair HD wheel textures and retain opaque vehicle
  body depth while blending glass. Improved installer SDK discovery, native
  warning handling, preparation prompts and progress reporting.
- Added a standalone vehicle placement editor with Classic/Modern profiles,
  cameras, render/radio previews, saved preferences, placement transfer and
  acknowledged live synchronization. Bundle calibrated per-model placements
  in the APK, separate from personal overrides.
- Added optional local radio conversion to Quest-native AAC-LC/M4A in the manager;
  validate replacements before removing headset WAVs. Keep FFprobe diagnostics
  out of radio metadata JSON.

### Manager, music and saves

- Consolidated build/install, update, model installation, repair, editor building
  and auxiliary tools/tests in the Windows/Linux .NET 10 manager. Use MANAGE.bat
  or MANAGE.sh; the old per-action root launchers are removed.
- Added native bidirectional PC/Quest save transfer with multiple slots, dedicated
  Autosave, backups and read-back verification.
- Added headset music management with metadata captions, ordered playlists,
  range/multi-file selection, group reordering and deletion. Imported tracks
  append after the current playlist order.
- Sanitize device diagnostics and keep private device identifiers out of menus,
  settings and shared logs. Migrated repository privacy hooks and checks to the
  native manager.

### Rendering, performance and diagnostics

- Added 75% and 90% render scales, world LOD quality modes and a graphics
  optimization submenu. LOD fade transitions, stereo world occlusion,
  backface culling, opaque ordering, mesh batching and static instancing include
  guarded benchmark/experimental controls. Existing graphics preferences remain.
- Reduced redundant Vulkan frame/pipeline and static-world state work. Added
  proven-opaque shader selection, empty alpha-pass rejection, road culling
  outside both tracked views and guarded native-resolution postprocessing.
- Fixed boat-window depth hiding water and distant-building sun/flare occlusion;
  restore smooth sun glow and flare visibility transitions.
- Added automobile simulation recording/replay, ghost mode, route assistance,
  forward-view benchmarks and automatic captures. Expanded raw Quest performance
  capture, player/vehicle context, sampled geometry/material ownership, draw counts
  and whole-render-pass GPU timing. Added replay-timed RenderDoc captures and
  scoped read-only local capture export; minimal profiling shows replay time.

## 0.7.0

Features and fixes added after the 0.6.0 GTA III port baseline.

### GTA III integration, controls and reliability

- Added full-body IK and articulated GTA III-style hands, including support for
  non-skinned PC models, room-scale tracking, vehicle entry and cutscene cameras.
- Improved weapon grips, bore-centered firing and aiming, factory calibration
  profiles and calibration controls. Added a saved pistol trigger mode and
  restored native firearm cadence.
- Added physical scope magnification, eyepiece alignment and right-thumbstick zoom.
- Added saved laser or fingertip touch interaction for the vehicle radio board,
  and corrected station retuning and custom music uploads.
- Corrected left-hand steering-wheel orientation and tracked hand continuity.
- Added fine and turbo HUD alignment steps and fixed wrist wanted-star clipping.
- Added transactional mission autosaves with backup recovery while preserving
  all eight manual save slots.
- Fixed texture/archive loading crashes, archive directory capacity, save-load
  streaming hangs and Vulkan texture descriptor lifetime.
- Added Android 3D audio distance attenuation, low-rate resampling fixes and
  stereo IMA ADPCM playback for GTA III radio and ambient streams.
- Normalized timers, vehicle controls, physics settling, doors, destruction and
  gameplay schedules against elapsed game time.
- Neutralized tracked controller input after OpenXR focus loss.
- Corrected world sprite facing and texture stability during head roll.
- Fixed startup at refresh rates other than 72 Hz and declared supported Quest
  devices for 80, 90 and 120 Hz refresh-rate options.
- Corrected Xbox asset initialization, collisions and companion wheel textures.
- Added opt-in vehicle capture/input replay and restored host regression coverage.

### Additional features and fixes

- Fixed planes disappearing when turning away from the original camera view in
  VR. Their big-building visibility path now uses the shared VR visibility
  policy before the existing stereo culling; mono/theater behavior is preserved.

- Fixed mission meter labels (including damage and spook) inheriting unrelated
  font settings when the clock is hidden. Labels now establish their own font
  and right alignment to remain beside the meter as its fill changes.

- Added a head-anchored knockdown/get-up view with gentle automatic turning,
  floor/surface protection and smooth recovery. Tracked hands, weapons and
  aiming aids hide until head-height/tilt recovery completes. Knockdowns return
  held weapons to their holsters and require a fresh grip to draw them again.
  Recovery follows voluntary turning; the final yaw correction cannot keep
  hands hidden or resume upper-body IK before the head pose is ready.
  Locomotion's Knockdown View defaults to Level Horizon; Immersive Tilt adds
  bounded pitch and roll while retaining physical head tracking.

- Added a custom soundtrack station with background indexing, incremental local
  playback, previous/next, pause and persisted song positions. Added validated
  Windows/Linux import tools using staged uploads and headset SHA-256 checks.
- Added a vehicle-mounted radio board with pointer/trigger controls while holding
  X, global/per-model placement, save/cancel/reset, and shareable layout exports.
  Bundled model defaults remain separate from personal overrides.

- Added a minimal performance overlay with FPS above frame time, fitted to the
  upper right of both eyes' visible area. Minimal mode avoids full profiling overhead.

- Fixed mission selection falsely reporting "MISSION NOT SAFE RIGHT NOW" for
  background main-script threads, and preserved those threads during switches.
- Kept VR random traffic on the distant spawn ring in every direction and
  protected nearby traffic from mono-camera offscreen cleanup, independently
  of the experimental director settings.
- Made every inventory weapon independently selectable in the VR holster loadout,
  including the rocket launcher, grenade, AK-47 and detonator. The weapon cheat
  now includes the detonator; the chest center can select grenade or Molotov.
- Kept one EMPTY holster choice and displayed assigned weapon names even when
  that weapon is not owned.
- Made the wasted transition fade to pure white across both complete eye views,
  preserving its fade-out and respawn fade-in timing.
- Unified VR startup, loading and splash fades on the cyan artwork, fitted at
  its native aspect ratio without cropping, with black bars in unused space.
- Fixed loading artwork appearing independently in each eye and skewing with
  head movement. The fade now uses one shared stereo plane at the theater
  screen's size and distance, independent of the HUD safe-area scale.
- Made the cyan loading artwork and its black surround fade as one layer,
  revealing the scene uniformly without double-darkening beneath the image.
- Added the optional Xbox assets profile to the model downloader and asset menu.

## 0.6.0

Ported the established Vice City VR 0.5.6 foundation from GTA Vice City to
GTA III/re3 for Meta Quest. This is the Liberty City VR port baseline; the
features below were inherited from that foundation.

- Restored vehicle drive-by gun controls: left grip + B left, right grip + B right.
- Added explosion reactions for existing ragdolls and bounded late activation of nearby corpses.

- Ragdolls and vehicle deformation are disabled by default.
- Fixed Modern vehicle impact selection and strong dents being reduced by mesh protection.
- Removed developer quick-start and physics diagnostics from player builds.

### Ragdolls and vehicle contact

- Added articulated falls and corpse reactions with anatomical hip, knee and
  spine limits, limb self-contact and consistent leg orientation.
- Added bullet and car impacts, swept contacts against nearby walls and objects,
  and contact friction that permits bodies to ride on a bonnet.
- Added a RAGDOLL submenu for body weight, vehicle braking, grip and bullet
  reaction. Braking can be increased up to 2000%.
- Default body weight is now 200%, alongside 200% braking, 150% grip and 100%
  bullet reaction. Saved settings remain in effect.
- Retained corpse poses when many bodies are present and separated pose storage
  from the bounded simulation scheduler.
- Corrected culling and bullet bounds when a body moves away from its original
  pedestrian position. Carried bodies now follow the moving car consistently
  between simulation updates, without the previous back-and-forth jitter.

### Vehicle deformation

- Added optional local dents to vehicle body geometry. Bumpers, grilles, chassis,
  bonnet and adjoining panels can respond to the same impact.
- Added saved controls for strength, affected radius, maximum dent depth and
  minimum impact threshold, with a reset to defaults.
- Corrected impacts between both cars and preserved the contact's local frame
  while a car moves or turns before its queued deformation finishes.
- Added bounded processing independent of whether a car is currently visible;
  empty or unsuccessful jobs no longer exhaust available car records.
- Preserved transparent and identifiable interior, engine and wheel surfaces,
  texture coordinates, shared source geometry and the cumulative dent limit.
- Deformation is a visual approximation. Repeated strong hits can open seams
  between separately authored panels; it is not a structural vehicle solver.

### Controls, gameplay and menus

- Police react to a visible tracked gun aimed at them through the native wanted
  system. Holstered guns and targets behind walls are excluded.
- Restored the special police helicopter's native bullet-damage path for tracked
  instant-hit weapons, preserving obstruction and weapon damage rules.
- Corrected the first deliberate physical melee swing after drawing a weapon.
- Run Without Limits also bypasses weapon-specific sprint restrictions.
- Organized cheats into submenus and added Never Wanted with a separate police
  override. Disabling it restores normal wanted behavior.
- Fixed car entry stopping after the door opens when movement was held during
  the approach. Returning the movement control to neutral arms explicit cancel.
- Centered the viewpoint once the actual vehicle seat and a valid tracked head
  pose are ready, while preserving subsequent leaning and seat calibration.
- Improved graphics-menu spacing and separated the last setting, Back and footer.
- Added a direct Vehicle shortcut to the main VR menu.

### Source release

- Added `UPDATE.bat` / `UPDATE.sh` to update source, reuse build-tool caches and
  install a new APK without repeatedly downloading the source kit. Local edits,
  saved data and optional asset overlays are preserved.

- Retained the Vice City VR 0.5.5.1 rendering, mip-worker and settings-cache
  optimizations carried forward in its 0.5.6 foundation.
- Updated source-only build documentation, portable test inputs and release
  inventory checks. The culling inspector remains in source behind the explicit
  developer-tools build option; normal player builds omit its diagnostic path.
- Builds contain application code only. Players supply their own game data;
  no game archive, save, signing key or generated Modern model set is included.

Host regressions cover production physics, contacts, menus, state transitions
and real locally supplied vehicle meshes. Clean assembly and APK compilation
are separate checks from headset appearance and frame-time validation.
