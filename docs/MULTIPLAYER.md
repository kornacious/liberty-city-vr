# Liberty City VR — Cross-Platform Multiplayer Architecture & Roadmap

> **Status**: Experimental — **Phases 1A–3 + Singleplayer-Grade Sync #1–#8 + V2 Architecture Overhaul (Phases V2-1 through V2-4) Implemented** (`overlay/src/net/`, `overlay/src/core/WorldSession.*`, `overlay/src/core/VrRuntimePools.h`, `overlay/server/`, `overlay/desktop/ServerWorldRuntime.*`, `overlay/desktop/NetStudioApp.*`, `overlay/desktop/FlatClientApp.*`, generalized remote `VrBodyIK`, LovePad PDA "Net" App with SP↔MP hard-reload confirmation, live `CAnimBlendAssociation` + `m_animGroup` animation-stack replication, calibrated 6DoF weapon-pose streaming + server-rewind hitscan + full damage/fire/explosion sync, driver-owned vehicle parity + 30 Hz proximity active world, per-client AOI relevancy, multi-anchor full-SP-density streaming, projectile/flamethrower sync, drive-by & multi-seat passenger polish, true per-player `CWanted` + native `re3` police/helicopter/emergency escalation on protocol v12, standalone non-VR `libertyvr-flat-client`, and `tools/tests/unit/test-net-*.cpp`). Single-player `0.9.17` Release Candidate defaults remain unchanged.

This document specifies the cross-platform multiplayer architecture enabling **Windows PCVR**, **Linux PCVR**, and **standalone Android ARM64 headsets** (Quest 3, Quest 2, Pico 4, Pico 4 Pro) to play together across LAN and Internet sessions, grounded in the `re3` engine, Liberty City VR's tracked VR interaction layer, and Rockstar North's shelved 2001 GTA III multiplayer design.

---

## 1. Original 2001 GTA III Canned Multiplayer & `re3` Codebase Reality

### 1.1 Rockstar North's Shelved `#ifdef GTA_NETWORK` Prototype
During 2001 development, former Rockstar North Technical Director Obbe Vermeij built an early ~1-month 3D multiplayer prototype (`#ifdef GTA_NETWORK`) carrying forward *GTA 1* and *GTA 2* multiplayer:
- **Working Mechanics**: Up to **4 players** (`ped.dat` retains `PLAYER1`–`PLAYER4`) could roam, shoot, carjack opponents out of vehicles, collect weapon pickups, and respawn at distributed street points (deliberately avoiding hospitals to prevent spawn-camping).
- **Why It Was Shelved**: While basic movement, carjacking, and kills functioned, building robust scripted game modes, bandwidth throttling, GameSpy matchmaking UI, and fixing world-state bugs threatened the PS2 release schedule.
- **Surviving Modes (`american.gxt` keys `FEN_TY0`–`FEN_TY7`)**:
  1. `FEN_TY0` — **Deathmatch** (Free-for-all kill/score limit)
  2. `FEN_TY1` — **Deathmatch Stealth** (Hidden/suppressed radar blips unless firing loud weapons or sprinting — uniquely rewarding in 6DoF VR with physical crouching and corner-peeking)
  3. `FEN_TY2` — **Team Deathmatch**
  4. `FEN_TY3` — **Team Deathmatch Stealth**
  5. `FEN_TY4` — **Stash the Cash** (Collect/steal dropped cash briefcases and bank them at stash zones)
  6. `FEN_TY5` — **Capture the Flag**
  7. `FEN_TY6` — **Rat Race** (Lobby-wide scramble over a single high-value target/vehicle across contested streets)
  8. `FEN_TY7` — **Domination** (Multi-zone territory capture)
- **Surviving Designated Maps (`FEM_MA`) + Portland Island**: *Liberty City* (open world), *Portland* (whole Portland island), *RedLight*, *Chinatown*, *The Tower*, *The Sewer*, *Industrial Park*, *The Docks*, and *Staunton*. In Liberty City VR, these are anchored to verified GTA III street-level landmarks (`overlay/src/net/NetProtocol.h`) and resolved dynamically on the client via `NetSpawnResolver.h` + `re3` cross-island collision loading (`CGame::currLevel`, `CCollision::SortOutCollisionAfterLoad`, `CStreaming::LoadScene`), `ThePaths` (`PATH_PED`/`PATH_CAR`) street snapping, walkable ground-normal raycasts, water rejection, 3-sphere + 4-whisker capsule clearance, and `+45 m` open-sky roof checks without modifying single-player `.ipl`/`.ide` files.
- **Session Rules (`SessionManifest`)**: Host/server-authoritative rules include `TrafficDensityMode` (`Off`/`Low`/`Normal` with full/partial pre-existing ambient despawn on spawn), `WantedPolicy` (`Disabled`/`PerPlayer`/`SharedCoop`) with configurable `maxWantedStars` (`1..6` stars when police is enabled, enforced server-side and via `CWanted::SetMaximumWantedLevel` with single-player cap restoration on disconnect), and `allowCheats` (`DISALLOWED` by default; strips active VR/legacy cheats and locks the Cheat Menu when disallowed).

