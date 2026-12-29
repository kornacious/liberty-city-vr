# Liberty City VR — Cross-Platform Multiplayer V3 Architecture & Roadmap

> **Status**: Experimental (`feature/multiplayer-v3`, **Protocol v28**) — **Phases V3-1 through V3-11 (Full Story/Mission Co-op), Main Menu / Pause Menu / LovePad Tabbed Multiplayer Hub, Unified Player Avatars & Auto-Matched VR Hands, Singleplayer Backports, and Patch Separation (`06-multiplayer-world.patch`) Implemented**. Single-player `0.9.17` Release Candidate defaults remain unchanged.

This document specifies the **V3 Distributed Client-Authoritative** multiplayer architecture enabling **Linux PCVR**, **Windows PCVR** *(unvalidated on Windows runtime)*, and **standalone Android ARM64 headsets** (Quest 3, Quest 2, Pico 4, Pico 4 Pro) to play together across LAN and Internet sessions, grounded in the `re3` engine, Liberty City VR's 6DoF tracked VR interaction layer, and Rockstar North's shelved 2001 GTA III multiplayer design.

> **Architectural Inspiration**: The V3 distributed client-authoritative `re3` + data-free coordinator model (ambient `CWorld::Add`/`Remove` population seams, native `STATUS_PHYSICS` vehicle custody/promotion, police/wanted handoff concepts, and locomotion blend capture) was architecturally inspired by [noxxUY's CoopIII](https://github.com/noxxUY/CoopIII). No CoopIII source code is included; all networking, encryption, VR replication, and game modes in Liberty City VR were implemented independently from scratch.

---

## 1. Architecture Overview (V3 Distributed `re3` + Data-Free Coordinator + 6DoF VR)

V3 replaced earlier server-simulated `re3` experiments (V1/V2) with a **distributed client-authoritative `re3` engine** backed by a **zero-game-data coordinator** (`libertyvr-server` or an embedded listen-server inside any PCVR or standalone headset), while preserving Liberty City VR's complete **6DoF VR gameplay layer**:

```mermaid
flowchart LR
    subgraph Server["Data-Free Coordinator (libertyvr-server OR Embedded PC/Headset Listen-Host)"]
        S1["ENet 1.3.18 UDP + Monocypher 4.0.2 X25519/AEAD"]
        S2["netId Allocator, Roster & SessionManifest"]
        S3["Seat, Custodian, EntityAdopt & CopHandover Arbitrator"]
        S4["Mode Lifecycle, Lag-Comp Hit Validation & Scoreboard"]
        S5["LAN UDP Discovery (23315) + LC-XXXX Room Broker/Relay (23316)"]
    end

    subgraph ClientA["PCVR / Quest 3 / Pico 4 VR Client (Full Native re3)"]
        A1["Native CPopulation / CCarCtrl / CWanted / CHeli / DMAudio"]
        A2["6DoF VR Rig, Dual/Two-Hand Weapons & 4-Seat VR Doors"]
        A3["Hosted Ambient Peds/Cars/Cops -> StreamPick Outbound"]
        A4["Remote Replicas (STATUS_PHYSICS + Proofed + VrRemoteBodyIK)"]
    end

    subgraph ClientB["VR Client B OR libertyvr-flat-client (Full Native re3)"]
        B1["Native Stock re3 Lighting, HUD/Radar & DMAudio"]
        B2["Real 6DoF VR OR Simulated Flatscreen VR Rig"]
        B3["Hosted Ambient Peds/Cars/Cops -> StreamPick Outbound"]
        B4["Remote Replicas + F2 Free-Fly Spectator & Sync Inspector"]
    end

    ClientA <-->|"Encrypted UDP (4 Channels)"| Server
    ClientB <-->|"Encrypted UDP (4 Channels)"| Server
```

### Core V3 Design Guarantees
- **Zero-game-data coordinator (`NetCoordinator`)**: Compiles identically into standalone headsets (**2–4 players**), desktop PCVR listen-hosts (**8–16 players**), and the standalone `libertyvr-server` binary (**16–32 players**) with zero GTA III assets, ~10 MB RAM, and `<1%` CPU. Even on listen-servers, the host's local game connects via loopback as `ClientId = 0`, keeping listen-host and dedicated-server authority paths identical.
- **Self-limiting native street density across all 3 islands**: Remote ped and vehicle replicas occupy GTA III's own native counters (`ms_nTotalPeds`, `NumRandomCars`, `NumLawEnforcerCars`, plus foot-cop parity), giving authentic `1x` singleplayer crowd density on shared streets and independent full density when players spread across Portland, Staunton Island, and Shoreside Vale (`160 m` build / `200 m` drop hysteresis + unbuilt-spot collision guard + `EntityAdopt` handoff when owners depart).
- **Native `STATUS_PHYSICS` vehicles & real seats**: Remote vehicles run on GTA III's real physics with wheels, suspension, brake/reverse lights, horns, 3D Doppler sirens, smooth pose/velocity convergence (`CorrectRemoteVehicle` / `RestRemoteVehicle`), in-place carjack promotion (`CarPromoted`), driver → custodian → parked handoff (`VehicleSettled`), and real door/seat limits (4-door vs 2-door vs 1-seat, pulling out occupying NPC passengers).
- **Authentic singleplayer police & emergency services**: Native `CWanted`, `CCopPed`, `CRoadBlocks`, `CHeli::pHelis[0..1]` (`20 Hz` sync), `Pay'n'Spray` (`ResprayEvent`), Police Bribes, `Ambulances` (including synchronized Paramedic CPR revives), `Firetrucks`, `PlanWanted` (`PerPlayer` / `SharedCoop` / `Disabled`), configurable `MaxWantedLevel` (`1★–6★`), optional `HighStarEvasionDecay`, `CopHandover`, and lockstep `60 s` corpse/wreck lifetimes.
- **Full 6DoF VR & cross-asset play**: Quantized HMD + dual hands + calibrated right/left/dual/two-handed weapon poses (`NetVrRigCodec`) allow **Classic PC** rigid-model players and **Original Xbox** skinned-model players to play together seamlessly with local `VrRemoteBodyIK`, 5-channel leg locomotion blend capture (`NetPedAnimSync.h`), unified 1st/3rd-person player avatars + auto-matched VR hands (`PlayerAvatarModel`), interactive 4-seat VR doors, animated passenger drag-out/get-up, and drive-by own-car collision bypass.
- **Clean SP ↔ MP & Main Menu lifecycle**: Direct **MULTIPLAYER** entry on both `MENUPAGE_START_MENU` (Main Menu) and `MENUPAGE_PAUSE_MENU` (Pause Menu) backed by a shared 5-tab grouped Multiplayer Hub (`PLAY | JOIN | RULES | CREW | VOICE`) mirrored into the LovePad PDA Net App (`+ ARCADE` offline SP tab), active Classic vs Upstate variant compatibility badges, isolated per-variant Co-op save slots (`coop/`) with SP-save cloning and automatic chunked BLAKE2b-256 save mirroring, hard world reload (`CGame::ShutDownForRestart()` + `CGame::InitialiseWhenRestarting()`), clean return to Main Menu (when launched from Main Menu) or hidden temporary singleplayer auto-save & restore (`GTA3sf_mp_resume.tmp`), `15 s` server-timeout detection with `3-2-1` disconnect countdown, and automatic LovePad/overlay dismissal on connect/host/disconnect.

---

## 2. Rockstar North's 2001 Heritage & `re3` Constraints

### 2.1 Shelved `#ifdef GTA_NETWORK` Modes & Arenas
Liberty City VR preserves the surviving 2001 `american.gxt` modes (`FEN_TY0..7`) and `FEM_MA` arenas alongside Co-op Free Roam and community modes:
- **Co-op Sandbox / Free Roam** (default open-world across all 3 islands with optional `UnlockAllIslands` enabled by default).
- **PvP & Stealth Modes**: `Deathmatch` (`FEN_TY0`), `Team Deathmatch` (`FEN_TY2`), with a **Stealth Ruleset** checkbox (`FEN_TY1` / `FEN_TY3` suppressed radar blips unless firing loud weapons or sprinting, plus Stealth Bat support) and configurable Friendly Fire, spawn-shield invulnerability (`7 s`), and anti-camp randomized street spawns.
- **Objective Modes (`FEN_TY4..7`)**:
  - **Stash the Cash** (`FEN_TY4`) — Dedicated cash pickups & separate bank stash zones.
  - **Capture the Flag** (`FEN_TY5`) — Opposite-edge team bases, dedicated package flag models, carrier seat lock (on-foot or passenger only), and HUD carrier indicators.
  - **Rat Race** (`FEN_TY6`) — Dedicated randomized target pickups per round with carrier seat lock.
  - **Domination** (`FEN_TY7`) — 5-point (`A`–`E`) Battlefront-style capture pacing (`30 s` neutral → captured, `60 s` enemy → neutral → friendly, up to `2x` multi-player speed, contested stall, `30 s` all-5 domination countdown).
- **Community Modes**:
  - **Wave Survival** — Co-op escalating waves with street-snapped enemy spawns, shared scoring, wipe/disconnect accounting, and teammate-vicinity respawn.
  - **GTA Race** — Ground-snapped road-loop checkpoints with Turismo-style directional arrows, cyan intermediate / red final markers, configurable vehicle classes, and vehicle unflip/reset recovery.
  - **Cops 'n' Crooks** — Round-based gameplay with configurable round count + tiebreaker round, rotating Mafia Boss (`Salvatore` model) and designated driver, Police Captain tracking mechanic (losing Captain leaves stale static blips until updated by nearby cops), balanced team staging, and non-hostile neutral gang suppression.
- **Arenas**: Full **Liberty City (Open World)** (default), **Portland**, **Staunton Island**, **Shoreside Vale**, plus compact designated arenas across all three islands (`Chinatown`, `The Tower`, `The Sewer`, `Industrial Park`, `The Docks`, and compact Staunton/Shoreside districts). Spawn points and pickups are validated via `NetSpawnResolver.h` (`ThePaths` street snapping, ground-normal raycasts, water rejection, building/roof exclusion).

### 2.2 Engine Boundaries
- **Remote players are managed `CPed` proxies, never `CWorld::Players[1..N]`**: Local OpenXR anchors, `CPad`, `CWanted`, `CStreaming`, and `OculusVR` assume slot `0` (`FindPlayerPed()`).
- **Cross-ISA snapshot + ownership design**: `ARM64` vs `x86_64` floating-point differences and variable VR refresh rates (`72–144 Hz`) rule out deterministic input lockstep; little-endian fixed-width quantized packets (`ByteWriter`/`ByteReader`) keep cross-platform play identical.
- **Standalone headset host cap**: Standalone Quest/Pico listen-servers hard-cap at **4 players**; PCVR listen-hosts support up to **16**, and headless `libertyvr-server` up to **32**.
- **VR comfort**: Roomscale head offsets stay bounded (`0.45 m`), and carjacking/curb ejections support optional horizon-locked comfort transitions.

---

## 3. Protocol, Security & Vendored Dependencies

### 3.1 Vendored Dependencies & Provenance
- **ENet 1.3.18** (`overlay/vendor/enet-1.3.18/`, MIT License) — Archive SHA-256: `28603c895f9ed24a846478180ee72c7376b39b4bb1287b73877e5eae7d96b0dd`
- **Monocypher 4.0.2** (`overlay/vendor/monocypher-4.0.2/`, CC0-1.0 / BSD-2-Clause) — Archive SHA-256: `38d07179738c0c90677dba3ceb7a7b8496bcfea758ba1a53e803fed30ae0879c`

### 3.2 ENet 4-Channel Layout (`MTU <= 1200 B`, Protocol `v28`)
Default ports: **Game UDP `23314`**, **LAN Discovery UDP `23315`**, **Room Broker/Relay UDP `23316`**.

| Channel | ENet Delivery | Rate | Contents |
| :--- | :--- | :--- | :--- |
| **Ch 0 (`Control`)** | Reliable Ordered | Event | X25519/AEAD handshake (`ClientHello` / `ServerChallenge` / `ClientAuth` / `ServerWelcome`), `SessionManifest`, `EntitySpawn`/`Despawn`/`Adopt`, `VehicleCustody`/`CarPromoted`, `PlayerAvatarSync`, `MatchLifecycle`, scoreboards, admin kicks |
| **Ch 1 (`Events`)** | Reliable Sequenced | Event | Weapon fire, projectiles/flamethrower, lag-compensated `DamageClaim` (`<= 250 ms` rewind), victim-auth `PlayerHealthSync`, `SeatClaim`/`SeatLeave`, `WantedLevelUpdate`, `CopHandover`, `ResprayEvent`, `PickupTaken`, `PedRevived`, `PedSpeech`, `WorldEffect`, `CoopActivity`, `CarRadioSync`, `Ping3d` |
| **Ch 2 (`Snapshots`)** | Unreliable Sequenced | **20–30 Hz** (`~45 Hz` active driver) | `NetVrRigSnapshot` (`78 B` rig payload w/ HMD, dual hands, calibrated weapon pose, leg locomotion weights/phase) & owned `NetVehicleSnapshot` |
| **Ch 3 (`AmbientVoice`)** | Unreliable Sequenced | **5–12.5 Hz** ambient / voice frames | `StreamPick` credit-scheduled ambient ped/traffic batches, `20 Hz` `CHeli` sync, `CTrain` & Shoreside lift-bridge infra sync, and spatial 3D Opus/PCM proximity voice frames |

---

## 4. Key Modules & Codebase Map

| Subsystem | Key Files |
| :--- | :--- |
| **Shared Protocol & Core** | `overlay/src/net/NetProtocol.h`, `NetManifest.h`, `NetQuantize.h`, `NetVrRigCodec.h`, `NetOwnership.h`, `NetDistributedWorld.h`, `NetCoordinator.h/.cpp`, `NetTransport.h`, `NetTransportEnet.cpp` |
| **Discovery, WAN & Server Ops** | `overlay/src/net/NetDiscovery.h/.cpp`, `NetRoomBroker.h/.cpp`, `NetServerOps.h`, `NetServerFavorites.h`, `NetStudioConfig.h`, `NetScriptHash.h` |
| **Game Modes & Activities** | `overlay/src/net/NetMatchRules.h`, `NetObjectiveModes.h`, `NetWaveSurvival.h`, `NetCoopActivities.h`, `NetSoloArcade.h`, `NetSpawnResolver.h` |
| **Client Engine Integration** | `overlay/src/net/NetGameSession.h/.cpp`, `NetPedAnimSync.h`, `NetProjectileSync.h`, `NetWantedEscalation.h`, `NetVrPassenger.h`, `NetAoiRelevancy.h`, `overlay/src/net/client/` (`NetClientPoolGuards.h`, `NetClientTransition.h`, `FlatVrRigInput.h`) |
| **Story Co-op & Tabbed Hub** | `overlay/src/net/NetStoryCoop.h`, `NetCoopDifficulty.h`, `NetCoopDowned.h`, `NetMultiplayerMenuModel.h`, `overlay/src/save/CoopSaveManager.h`, `overlay/src/core/QuestNativeMultiplayer.h/.cpp` |
| **Voice & Social VR** | `overlay/src/net/NetVoiceChat.h`, `NetVoiceSpatializer.h`, `overlay/src/vr/QuestPdaApps.cpp` (LovePad Net App) |
| **Unified Avatars & VR Hands** | `overlay/src/peds/PlayerAvatarCatalog.h`, `PlayerAvatarModel.h/.cpp`, `VrBodyIK.h/.cpp`, `QuestBodyPosture.h`, `overlay/src/vr/VRHandModel.cpp` |
| **Standalone Tools & Patches** | `overlay/server/server_main.cpp` (`libertyvr-server`), `overlay/desktop/FlatClientApp.*` (`libertyvr-flat-client`), `patches/06-multiplayer-world.patch` |

---

## 5. V3 Implementation Roadmap & Status

| Phase | Scope & Key Deliverables | Status |
| :--- | :--- | :--- |
| **V3-1** | Protocol v20+, pure distributed policies (`NetDistributedWorld.h`), data-free `NetCoordinator`, lightweight `libertyvr-server` GUI/CLI with INI persistence & LovePad-parity controls; retired V2 `ServerWorldRuntime` / `NetMultiAnchor` / Sim-VR bots. | **Done** |
| **V3-2** | True stock-`re3` `libertyvr-flat-client` (native time-of-day lighting, 3rd/1st-person toggle, stock HUD/radar, `DMAudio`, `F1` control panel, `F2` Free-Fly Spectator & 3D Entity-Owner Inspector). | **Done** |
| **V3-3** | Distributed ambient population (`CWorld::Add`/`Remove` seams, `160 m / 200 m` hysteresis, `StreamPick` scheduler, `EntityAdopt` handoff, `CPed::Say` speech hook, default `UnlockAllIslands`, flatscreen No-Clip + Fly). | **Done** |
| **V3-4** | Native `STATUS_PHYSICS` remote vehicles, `CorrectRemoteVehicle`/`RestRemoteVehicle`, `Custodian`/`VehicleSettled`, `CarPromoted` in-place hijack, proofed replicas, victim-auth health & cheats, 5-channel leg locomotion sync. | **Done** |
| **V3-5** | `PlanWanted` (`PerPlayer` / `SharedCoop` / `Disabled`), `MaxWantedLevel` (`1★–6★`), `HighStarEvasionDecay`, `Pay'n'Spray`, `PickupTaken`, `CopHandover`, `20 Hz` `CHeli` sync, 3-island hospital/police restarts, 4-door/2-door/1-seat caps, NPC passenger pull-out, Paramedic CPR revive sync, lockstep `60 s` corpses/wrecks, animated passenger drag-out/get-up, drive-by own-car shield. | **Done** |
| **V3-6** | Clean PDA/overlay auto-dismiss, hidden temporary SP auto-save/restore (`GTA3sf_mp_resume.tmp`), `15 s` server-timeout + `3-2-1` disconnect countdown, LAN discovery hardening, and Quest 3 / Pico 4 ↔ PCVR cross-play testing. *(Standalone Quest 3 ↔ Pico 4 direct LAN/IP discovery remains pending router AP-isolation verification; Windows PCVR runtime validation pending on Windows host.)* | **Done (Linux PCVR & Headset↔PCVR)** |
| **V3-7** | Full competitive & cut 2001 modes (`DM`, `TDM` + Stealth ruleset, `Stash the Cash`, `CTF`, `Rat Race`, Battlefront-style 5-point `Domination`, `Wave Survival`, `GTA Race`, round-based `Cops 'n' Crooks`), compact Staunton/Shoreside arenas, balanced team staging, persistent HUD strip, replicated `7 s` spawn shield, and LovePad/Server parity. | **Done** |
| **V3-8** | Spatial 3D proximity voice chat (`NetVoiceChat.h` / `NetVoiceSpatializer.h`), VAD/PTT/mute/volume controls, cabin/team-radio routing, 3D speaking indicators, 3D tactical waypoint pings, and toggleable VR distance nameplates. | **Done** |
| **V3-9** | WAN NAT traversal & `LC-XXXX` room broker/UDP relay (`NetRoomBroker`), server ops hardening (`NetServerOps.h`: kick/ban, rate limiting, lobby password, hot-reload), and saved server favorites (`NetServerFavorites.h`). | **Done** |
| **V3-10** | Shared open-world activities (`NetCoopActivities.h`: Rampage, Vigilante, Paramedic, Firefighter, Taxi), shared pickups/garages/8-Ball bombs, synchronized El-Train/Subway (`CTrain`) + train onboarding posture, Shoreside Vale lift bridge sync, and sample-accurate stock car radio sync. | **Done** |
| **Singleplayer Backports & Polish** | Multi-door passenger riding + NPC ride-along + drive-by self-collision bypass, offline Solo Arcade via LovePad (`NetSoloArcade.h`), High-Star Evasion Decay, All-3-Islands Unlock, Quick-Snapshot Save/Restore, 3D Tactical Ping, Prop VFX & Car Unflip, Comfort Curb/Drag-Out toggle, `06-multiplayer-world.patch` split, shared FX toggles, passenger cull-zone fix, and unified 1st/3rd-person Player Avatars + Auto-Matched VR Hands (Classic PC & Original Xbox). | **Done** |
| **V3-11** | **Full Co-op Story Missions (`main.scm` Lead-Player Script Authority, 2–4p Cap) & Main Menu Tabbed Multiplayer Hub** — Listen-Host or Dedicated-Server Designated Script Lead (`ClientId 0` or auto-elected/transferable) running `CTheScripts` with `MissionAuthoritative` entity replication, temporary non-lead mission-vehicle driving custody, multi-player active-mission script opcode hooks (`LOCATE_PLAYER_*`, `IS_PLAYER_IN_AREA_*`, `IS_PLAYER_IN_CAR/MODEL/ANY_CAR`, `ADD_SCORE`), synced cutscenes & crew regroup, Downed/30 s Bleedout + VR Revive + Shared Lives team-wipe gate, Dynamic Difficulty scaling (4 presets × 1–4p, hostiles only), Individual Wallets + Shared Mission/Package Payouts, Hybrid Pickups, Shared Lead-Authoritative Hideout & Import/Export Garages, isolated per-variant Co-op save slots (`coop/`) with SP-save cloning & chunked BLAKE2b-256 save mirroring, plus the shared 5-tab Main Menu / Pause Menu / LovePad Multiplayer Hub. *(Host C++17, ASan/UBSan & Linux PCVR compile validated; Windows PCVR & standalone headset runtime testing pending.)* | **Done (Linux PCVR / Host Tests)** |

---

## 6. Building & Testing (Host-Native, Zero Game Data Required)

```bash
# Configure, build, and run C++17 multiplayer, posture, and PDA host unit tests
cmake -S tools/tests --preset host-tests
cmake --build out/host-tests -j
ctest --test-dir out/host-tests -R "test-net|test-coop|test-mp-menu|test-body-posture|test-pda-layout|test-traffic-visibility|test-ambient-camera|libertyvr-server" --output-on-failure

# Run Clang AddressSanitizer + UndefinedBehaviorSanitizer across NetCore, Story Co-op, ENet & Monocypher
cmake -S tools/tests -B out/host-tests-asan -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DLIBERTYVR_ASAN=ON -DLIBERTYVR_UBSAN=ON -DLIBERTYVR_THIN_LTO=OFF
cmake --build out/host-tests-asan --target \
  test-coop-difficulty test-coop-downed test-coop-saves test-mp-menu-model test-net-story-coop \
  test-net-quantize test-net-manifest test-net-ownership test-net-coordinator-loopback \
  test-net-phase1b test-net-phase2 test-net-phase3 test-net-spawn-resolver \
  test-net-v3-distributed test-net-wanted test-pda-layout libertyvr-server
ctest --test-dir out/host-tests-asan -R "test-coop|test-mp-menu|test-net|test-pda-layout|libertyvr-server" --output-on-failure

# Standalone data-free server & LC-XXXX room broker self-tests
./out/host-tests/libertyvr-server --help
./out/host-tests/libertyvr-server --self-test
./out/host-tests/libertyvr-server --broker-only --port 23316 --ticks 5
```