### 1.2 Why Remote Players Must Be Managed `CPed` Proxies (Not `CWorld::Players[1..N]`)
Although `re3` preserves `CWorld::Players[]` and `CWorld::PlayerInFocus`, camera anchors, OpenXR stereo transforms, `CPad`, `CWanted`, `CStreaming`, `CPickups`, and `OculusVR` all assume the local player lives at slot `0` (`FindPlayerPed()`).
- **Design Rule**: The local VR player always occupies `CWorld::Players[0]` (`CPlayerPed`). Every remote player is instantiated as a **managed network `CPed` proxy** with native ped AI disabled, driven by interpolated 6DoF snapshots and generalized `VrBodyIK`.

---

## 2. Weighted Feasibility Matrix: What Can & Cannot Be Implemented

| Capability | Verdict | Priority | Technical Rationale |
| :--- | :--- | :--- | :--- |
| **Cross-Platform PCVR <-> Quest/Pico Play** | **CAN IMPLEMENT** | **P0** | Little-endian fixed-width quantized packets (`ByteWriter`/`ByteReader`, zero unaligned casts) work identically on `x86_64` and `ARM64`. Requires adding `android.permission.INTERNET` to `overlay/android/app/src/main/AndroidManifest.xml` in Phase 1B. |
| **Tiered Shared Server Core** | **CAN IMPLEMENT** | **P0** | Single `NetCoordinator` core compiled into Standalone Headsets (**2–4p**), PCVR (**8–16p**), and headless `libertyvr-server` (**16–32p**). |
| **Data-Free Coordinator Server ("OneSync / GTA IV" model)** | **CAN IMPLEMENT** | **P0** | Server tracks sessions, manifest checks, `120 m` spatial grid, entity registry, ownership leases, and lag-compensated hit validation without loading `gta3.img` or `.col` files. **Zero copyrighted GTA III files needed** on Dedicated Servers (aligned with `AGENTS.md`) and `<0.2 ms/frame` CPU on Quest hosts. |
| **Vendored ENet 1.3.18 + Monocypher 4.0.2** | **CAN IMPLEMENT** | **P0** | Pure C zero-dependency stack (~6k LOC total) compiling cleanly offline on Android NDK, `llvm-mingw` Win64, and Linux x64 with no OpenSSL or Protobuf. |
| **Semantic 6DoF VR Rig + Generalized `VrBodyIK` Across Mixed Asset Packs** | **CAN IMPLEMENT** | **P0** | Syncing semantic 6DoF Head + Dual Hands + Curls (`48 B`) allows `PC Classic` rigid-model players and `Original Xbox` skinned-model players (`overlay/src/core/ModelSets.h`) to play in the same lobby while solving `VrBodyIK` locally. |
| **VR Weapons, Dual-Wield, Manual Reload, Physical Shoves & Multi-Seat Passenger VR** | **CAN IMPLEMENT** | **P1** | Cleanly hooks existing `QuestDualWield.h`, `VrWeaponReload.h`, `VrWorldInteraction.h`, and `VrSandboxImmersion.h` (`DoorGrabGesture` extended to seat players in `m_pPassengers[0..2]` with 360° 6DoF window free-aim). |
| **Cut 2001 Modes (`FEN_TY0..7`) & `FEM_MA` Arenas** | **CAN IMPLEMENT** | **P1 / P3** | Deathmatch, TDM, and Stealth DM/TDM ship first (Phase 1B); objective modes (`FEN_TY4..7`) layer onto shared pickup/zone primitives in Phase 3. |
| **Distributed Bubble-Ownership Ped, Traffic & Police Sync** | **CAN IMPLEMENT** | **P2** | Server allocates device-tier spawn quotas, validates all nearby players' `QuestTrafficVisibility` anti-pop-in rings, syncs cruise traffic at `5–10 Hz`, and promotes combat/carjack entities to `20–30 Hz`, with Lobby Toggle (`Off / Low / Normal`). |
| **GTA Races, Cops 'n' Crooks, Wave Survival & Spatial HRTF Opus Voice** | **CAN IMPLEMENT** | **P3** | Voice chat is deliberately phased after Phase 1 so Android builds avoid runtime `RECORD_AUDIO` permission dialogs initially (Phase 1 uses VR hand gestures, 3D laser/map pings, and LovePad Pager alerts). |
| **Co-op Story Missions (`main.scm`)** | **DEFERRED** | **Out of Scope** | `main.scm` hardcodes `Player0`, global bridge/garage flags, and cutscenes. Multiplayer boots a clean **Missionless Sandbox SCM** with host-configured island unlock state. |
| **Cross-ISA Deterministic Input Lockstep** | **CANNOT DO** | **N/A** | `ARM64` vs `x86_64` floating-point differences and variable VR refresh rates (`72/80/90/120 Hz`) diverge `re3` physics rapidly. State snapshots + entity ownership leases are mandatory. |
| **Raw Bone-Matrix Streaming** | **CANNOT DO** | **N/A** | Breaks cross-play between Classic PC 16-piece rigid `RpClump` peds and Original Xbox `RpHAnimHierarchy` skinned peds, at `5–10x` higher bandwidth. |
| **8+ Player Hosting on Standalone Quest/Pico Headsets** | **CANNOT DO** | **N/A** | Exceeds standalone XR2 CPU/thermal headroom while maintaining 90 Hz stereo Vulkan rendering. Standalone listen-servers hard-cap at **4 players**. |
| **Unclamped Roomscale Wall-Clipping & Forced VR Camera Spins** | **MUST NOT DO** | **Safety** | Head offsets clamp to a `0.45 m` horizontal envelope (`ClampHeadLocalOffset`); carjacking/shoves use comfort curb-eject transitions with zero forced horizon rotation. |

---

## 3. System Architecture & Network Protocol

### 3.1 Tiered Shared Server Core Topology

```mermaid
flowchart TD
    subgraph SharedCore["Shared NetCoordinator Core (Data-Free C++17)"]
        Auth["Monocypher X25519 + AEAD & Manifest Check"]
        Grid["120m 2D Spatial Hash Grid"]
        Reg["OwnershipLeaseManager & Seat Arbitration"]
        Rules["Lag-Comp Hit Validator (<=250ms) & Mode Rules"]
    end

    QuestHost["Quest 3 / Pico 4 Listen-Server (2-4 Players)"] --> SharedCore
    PcvrHost["Windows / Linux PCVR Listen-Server (8-16 Players)"] --> SharedCore
    DedHost["Headless libertyvr-server Binary (16-32 Players)"] --> SharedCore

    LAN["LAN UDP Discovery Beacon (Port 23315)"] -. "Zero-Config Wi-Fi" .-> SharedCore
    RoomCode["Optional Room-Code Broker (LC-XXXX)"] -. "STUN / Fallback Relay" .-> SharedCore
```

Even on listen-servers (Quest/PCVR), the host's local game client connects to its in-process `NetCoordinator` via loopback as `ClientId = 0`, keeping host and dedicated-server authority paths identical.

### 3.2 Vendored Dependencies & Provenance
- **ENet 1.3.18** (`overlay/vendor/enet-1.3.18/`, MIT License) — Archive SHA-256: `28603c895f9ed24a846478180ee72c7376b39b4bb1287b73877e5eae7d96b0dd`
- **Monocypher 4.0.2** (`overlay/vendor/monocypher-4.0.2/`, CC0-1.0 / BSD-2-Clause) — Archive SHA-256: `38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c`

### 3.3 ENet 4-Channel Layout (`MTU <= 1200 B`, Default Ports `23314` / `23315`)

| Channel | ENet Delivery | Rate | Contents |
| :--- | :--- | :--- | :--- |
| **Ch 0 (`Control`)** | Reliable Ordered | Event | Handshake (`ClientHello`, `ServerChallenge`, `ClientAuth`, `ServerWelcome`/`Reject`), spawns/despawns, lease handoffs, scoreboards |
| **Ch 1 (`Events`)** | Reliable Sequenced | Event | Weapon fire, lag-compensated `DamageClaimEvent`/`DamageAppliedEvent`, `SeatClaimRequest`/`SeatLeaveRequest`, `WantedLevelUpdate`, melee/shoves, pickups, 3D pings |
| **Ch 2 (`Snapshots`)** | Unreliable Sequenced | **30 Hz** (`20 Hz` on 3–4p Quest host) | `48 B` `NetVrRigSnapshot` + `34 B` owned active `NetVehicleSnapshot` |
| **Ch 3 (`AmbientVoice`)** | Unreliable Sequenced | **5–10 Hz** cruise / **20 Hz** promoted | `20 B` `NetAmbientPedSnapshot` / traffic deltas; reserved sub-type for Phase 3 Opus voice |

### 3.4 Cryptographic Handshake & Session Manifest (`overlay/src/net/NetManifest.h`)
1. **2-RTT Key Exchange**: Client sends `ClientHello` (`kProtocolMagic`, `kProtocolVersion`, 32-byte X25519 ephemeral public key, 16-byte client nonce). Server responds with `ServerChallenge` (server X25519 public key, 16-byte server nonce, server `SessionManifest`). Both sides derive distinct directional 32-byte keys and 4-byte RFC 8439 IV salts via keyed `BLAKE2b` bound to `clientPub || serverPub || clientNonce || serverNonce`.
2. **AEAD Packet Envelope**: Every post-challenge packet is sealed with RFC 8439 IETF ChaCha20-Poly1305 (`crypto_aead_init_ietf`), binding the channel ID and monotonic 64-bit sequence number as Associated Data (`24 B` overhead: `8 B` sequence + `16 B` Poly1305 MAC) and protected by a 64-packet sliding-window anti-replay bitmap (`ReplayWindow64`).
3. **Manifest Rules**:
   - **Must Match**: `protocolVersion`, `EngineVariant` (`Classic` vs `Upstate`), `WeaponTableVariant` (`StockGta3` vs `TriPack3`), `handlingHash`, `allowedScriptManifestHash` (`0` = no unauthorized CLEO/Lua gameplay mods), and `SmoothOnly` locomotion enforcement.
   - **Allowed to Differ**: `AssetPackVariant` (`PcClassicRigid` vs `OriginalXboxSkinned`) and `HostTier` (`StandaloneHeadset` vs `DesktopPcvr`).

### 3.5 Quantized Wire Layouts & Bandwidth Budgets

#### `NetVrRigSnapshot` (`48 bytes` exact, `overlay/src/net/NetVrRigCodec.h`)
| Field | Bytes | Encoding / Precision |
| :--- | :---: | :--- |
| `playerId` + `tickSeq` | 3 | `uint8` + `uint16` |
| `rootPos` | 6 | `3 x uint16` over `[-2500,+2500]` X/Y (`~0.076 m`), `[-100,+500]` Z (`~0.009 m`) |
| `velocity` + `bodyYaw` | 4 | `3 x int8` (`±63.5 m/s`) + `uint8` (`1.4°`) |
| `postureFlags` | 2 | 6-bit crouch `[0..1]` + 10 bits (sprint, grounded, surrender, PDA open, teleport dash, dual-wield, scope, laser, alive, stealth) |
| `headLocalCm` + `headQuat32` | 7 | `3 x int8` cm clamped to `0.45 m` horiz / `[-0.75,+0.45]` vert + smallest-three `uint32` (`<0.15°` error) |
| `leftHand` + `rightHand` | 20 | `2 x [3 B local pos ±2.54 m + 4 B smallest-three quat + 1 B 4:4 grip/trigger curls + 2 B propKind/weaponType/flags]` |
| `vehicleSeatState` | 6 | `uint16 vehicleNetId` + `uint8 seat/handbrake/siren/doorPull/twoHand/inVehicle` + `int8 steer/lean` + `int8 throttle` + `uint8 aimMode` |

#### `NetVehicleSnapshot` (`34 bytes`) & `NetAmbientPedSnapshot` (`20 bytes`)
- `NetVehicleSnapshot`: `entityId(2)`, `leaseEpoch(2)`, `modelId(2)`, `tickSeq(2)`, `pos(6)`, `quat32(4)`, `linVel(6)`, `angVel(3)`, `health(2)`, `steer(1)`, `throttle(1)`, `flags(2)`, `damageMask(1)` = **34 bytes**.
- `NetAmbientPedSnapshot`: `entityId(2)`, `leaseEpoch(2)`, `modelId(2)`, `pos(6)`, `vel(3)`, `heading(1)`, `anim(1)`, `health(1)`, `weaponAndFlags(2)` = **20 bytes**.

#### Measured & Projected Bandwidth (Including UDP/IP + ENet + 24 B AEAD Framing)
- **4-Player Quest/Pico Listen-Server (`20 Hz` rigs, Co-op w/ 16 cars + 24 peds)**:
  - Client upstream: `~18–65 kbps` (`2.3–8 KB/s`; verified `< 65 kbps` in `test-net-coordinator-loopback`).
  - Host total egress (3 remote peers): `~180–260 kbps` (`22–32 KB/s`, `<0.25 ms/frame` XR2 CPU).
- **16-Player PCVR Listen-Server (`30 Hz` rigs + `300 m` spatial interest grid)**:
  - Client upstream: `~60–90 kbps`; Host total egress: `~1.8–2.6 Mbps`.
- **32-Player Headless `libertyvr-server` (`120 m` cell spatial interest culling)**:
  - Per-client downstream: `~120–220 kbps`; Server total egress: `~4.5–7.0 Mbps`.

---

## 4. Synchronizing VR Interactions Over Non-VR `re3` Entities

1. **Generalized `VrBodyIK` (Phase 1B)**: Refactor `overlay/src/peds/VrBodyIK.cpp` to accept a per-ped `VrRigPoseInput` struct rather than reading global `OculusVR` singletons. Local `Players[0]` feeds live OpenXR poses; remote player `CPed` proxies feed `VrRigSnapshotBuffer::Sample()` (`70 ms` interpolation delay, Hermite root smoothing, Slerp head/hands, `<= 100 ms` bounded dead-reckoning).
2. **VR-Aligned Hitboxes & Lag Compensation**: Server retains `16` ticks (`~533 ms`) of authoritative `NetVrRigSnapshot` history per player and validates `DamageClaimEvent` rays against the rewound target's clamped `WorldHeadCenter()` and crouch-adjusted torso spheres (`<= 250 ms` max rewind).
3. **Multi-Occupant VR Vehicles & `DoorGrabGesture`**: Grabbing an unoccupied right/rear exterior door handle via `VrSandboxImmersion::DoorGrabGesture` sends `SeatClaimRequest` for passenger seats `1..3`, granting 360° 6DoF window free-aim while the driver's client owns vehicle physics. In Co-op/TDM, grabbing a friendly-occupied driver door auto-routes to an open passenger seat; in PvP, it carjacks, transfers the ownership lease (`++leaseEpoch`), and triggers a comfort curb-eject transition without spinning the victim's VR horizon.
4. **Mode-Aware Comfort Policies**: `VrTeleportLocomotion` is unrestricted in Free Roam/Co-op (replicated as a smooth dash flag) and host-configurable (`PvpCooldownDash` or `SmoothOnly`) in competitive modes.

---

## 5. Distributed Bubble-Ownership for Pedestrians, Traffic & Police

```mermaid
stateDiagram-v2
    [*] --> Unspawned
    Unspawned --> CruiseOwned: Client has Server Quota & outside ALL players' QuestTrafficVisibility rings
    CruiseOwned --> PromotedActive: Shot / Collided / Carjacked / Police Aggro (5-10 Hz -> 20-30 Hz)
    CruiseOwned --> MigratingLease: Owner >175m away while peer <130m
    MigratingLease --> CruiseOwned: Server assigns nearest player & increments leaseEpoch
    PromotedActive --> MigratingLease: Another player claims driver seat or hits entity
    CruiseOwned --> Despawned: Unoccupied & >185m from ALL players
    PromotedActive --> Despawned: Unoccupied & >185m from ALL players
```

- **Device-Tier Quotas (`ComputeClusterSpawnQuota`)**: When `TrafficDensityMode::Off` is chosen, zero ambient entities spawn. When `Low` or `Normal` is active, overlapping cluster caps clamp to the **lowest connected device tier** (`<= 20 cars / 30 peds` when any Quest/Pico client is connected, scaling up to `36/52` on PCVR-only and `48/68` on Dedicated Server clusters).
- **Multi-Player Anti-Pop-In (`CanSpawnAmbientForAllPlayers`)**: Before spawning an ambient ped/vehicle, a client validates `QuestTrafficVisibility::CanSpawn` for itself AND verifies the candidate position lies outside every nearby peer's inner ring and forward gaze cone.
- **Epoch Fencing**: Every ownership transfer increments `leaseEpoch`; `OwnershipLeaseManager::AcceptOwnerUpdate` silently drops late packets carrying stale epochs.

---

## 6. Phased Engineering Roadmap & Progress Tracker

### 6.1 Core Foundation & Game Modes (Completed)

| Phase | Deliverables | Status |
| :--- | :--- | :--- |
| **Phase 1A** | `docs/MULTIPLAYER.md`, vendored ENet 1.3.18 & Monocypher 4.0.2, `overlay/cmake/LibertyNet.cmake`, `overlay/src/net/` (`NetProtocol`, `NetManifest`, `NetQuantize`, `NetVrRigCodec`, `NetOwnership`, `NetTransport`, `NetCoordinator`), data-free headless `libertyvr-server`, and sanitizer-verified C++17 host tests (`test-net-*`). | **Done** |
| **Phase 1B** | Android `INTERNET` / `ACCESS_NETWORK_STATE` permissions (`AndroidManifest.xml`), non-blocking LAN UDP discovery (`NetDiscovery`), `NetMatchRules.h` (`FEN_TY0..3` Stealth radar, 9 `FEM_MA` + Portland arenas & pickup respawns, missionless & no-traffic hooks), generalized remote `VrBodyIK` (`VrRemoteBodyIK.h` + `VrBodyIK.cpp`), LovePad PDA "Net" App (`AppNet`: `LOBBY`, `JOIN`, `SCORE`), and `NetGameSession` engine/CMake wiring. | **Done** |
| **Phase 2** | Distributed bubble-ownership ped/traffic/vehicle replication (`EntitySpawn`/`Despawn`, `LeaseUpdate`, MTU-chunked `AmbientBatchSnapshot`, `VehicleSnapshot`, `QuestTrafficVisibility::SetMultiplayerClusterCaps`), multi-seat VR passenger `DoorGrabGesture` + 360° free-aim drive-bys (`NetVrPassenger.h`, `QuestDrivingVR.cpp`, `QuestWeaponVR.cpp`), `WantedLevelUpdate` (`Disabled`/`PerPlayer`/`SharedCoop` + configurable 1–6 star cap), `allowCheats` rule enforcement, and Co-op Gang/Police Wave Survival (`NetWaveSurvival.h`). | **Done** |
| **Phase 3** | Cut GTA III objective modes (`FEN_TY4` Stash the Cash, `FEN_TY5` CTF, `FEN_TY6` Rat Race, `FEN_TY7` Domination), GTA Races, Cops 'n' Crooks (`NetObjectiveModes.h`), 3D tactical pings (`Ping3dEvent`), standalone `LC-XXXX` STUN/Registry/Zero-Trust Encrypted Relay mode in `libertyvr-server` (`NetRoomBroker.*`), deterministic BLAKE2b script manifest hashing + safe `lcvr.net.*` Lua hooks (`NetScriptHash.h`, `VrScriptingRuntime.cpp`), and opt-in `QuestHrtf` 3D proximity/team-radio voice chat (`NetVoiceChat.h`, `NetVoiceSpatializer.h`). | **Done** |
| **Non-VR Desktop Dedicated Studio (`libertyvr-net-studio`)** | Non-OpenXR PC dedicated server GUI (`overlay/desktop/NetStudioApp.*`, `net_studio_main.cpp`, `overlay/src/net/NetSimClient.h`) with LovePad-parity settings, saved configuration persistence (`net-studio.ini`), maximized startup window, toggleable monoscopic 3D world vs headless 2D radar dashboard, Side-by-Side Dual POV split view, 3D entity sync/owner labels, simulated 6DoF Headset POV camera, spawnable Sim-VR Bots, and WASD+Mouse controllable Virtual VR Puppet client. | **Done** |
| **World Sync Polish (Milestones 1–3)** | Smooth `F32` position/quaternion interpolation, vehicle color & model-extra sync, visible seated AI drivers, singleplayer-parity ped reactions/hijacking/retaliation/speech, `WorldEnvironmentSync` (clock/weather/traffic lights), `WorldEffectEvent` (explosions/fires/prop breaks/ped speech), and Studio full-island building/LOD loading. | **Done** |

### 6.2 Singleplayer-Grade Sync Track (Core 4)

| # | Milestone | Scope & Key Mechanics | Status |
| :---: | :--- | :--- | :--- |
| **1** | **Live Animation-Stack Replication** | Replicate ped `m_animGroup` + up to 3 live `CAnimBlendAssociation` layers (`animId`, normalized phase, blend weight, flags) + player `bodyAnim` layer + dead-ped/exploding-car collapse streaming (`NetPedAnimSync.h`, commit `f396e6e`). | **Done** |
| **2** | **Calibrated Weapon-Pose Streaming + Replicated Gunfire & Server-Rewind Hitscan** | Stream guaranteed right-handed (`det = +1`) calibrated weapon DFF poses for right-handed, left-handed (`PED_HANDL` managed `RpAtomic`), two-handed, and dual-wield weapons; replicate `WeaponFireEvent` (gunfire audio, deterministic shotgun pellet spread, tracers, impacts); validate hitscan shots with `<= 250 ms` server-rewind against 3-sphere peds & 3-sphere vehicle chassis; sync authoritative burning-car countdown (`< 250 HP`), explosions, and bat-hit gunshot collisions (commit `653cef6`). | **Done** |
| **3** | **Driver-Owned Player Vehicles + 30 Hz Proximity Active World** | Auto-promote ambient peds & vehicles within `35 m` of any connected player to `30 Hz`; raise driver vehicle snapshot cadence (`~45 Hz`) with tight `55 ms` interpolation & smooth passenger seat lock; replicate horn audio, brake/reverse lights, siren, and engine state; transfer live velocity/orientation cleanly back to server physics when a player-owned car returns to server ownership; forward player-to-player `VehicleRam` impulses. | **Done** |
| **4** | **Per-Client AOI (Area-of-Interest) Relevancy & Device-Tier Budgets** | Track per-peer known-entity relevancy sets with `+25 m` enter/exit hysteresis (`EntitySpawn` on enter, `EntityDespawn` on exit) via `NetAoiRelevancy.h`; keep near/active gameplay (`0–65 m`) 100% identical across Quest and PCVR while applying per-`HostTier` caps and distance-tiered rates (`30 Hz` close/active, `15 Hz` mid, `5 Hz` far horizon on PCVR / culled far ambient on `StandaloneHeadset`); never cull player-occupied vehicles or objective targets. | **Done** |

### 6.3 Beyond the Initial 4 (Remaining Roadmap for Full Singleplayer Parity & Crossplay)

| # | Milestone | Scope & Key Mechanics | Priority | Status |
| :---: | :--- | :--- | :---: | :--- |
| **5** | **Multi-Anchor Server World Streaming (Map-Wide Roaming)** | Cluster connected players across Portland, Staunton Island, and Shoreside Vale (`NetMultiAnchor.h`), rotate Studio's streaming/spawning anchor round-robin across clusters with starving-cluster fast-tracking, protect cross-cluster live entities from `RemoveDistantCars`/`CPopulation` culling via a pool-ref RAII guard, enforce fair per-cluster pool budgets within `re3`'s `110`/`140` pool ceilings, and prune only entities far from all clusters. | **P1** | **Done** |
| **6** | **Projectile, Throwable & Flamethrower Replication** | Replicate live in-flight Grenades, Molotovs, RPG rockets (exact VR launch pose/velocity, bounce `StateSync`, deduplicated authoritative detonation, server blast falloff & knockback impulses via `NetProjectileSync.h`), plus continuous Flamethrower 6 m flame streams with server-rewind cone damage and synchronized ground fires across VR clients and Net-Studio (protocol v11). | **P1** | **Done** |
| **7** | **Drive-By Shooting & Multi-Seat Passenger Polish** | Smooth 280 ms cubic passenger-door enter/exit handoffs & synchronized 4-door swing animations (`CAR_DOOR_LF/RF/LR/RR`), Co-op teammate auto-passenger boarding, button & tracked-VR driver/passenger Uzi drive-by replication (`ANIM_STD_CAR_DRIVEBY_LEFT/RIGHT`, exterior window muzzle clearance), and horizon-level vertical-damped VR passenger camera comfort tuning (`PassengerComfortFilter` in `NetVrPassenger.h`). | **P2** | **Done** |
| **8** | **Full Wanted / Police & Emergency-Services Escalation (Native `re3` Server Phase A)** | Authentic server-driven native `re3` multi-player simulation (`WorldSession` per-entity multi-player focus binding over real server-side `CPlayerPed` proxies + native per-player `CWanted`): real `CCopPed`, `CCarCtrl`/`CCarAI` pursuit & ramming, `CRoadBlocks` (`MI_POLICE`/`MI_ENFORCER`/`MI_FBICAR`/`MI_BARRACKS`/`MI_RHINO`), 2 simultaneous native `CHeli` (`HELI_RANDOM0..1` w/ sweeping `m_fSearchLightIntensity`, real `weapon.dat` fire rates, two-stage `HELI_PHASE_TAIL_OFF` shoot-down, kinematic `CHeli` VR proxies w/ spinning rotors, ground spotlight shadow & 3D rotor/megaphone SFX), native `CEmergencyPed`/`gFireManager`/`gAccidentManager`/`CWaterCannons`/`CEventList`, and real `CWeapon::FireInstantHit`/`FireOneInstantHitRound`/`FireShotgun` NPC gunfire replication with `shooterEntityId` 3D `DMAudio` gunfire SFX (protocol v12). | **P2** | **Done** |
| **V2-1** | **4-State Engine Mode, True Per-Player `CWanted` & Server Pool Scaling** | Replaced binary viewer flag with 4-state `WorldSession::EngineMode` (`SinglePlayer`, `RenderDebugViewer`, `MultiplayerServer`, `MultiplayerClient`); enabled true per-player `CWanted` isolation (`WorldSession::Wanted()` / `HighestWanted()` / `UnregisterCopFromAllWanted()` in `CCopPed::ClearPursuit()`); scaled server-only runtime pools in `VrRuntimePools.h` (`512` vehicles / `768` peds / `200k` ptrNodes / `60k` entryInfos / `4096` objects) while leaving client pools unchanged; fixed gang-car & 0★ patrol cop-car spawning (`CarCtrl.cpp`), shotgun NPC fire replication, and Staunton Lift Bridge (`CBridge::State`) sync. | **P0** | **Done** |
| **V2-2** | **Decoupled `ServerWorldRuntime` (Dormant-When-Empty, Observer Isolation & `N × SP` Density)** | Decoupled `libertyvr-net-studio` completely from `DebugWorld.cpp` into `overlay/desktop/ServerWorldRuntime.*`; world stays dormant (`0` peds/cars spawned) when `0` players are connected and flushes dynamic entities back to `0` when the last player disconnects; read-only `RenderObserverView()` saves/restores `TheCamera` so flycam roaming never influences spawning or AI; each active player cluster receives full single-player street density (`20` cars + `26` peds per cluster, up to `240`/`360` globally). | **P0** | **Done** |
| **V2-3** | **Client Pool-Ref Hardening & Hard SP ↔ MP World Reload** | Converted all `RemoteAvatarProxy` references to generation-checked `CPools::GetPedRef` handles (`NetClientPoolGuards.h`); added top-of-frame `CGame::ShutDownForRestart()` + `CGame::InitialiseWhenRestarting()` hard world reload (`NetClientTransition.h`, `NetGameSession::ExecutePendingWorldTransition()`, `android.cpp`) with a 2-step LovePad confirmation prompt so SP ↔ MP switching leaves zero frozen entities, mission leftovers, or leaked scripts. | **P0** | **Done** |
| **V2-4** | **Standalone Non-VR Flatscreen Test Client (`libertyvr-flat-client`)** | Added `libertyvr-flat-client` (`overlay/desktop/FlatClientApp.*`, `flat_client_main.cpp`, `overlay/src/net/client/FlatVrRigInput.h`) running real `re3` + `NetGameSession` without OpenXR, with keyboard/mouse locomotion, simulated 6DoF head/hands/left/right/dual-wield weapons, driver (`F`) & passenger (`G`) boarding, 1st/3rd-person toggle (`V`), quick wanted keys (`F5`–`F10`), and an ImGui quick-connect/HUD panel for multi-client testing with one headset. | **P1** | **Done** |
| **9** | **Cross-Platform Standalone Quest / Pico & Windows PCVR Validation** | Build and validate real PCVR ↔ Quest 3 / Pico 4 (and Linux ↔ Windows) multiplayer sessions; verify `MODEL_SET_MODERN` / Xbox skinned-clump remote IK & left-hand weapon attachment; measure standalone headset frame times & pool headroom under AOI tier budgets. | **P1** | **Planned** |
| **—** | **Co-op Story Missions (`main.scm`)** | Explicitly deferred out of scope (`main.scm` assumes single `Player0`, global bridge/garage flags, and cutscenes); multiplayer remains a missionless sandbox/modes experience for now. | **Deferred** | **Out of Scope** |

---

## 7. Building & Testing Phase 1A (Host-Native, Zero Game Data Required)

```bash
# Configure, build, and run Phase 1A + 1B host tests + headless server self-test
cmake -S tools/tests --preset host-tests
cmake --build out/host-tests
ctest --test-dir out/host-tests -R "test-net|test-pda-layout|test-traffic-visibility|test-ambient-camera|libertyvr-server" --output-on-failure

# Run Clang AddressSanitizer + UndefinedBehaviorSanitizer across NetCore, Phase 1B, ENet & Monocypher
cmake -S tools/tests -B out/host-tests-asan -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DLIBERTYVR_ASAN=ON -DLIBERTYVR_UBSAN=ON -DLIBERTYVR_THIN_LTO=OFF
cmake --build out/host-tests-asan --target \
  test-net-quantize test-net-manifest test-net-ownership test-net-coordinator-loopback test-net-phase1b test-net-phase2 test-net-phase3 test-pda-layout libertyvr-server
ctest --test-dir out/host-tests-asan -R "test-net|test-pda-layout|libertyvr-server" --output-on-failure

# Standalone headless server & LC-XXXX STUN/Relay broker smoke tests (zero GTA III game data)
./out/host-tests/libertyvr-server --help
./out/host-tests/libertyvr-server --self-test
./out/host-tests/libertyvr-server --broker-only --port 23316 --ticks 5
```
