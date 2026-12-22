#include "NetCoordinator.h"
#include "NetTransport.h"
#include "NetVrPassenger.h"
#include "NetWaveSurvival.h"
#include "QuestTrafficVisibility.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

using namespace lcvr::net;

namespace {

void StepAll(uint32_t &nowMs, uint32_t stepMs, int count,
             NetCoordinator &srv, std::vector<std::unique_ptr<NetClientSession>> &clients)
{
	for(int i = 0; i < count; ++i){
		nowMs += stepMs;
		srv.Step(nowMs);
		for(auto &c : clients) c->Step(nowMs);
	}
}

void TestDistributedEntityLifecycleBatchingAndLeaseMigration()
{
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 20, 5, 0, 0x2026u });

	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.traffic = TrafficDensityMode::Normal;
	cfg.manifest.wanted = WantedPolicy::SharedCoop;
	cfg.manifest.maxPlayers = 8;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x5001u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	// 1 Quest StandaloneHeadset client + 2 PCVR clients -> cluster quota must clamp to Quest tier!
	std::vector<std::unique_ptr<NetClientSession>> clients;
	for(int i = 0; i < 3; ++i){
		SessionManifest cm = cfg.manifest;
		cm.hostTier = (i == 0) ? HostTier::StandaloneHeadset : HostTier::DesktopPcvr;
		cm.assetPack = (i == 0) ? AssetPackVariant::PcClassicRigid : AssetPackVariant::OriginalXboxSkinned;
		auto c = std::make_unique<NetClientSession>(
			cm, "Coop" + std::to_string(i),
			std::make_unique<LoopbackSimTransport>(hub), 0x6000u + static_cast<uint64_t>(i));
		assert(c->Connect("127.0.0.1", server.BoundPort()));
		clients.push_back(std::move(c));
	}

	uint32_t nowMs = 0;
	StepAll(nowMs, 33, 25, server, clients);
	assert(server.ConnectedPlayerCount() == 3);
	assert(server.LowestConnectedTier() == HostTier::StandaloneHeadset);
	const auto quota = server.CurrentClusterQuota();
	assert(quota.maxVehicles > 0 && quota.maxVehicles <= 20);
	assert(quota.maxPeds > 0 && quota.maxPeds <= 30);

	// Position players: Client 0 at (0,0), Client 1 at (140,0) looking +Y, Client 2 far away at (600,0).
	auto pushRig = [&](int idx, Vec3 pos) {
		NetVrRigSnapshot r{};
		r.rootPos = pos;
		r.bodyYawRad = 0.0f;
		assert(clients[idx]->SendVrRigSnapshot(r));
	};
	pushRig(0, { 0.0f, 0.0f, 15.0f });
	pushRig(1, { 140.0f, 0.0f, 15.0f });
	pushRig(2, { 600.0f, 0.0f, 15.0f });
	StepAll(nowMs, 33, 8, server, clients);

	// Anti-pop-in check: Client 0 attempts to spawn an ambient cruise car at (155, 0) (valid for 0,
	// but right next to Client 1!) -> server MUST reject!
	assert(clients[0]->RequestEntitySpawn(NetEntityKind::Vehicle, 90, { 155.0f, 0.0f, 15.0f }, OwnershipTier::CruiseOwned));
	StepAll(nowMs, 33, 8, server, clients);
	assert(server.Ownership().ActiveCount() == 0);

	// Valid ambient cruise spawn at (-162, 0) (valid ring for Client 0, far from Client 1 & 2) -> ACCEPTED!
	assert(clients[0]->RequestEntitySpawn(NetEntityKind::Vehicle, 90, { -162.0f, 0.0f, 15.0f }, OwnershipTier::CruiseOwned));
	assert(clients[0]->RequestEntitySpawn(NetEntityKind::AmbientPed, 14, { -160.0f, 10.0f, 15.0f }, OwnershipTier::CruiseOwned));
	StepAll(nowMs, 33, 10, server, clients);
	assert(server.Ownership().ActiveCount() == 2);
	assert(clients[0]->KnownEntities().size() == 2);
	// Client 1 is at (140, 0), 302 m away (> 260 m PCVR AOI) -> culled until moving closer!
	assert(clients[1]->KnownEntities().size() == 0);

	uint16_t carId = kInvalidEntityId, pedId = kInvalidEntityId;
	for(const auto &kv : clients[0]->KnownEntities()){
		if(kv.second.kind == NetEntityKind::Vehicle) carId = kv.first;
		if(kv.second.kind == NetEntityKind::AmbientPed) pedId = kv.first;
	}
	assert(carId != kInvalidEntityId && pedId != kInvalidEntityId);

	// Move Client 1 within AOI of the ambient entities (at (-50, 0), ~112 m away), keep Client 2 at (600, 0).
	pushRig(1, { -50.0f, 0.0f, 15.0f });
	StepAll(nowMs, 33, 14, server, clients);
	assert(clients[1]->KnownEntities().size() == 2);
	assert(clients[2]->KnownEntities().size() == 0);

	// Client 0 streams an MTU-safe AmbientBatchSnapshot (8 Hz cruise tier) for car + ped.
	NetVehicleSnapshot carSnap{};
	carSnap.entityId = carId;
	carSnap.leaseEpoch = 1;
	carSnap.modelId = 90;
	carSnap.position = { -150.0f, 2.0f, 15.0f };
	carSnap.health = 950;

	NetAmbientPedSnapshot pedSnap{};
	pedSnap.entityId = pedId;
	pedSnap.leaseEpoch = 1;
	pedSnap.modelId = 14;
	pedSnap.position = { -148.0f, 8.0f, 15.0f };
	pedSnap.health = 100;

	assert(clients[0]->SendAmbientBatch({ pedSnap }, { carSnap }));
	StepAll(nowMs, 33, 8, server, clients);

	// Nearby Client 1 receives both ambient updates; distant Client 2 (>600 m) is spatially culled!
	NetVehicleSnapshot rxCar{};
	NetAmbientPedSnapshot rxPed{};
	assert(clients[1]->GetVehicleSnapshot(carId, rxCar));
	assert(std::fabs(rxCar.position.x - (-150.0f)) < 0.15f);
	assert(clients[1]->GetAmbientPedSnapshot(pedId, rxPed));
	assert(std::fabs(rxPed.position.x - (-148.0f)) < 0.15f);
	assert(!clients[2]->GetVehicleSnapshot(carId, rxCar));
	assert(!clients[2]->GetAmbientPedSnapshot(pedId, rxPed));

	// Lease migration: Client 0 drives 220 m away (+70, 0) while Client 1 stays 30 m from car (-120, 0).
	pushRig(0, { 70.0f, 0.0f, 15.0f });
	pushRig(1, { -120.0f, 0.0f, 15.0f });
	StepAll(nowMs, 33, 18, server, clients);

	// Coordinator must have migrated both leases to Client 1 (epoch 2) and broadcast LeaseUpdate!
	const ManagedNetEntity *srvCar = server.Ownership().Find(carId);
	assert(srvCar != nullptr && srvCar->ownerPlayerId == clients[1]->LocalPlayerId() && srvCar->leaseEpoch == 2);
	const ManagedNetEntity *cli1Car = clients[1]->FindEntity(carId);
	assert(cli1Car != nullptr && cli1Car->ownerPlayerId == clients[1]->LocalPlayerId() && cli1Car->leaseEpoch == 2);

	// Stale epoch-1 VehicleSnapshot from old owner (Client 0) MUST be dropped by server!
	carSnap.position = { 999.0f, 999.0f, 15.0f };
	assert(clients[0]->SendVehicleSnapshot(carSnap));
	StepAll(nowMs, 33, 6, server, clients);
	assert(std::fabs(server.Ownership().Find(carId)->position.x - (-150.0f)) < 0.25f);

	// New owner (Client 1) with epoch 2 succeeds!
	carSnap.leaseEpoch = 2;
	carSnap.position = { -140.0f, 5.0f, 15.0f };
	assert(clients[1]->SendVehicleSnapshot(carSnap));
	StepAll(nowMs, 33, 6, server, clients);
	assert(std::fabs(server.Ownership().Find(carId)->position.x - (-140.0f)) < 0.25f);

	// Shared Co-op Wanted Level sync: Client 0 gains 4 stars -> all co-op teammates sync to 4 stars, then clear!
	assert(clients[0]->ReportLocalWantedLevel(4));
	StepAll(nowMs, 33, 8, server, clients);
	assert(server.SharedWantedStars() == 4);
	assert(clients[0]->EffectiveWantedStars() == 4);
	assert(clients[1]->EffectiveWantedStars() == 4);
	assert(clients[2]->EffectiveWantedStars() == 4);

	assert(clients[1]->ReportLocalWantedLevel(0));
	StepAll(nowMs, 33, 8, server, clients);
	assert(clients[0]->EffectiveWantedStars() == 0 && clients[2]->EffectiveWantedStars() == 0);

	std::printf("  distributed entity batching, lease migration & shared wanted sync PASS\n");
}

void TestLiveEnetMultiSeatVrPassengerAndComfortCarjack()
{
	// Part A: Co-op multi-seat passenger DoorGrabGesture routing over live ENet UDP (ephemeral port 0).
	{
		CoordinatorConfig cfg{};
		cfg.manifest.hostTier = HostTier::DedicatedServer;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.maxPlayers = 8;
		cfg.port = 0;
		cfg.deterministicCryptoSeed = 0x8100u;

		NetCoordinator server(cfg, CreateEnetUdpTransport());
		assert(server.Start());
		const uint16_t port = server.BoundPort();

		std::vector<std::unique_ptr<NetClientSession>> clients;
		for(int i = 0; i < 3; ++i){
			auto c = std::make_unique<NetClientSession>(
				cfg.manifest, "Rider" + std::to_string(i),
				CreateEnetUdpTransport(), 0x8200u + static_cast<uint64_t>(i));
			assert(c->Connect("127.0.0.1", port));
			clients.push_back(std::move(c));
		}

		const auto t0 = std::chrono::steady_clock::now();
		auto pumpLive = [&](int iterations) {
			for(int k = 0; k < iterations; ++k){
				const uint32_t ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
					std::chrono::steady_clock::now() - t0).count());
				server.Step(ms);
				for(auto &c : clients) c->Step(ms);
				std::this_thread::sleep_for(std::chrono::milliseconds(4));
			}
		};

		pumpLive(60);
		assert(server.ConnectedPlayerCount() == 3);

		// Riders stand beside the Kuruma at (10, 20, 15).
		for(int i = 0; i < 3; ++i){
			NetVrRigSnapshot r{};
			r.rootPos = { 10.0f + static_cast<float>(i), 20.0f, 15.0f };
			assert(clients[i]->SendVrRigSnapshot(r));
		}
		pumpLive(10);

		// Spawn a promoted Kuruma at (10, 20, 15).
		assert(clients[0]->RequestEntitySpawn(NetEntityKind::Vehicle, 91, { 10.0f, 20.0f, 15.0f }, OwnershipTier::PromotedActive));
		pumpLive(25);
		assert(clients[0]->KnownEntities().size() == 1);
		const uint16_t vehId = clients[0]->KnownEntities().begin()->first;

		// Client 0 grabs DriverLeft -> seat 0.
		assert(clients[0]->RequestVehicleSeat(vehId, PreferredSeatForDoorGrab(VehicleDoorSide::DriverLeft)));
		pumpLive(25);
		assert(clients[0]->LocalVehicleId() == vehId && clients[0]->LocalVehicleSeat() == 0);
		assert(!AllowsFullPassengerVrArsenal(clients[0]->LocalVehicleSeat() >= 1));

		// Client 1 grabs PassengerRight -> front-right shotgun seat 1 (full 360 VR passenger arsenal!).
		assert(clients[1]->RequestVehicleSeat(vehId, PreferredSeatForDoorGrab(VehicleDoorSide::PassengerRight)));
		pumpLive(25);
		assert(clients[1]->LocalVehicleId() == vehId && clients[1]->LocalVehicleSeat() == 1);
		assert(AllowsFullPassengerVrArsenal(clients[1]->LocalVehicleSeat() >= 1));

		// Client 2 grabs friendly-occupied DriverLeft -> Co-op mode routes automatically to rear seat 2!
		assert(clients[2]->RequestVehicleSeat(vehId, PreferredSeatForDoorGrab(VehicleDoorSide::DriverLeft)));
		pumpLive(25);
		assert(clients[2]->LocalVehicleId() == vehId && clients[2]->LocalVehicleSeat() == 2);

		// Verify passenger cabin anchor geometry.
		const auto seat1Pose = ComputePassengerSeatWorldPose(
			{ 10.0f, 20.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 1);
		assert(seat1Pose.worldPos.x > 10.4f && seat1Pose.worldPos.z > 15.2f);

		// Client 1 leaves passenger seat cleanly.
		assert(clients[1]->RequestLeaveVehicleSeat(vehId));
		pumpLive(25);
		assert(clients[1]->LocalVehicleId() == kInvalidEntityId && clients[1]->LocalVehicleSeat() == 7);
	}

	// Part B: PvP Deathmatch carjacking transfers ownership lease & computes zero-tilt comfort curb eject!
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 15, 0, 0, 0x9900u });
		CoordinatorConfig cfg{};
		cfg.manifest.hostTier = HostTier::DesktopPcvr;
		cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
		cfg.port = kDefaultGamePort;
		cfg.deterministicCryptoSeed = 0x9100u;

		NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(server.Start());

		std::vector<std::unique_ptr<NetClientSession>> clients;
		for(int i = 0; i < 2; ++i){
			auto c = std::make_unique<NetClientSession>(
				cfg.manifest, "PvP" + std::to_string(i),
				std::make_unique<LoopbackSimTransport>(hub), 0x9200u + static_cast<uint64_t>(i));
			assert(c->Connect("127.0.0.1", server.BoundPort()));
			clients.push_back(std::move(c));
		}

		uint32_t nowMs = 0;
		StepAll(nowMs, 33, 20, server, clients);
		assert(clients[0]->RequestEntitySpawn(NetEntityKind::Vehicle, 105, { 0.0f, 0.0f, 15.0f }, OwnershipTier::PromotedActive));
		StepAll(nowMs, 33, 8, server, clients);
		const uint16_t vehId = clients[0]->KnownEntities().begin()->first;

		assert(clients[0]->RequestVehicleSeat(vehId, 0));
		StepAll(nowMs, 33, 8, server, clients);
		assert(clients[0]->LocalVehicleSeat() == 0);

		// Enemy Client 1 pulls driver door -> carjack granted, leaseEpoch increments, Client 0 gets eject event!
		assert(clients[1]->RequestVehicleSeat(vehId, 0));
		StepAll(nowMs, 33, 8, server, clients);
		assert(clients[1]->LocalVehicleId() == vehId && clients[1]->LocalVehicleSeat() == 0);
		assert(clients[0]->LocalVehicleId() == kInvalidEntityId && clients[0]->LocalVehicleSeat() == 7);
		assert(server.Ownership().Find(vehId)->ownerPlayerId == clients[1]->LocalPlayerId());
		assert(server.Ownership().Find(vehId)->leaseEpoch == 2);

		SeatTransitionEvent eject{};
		assert(clients[0]->PopPendingEjectEvent(eject));
		assert(eject.ejectedPlayerId == clients[0]->LocalPlayerId());
		const auto curb = ComputeCurbEjectPose(
			{ 0.0f, 0.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 0, 1.23f);
		assert(curb.worldPos.x < -1.4f && std::fabs(curb.preservedYawRad - 1.23f) < 1e-4f);
		assert(curb.pitchRad == 0.0f && curb.rollRad == 0.0f);
	}

	std::printf("  live ENet multi-seat VR passenger & PvP comfort carjack PASS\n");
}

void TestWaveSurvivalProgressionAndTrafficQuotaCaps()
{
	// 1. Verify WaveSurvivalController faction escalation Waves 1..5 & Quest concurrency cap.
	WaveSurvivalController ctrl;
	const std::vector<PlayerBubbleObserver> players = {
		{ 0, 0, { 100.0f, 100.0f, 15.0f }, { 0.0f, 1.0f, 0.0f }, true },
		{ 1, 0, { 120.0f, 105.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, true }
	};

	uint32_t nowMs = 1000;
	const WaveFaction expectedFactions[5] = {
		WaveFaction::LeoneMob,
		WaveFaction::Triads,
		WaveFaction::Diablos,
		WaveFaction::ColombianCartel,
		WaveFaction::SwatTactical
	};

	for(int w = 1; w <= 5; ++w){
		std::vector<WaveEnemySpawnSpec> spawns;
		ctrl.StepAndGenerateSpawns(nowMs, HostTier::StandaloneHeadset, players, spawns);
		assert(ctrl.State().waveNumber == static_cast<uint16_t>(w));
		assert(ctrl.State().faction == expectedFactions[w - 1]);
		assert(ctrl.State().activeSpawned <= 20); // Strictly respects Quest XR2 concurrent ped budget!

		// Every spawned enemy must lie outside kMinEnemyRingFromAnyPlayerM of all teammates.
		for(const auto &sp : spawns){
			for(const auto &p : players){
				const float d = std::hypot(sp.position.x - p.position.x, sp.position.y - p.position.y);
				assert(d >= WaveSurvivalController::kMinEnemyRingFromAnyPlayerM - 0.1f);
			}
		}

		// Eliminate all enemies in this wave (with incremental respawns if wave > concurrent cap).
		while(ctrl.State().remainingAlive > 0){
			if(ctrl.State().activeSpawned == 0){
				ctrl.StepAndGenerateSpawns(nowMs, HostTier::StandaloneHeadset, players, spawns);
				assert(!spawns.empty());
			}
			assert(ctrl.RecordWaveEnemyKilled(nowMs));
			nowMs += 200;
		}
		assert(ctrl.State().intermission && ctrl.State().resupplyGranted);
		nowMs += WaveSurvivalController::kIntermissionMs + 100;
	}

	// 2. End-to-end WaveSurvival replication through NetCoordinator -> NetClientSession.
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 0, 0, 0x7711u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::StandaloneHeadset;
	cfg.manifest.mode = GameModeId::WaveSurvival;
	cfg.manifest.maxPlayers = 4;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x7722u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	std::vector<std::unique_ptr<NetClientSession>> clients;
	clients.push_back(std::make_unique<NetClientSession>(
		cfg.manifest, "Survivor0", std::make_unique<LoopbackSimTransport>(hub), 0x7733u));
	assert(clients[0]->Connect("127.0.0.1", server.BoundPort()));

	uint32_t simMs = 0;
	StepAll(simMs, 33, 15, server, clients);
	NetVrRigSnapshot rig{};
	rig.rootPos = { 940.0f, -430.0f, 15.0f };
	assert(clients[0]->SendVrRigSnapshot(rig));
	StepAll(simMs, 33, 15, server, clients);

	assert(clients[0]->CurrentWaveState().waveNumber == 1);
	assert(clients[0]->CurrentWaveState().faction == WaveFaction::LeoneMob);
	assert(!clients[0]->KnownEntities().empty());

	// Client reports eliminating a wave enemy -> coordinator decrements remainingAlive & broadcasts update.
	const uint8_t beforeAlive = clients[0]->CurrentWaveState().remainingAlive;
	const uint16_t enemyId = clients[0]->KnownEntities().begin()->first;
	assert(clients[0]->ReportWaveEnemyKilled(enemyId));
	StepAll(simMs, 33, 10, server, clients);
	assert(clients[0]->CurrentWaveState().remainingAlive == beforeAlive - 1);

	// 3. Verify QuestTrafficVisibility cluster quota clamping & clean restoration.
	const int baseCars = QuestTrafficVisibility::MaxCarsFromPercent(100);
	const int basePeds = QuestTrafficVisibility::MaxPedsFromPercent(100);
	assert(baseCars > 8 && basePeds > 10);
	QuestTrafficVisibility::SetMultiplayerClusterCaps(true, 6, 9);
	assert(QuestTrafficVisibility::MaxCarsFromPercent(100) == 6);
	assert(QuestTrafficVisibility::MaxPedsFromPercent(100) == 9);
	QuestTrafficVisibility::ClearMultiplayerClusterCaps();
	assert(QuestTrafficVisibility::MaxCarsFromPercent(100) == baseCars);
	assert(QuestTrafficVisibility::MaxPedsFromPercent(100) == basePeds);

	std::printf("  WaveSurvival 5-wave escalation, replication & traffic cluster caps PASS\n");
}

void TestMaxWantedStarCapEnforcement()
{
	// Verify server clamps both SharedCoop and PerPlayer WantedLevelUpdate stars to manifest.maxWantedStars (1..6).
	for(WantedPolicy policy : { WantedPolicy::SharedCoop, WantedPolicy::PerPlayer }){
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 0, 0, 0x9911u });
		CoordinatorConfig cfg{};
		cfg.manifest.hostTier = HostTier::DesktopPcvr;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.arena = ArenaMapId::Portland;
		cfg.manifest.wanted = policy;
		cfg.manifest.maxWantedStars = 3;
		cfg.manifest.allowCheats = true;
		cfg.manifest.maxPlayers = 8;
		cfg.port = kDefaultGamePort;
		cfg.deterministicCryptoSeed = (policy == WantedPolicy::SharedCoop) ? 0x9A01u : 0x9B01u;

		NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(server.Start());

		std::vector<std::unique_ptr<NetClientSession>> clients;
		for(int i = 0; i < 2; ++i){
			SessionManifest cm = cfg.manifest;
			cm.maxWantedStars = 6; // Client default differs; server manifest must win on welcome
			cm.allowCheats = false;
			auto c = std::make_unique<NetClientSession>(
				cm, "P" + std::to_string(i), std::make_unique<LoopbackSimTransport>(hub),
				cfg.deterministicCryptoSeed + 100u + static_cast<uint64_t>(i));
			assert(c->Connect("127.0.0.1", server.BoundPort()));
			clients.push_back(std::move(c));
		}

		uint32_t nowMs = 0;
		StepAll(nowMs, 33, 18, server, clients);
		for(const auto &c : clients){
			assert(c->GetState() == NetClientSession::State::Connected);
			assert(c->ServerManifest().arena == ArenaMapId::Portland);
			assert(c->ServerManifest().maxWantedStars == 3);
			assert(c->ServerManifest().allowCheats == true);
		}

		// Client 0 reports 5 stars -> server MUST clamp to 3 stars!
		assert(clients[0]->ReportLocalWantedLevel(5));
		StepAll(nowMs, 33, 8, server, clients);
		assert(clients[0]->EffectiveWantedStars() == 3);
		if(policy == WantedPolicy::SharedCoop){
			assert(server.SharedWantedStars() == 3);
			assert(clients[1]->EffectiveWantedStars() == 3);
		}else{
			assert(clients[1]->EffectiveWantedStars() == 0);
		}

		for(auto &c : clients) c->Disconnect();
		server.Stop();
	}
	std::printf("  maxWantedStars (1..6) server clamping (SharedCoop & PerPlayer) + Portland manifest sync PASS\n");
}

void TestProjectileAndFlamethrowerLoopback()
{
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 0, 0, 0xC001u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
	cfg.manifest.arena = ArenaMapId::RedLight;
	cfg.manifest.maxPlayers = 8;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0xC002u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	std::vector<std::unique_ptr<NetClientSession>> clients;
	for(int i = 0; i < 2; ++i){
		auto c = std::make_unique<NetClientSession>(
			cfg.manifest, "P" + std::to_string(i), std::make_unique<LoopbackSimTransport>(hub),
			0xC100u + static_cast<uint64_t>(i));
		assert(c->Connect("127.0.0.1", server.BoundPort()));
		clients.push_back(std::move(c));
	}

	uint32_t nowMs = 0;
	StepAll(nowMs, 33, 18, server, clients);
	assert(clients[0]->GetState() == NetClientSession::State::Connected);
	assert(clients[1]->GetState() == NetClientSession::State::Connected);

	// Place Player 0 & Player 1 near Red Light street, plus 1 ambient ped & 1 vehicle.
	NetVrRigSnapshot r0{}, r1{};
	r0.rootPos = { 900.0f, -420.0f, 15.0f };
	r1.rootPos = { 900.0f, -405.0f, 15.0f }; // 15 m north of P0
	assert(clients[0]->SendVrRigSnapshot(r0));
	assert(clients[1]->SendVrRigSnapshot(r1));
	const uint16_t pedId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 31u, { 900.0f, -412.0f, 15.0f });
	const uint16_t vehId = server.ServerSpawnWorldEntity(NetEntityKind::Vehicle, 100u, { 903.0f, -406.0f, 15.0f });
	StepAll(nowMs, 33, 10, server, clients);

	// 1. Grenade Launch -> Bounce StateSync -> Detonate: relayed to P1 + authoritative blast damage to ped!
	NetProjectileEvent gLaunch{};
	gLaunch.op = NetProjectileOp::Launch;
	gLaunch.type = NetProjectileType::Grenade;
	gLaunch.clientSeq = 11u;
	gLaunch.fuseRemainingMs = 1500u;
	gLaunch.position = { 900.0f, -419.0f, 16.0f };
	gLaunch.velocity = { 0.0f, 10.0f, 4.0f };
	assert(clients[0]->SendProjectileEvent(gLaunch));
	StepAll(nowMs, 33, 6, server, clients);

	NetProjectileEvent recvP1{};
	assert(clients[1]->PopProjectileEvent(recvP1));
	assert(recvP1.op == NetProjectileOp::Launch && recvP1.type == NetProjectileType::Grenade && recvP1.projectileId != 0u);
	const uint16_t grenadeSrvId = recvP1.projectileId;

	NetProjectileEvent gSync{};
	gSync.op = NetProjectileOp::StateSync;
	gSync.type = NetProjectileType::Grenade;
	gSync.clientSeq = 11u;
	gSync.fuseRemainingMs = 900u;
	gSync.position = { 900.0f, -413.0f, 15.1f };
	gSync.velocity = { 0.5f, 3.0f, 2.0f };
	assert(clients[0]->SendProjectileEvent(gSync));
	StepAll(nowMs, 33, 6, server, clients);
	assert(clients[1]->PopProjectileEvent(recvP1));
	assert(recvP1.op == NetProjectileOp::StateSync && recvP1.projectileId == grenadeSrvId);

	NetProjectileEvent gDet{};
	gDet.op = NetProjectileOp::Detonate;
	gDet.type = NetProjectileType::Grenade;
	gDet.clientSeq = 11u;
	gDet.position = { 900.0f, -412.2f, 15.0f };
	assert(clients[0]->SendProjectileEvent(gDet));
	StepAll(nowMs, 33, 6, server, clients);
	assert(clients[1]->PopProjectileEvent(recvP1));
	assert(recvP1.op == NetProjectileOp::Detonate && recvP1.projectileId == grenadeSrvId);
	const ManagedNetEntity *pedAfterGrenade = server.Ownership().Find(pedId);
	assert(pedAfterGrenade != nullptr && pedAfterGrenade->destroyed);

	// 2. Molotov Launch -> Detonate: spawns 4 synchronized WorldEffectKind::Fire patches on P1!
	NetProjectileEvent mLaunch{};
	mLaunch.op = NetProjectileOp::Launch;
	mLaunch.type = NetProjectileType::Molotov;
	mLaunch.clientSeq = 12u;
	mLaunch.fuseRemainingMs = 1500u;
	mLaunch.position = { 900.0f, -418.0f, 16.0f };
	mLaunch.velocity = { 0.0f, 8.0f, 3.0f };
	assert(clients[0]->SendProjectileEvent(mLaunch));
	StepAll(nowMs, 33, 5, server, clients);
	assert(clients[1]->PopProjectileEvent(recvP1) && recvP1.op == NetProjectileOp::Launch);

	NetProjectileEvent mDet{};
	mDet.op = NetProjectileOp::Detonate;
	mDet.type = NetProjectileType::Molotov;
	mDet.clientSeq = 12u;
	mDet.position = { 900.0f, -408.0f, 15.0f };
	assert(clients[0]->SendProjectileEvent(mDet));
	StepAll(nowMs, 33, 6, server, clients);
	assert(clients[1]->PopProjectileEvent(recvP1) && recvP1.op == NetProjectileOp::Detonate);
	int molotovFireCount = 0;
	WorldEffectNotification fx{};
	while(clients[1]->PopWorldEffectEvent(fx)){
		if(fx.kind == WorldEffectKind::Fire) ++molotovFireCount;
	}
	assert(molotovFireCount == 4);

	// 3. RPG Rocket direct detonation next to vehicle & P1: destroys vehicle + applies PvP blast damage!
	NetProjectileEvent rDet{};
	rDet.op = NetProjectileOp::Detonate;
	rDet.type = NetProjectileType::Rocket;
	rDet.clientSeq = 13u;
	rDet.position = { 902.5f, -405.8f, 15.0f };
	assert(clients[0]->SendProjectileEvent(rDet));
	StepAll(nowMs, 33, 6, server, clients);
	const ManagedNetEntity *vehAfterRpg = server.Ownership().Find(vehId);
	assert(vehAfterRpg != nullptr && vehAfterRpg->destroyed);
	assert(!clients[1]->ReceivedDamageEvents().empty());

	// 4. Flamethrower cone fire: server-rewind damages nearby ambient ped + ignites synced ground fire!
	const uint16_t flamePedId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 32u, { 900.0f, -416.5f, 15.0f });
	StepAll(nowMs, 33, 4, server, clients);
	assert(clients[0]->SendWeaponFire(
		kWeaponTypeFlamethrower, 1u,
		{ 900.0f, -419.5f, 15.4f }, { 0.0f, 1.0f, 0.0f },
		{ 900.0f, -415.0f, 14.8f }, true, nowMs, 0u, WEAPON_HIT_WORLD, kInvalidEntityId));
	StepAll(nowMs, 33, 6, server, clients);
	const ManagedNetEntity *flamePed = server.Ownership().Find(flamePedId);
	assert(flamePed != nullptr && flamePed->health < 100u);
	bool sawFlameGroundFire = false;
	while(clients[1]->PopWorldEffectEvent(fx)){
		if(fx.kind == WorldEffectKind::Fire) sawFlameGroundFire = true;
	}
	assert(sawFlameGroundFire);

	for(auto &c : clients) c->Disconnect();
	server.Stop();
	std::printf("  Grenade bounce/detonate, Molotov fires, RPG blast & Flamethrower cone loopback PASS\n");
}

void TestMultiSeatDriverAndPassengerDriveBySync()
{
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 0, 0, 0xD001u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::RedLight;
	cfg.manifest.maxPlayers = 8;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0xD002u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	std::vector<std::unique_ptr<NetClientSession>> clients;
	for(int i = 0; i < 2; ++i){
		auto c = std::make_unique<NetClientSession>(
			cfg.manifest, "Crew" + std::to_string(i), std::make_unique<LoopbackSimTransport>(hub),
			0xD100u + static_cast<uint64_t>(i));
		assert(c->Connect("127.0.0.1", server.BoundPort()));
		clients.push_back(std::move(c));
	}

	uint32_t nowMs = 0;
	StepAll(nowMs, 33, 18, server, clients);

	// Spawn a 4-seat sedan + 2 ambient peds on the left & right sidewalks.
	const uint16_t carId = server.ServerSpawnWorldEntity(NetEntityKind::Vehicle, 100u, { 900.0f, -410.0f, 15.0f });
	const uint16_t leftPedId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 31u, { 892.0f, -410.0f, 15.0f });
	const uint16_t rightPedId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 32u, { 908.0f, -410.0f, 15.0f });
	StepAll(nowMs, 33, 8, server, clients);

	// P0 claims driver seat (0); P1 claims shotgun passenger seat (1).
	assert(clients[0]->RequestVehicleSeat(carId, 0));
	assert(clients[1]->RequestVehicleSeat(carId, 1));
	StepAll(nowMs, 33, 8, server, clients);
	assert(clients[0]->LocalVehicleId() == carId && clients[0]->LocalVehicleSeat() == 0);
	assert(clients[1]->LocalVehicleId() == carId && clients[1]->LocalVehicleSeat() == 1);

	// Both players report inVehicle = true on their VR rigs so server rewind ignores carId for BOTH!
	NetVrRigSnapshot drvRig{}, paxRig{};
	drvRig.rootPos = { 899.5f, -410.0f, 15.3f };
	drvRig.inVehicle = true; drvRig.vehicleNetId = carId; drvRig.vehicleSeat = 0;
	paxRig.rootPos = { 900.5f, -410.0f, 15.3f };
	paxRig.inVehicle = true; paxRig.vehicleNetId = carId; paxRig.vehicleSeat = 1;
	assert(clients[0]->SendVrRigSnapshot(drvRig));
	assert(clients[1]->SendVrRigSnapshot(paxRig));
	StepAll(nowMs, 33, 6, server, clients);

	// Driver fires Uzi left window at leftPedId; Passenger fires Uzi right window at rightPedId.
	const DriveByShotGeometry drvShot = ComputeDriveByMuzzleAndDir(
		{ 900.0f, -410.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 0u, 1);
	const DriveByShotGeometry paxShot = ComputeDriveByMuzzleAndDir(
		{ 900.0f, -410.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, 1u, 2);
	assert(clients[0]->SendWeaponFire(3u, 1u, drvShot.muzzlePos, drvShot.aimDir, { 892.0f, -410.0f, 15.3f }, false, nowMs));
	assert(clients[1]->SendWeaponFire(3u, 1u, paxShot.muzzlePos, paxShot.aimDir, { 908.0f, -410.0f, 15.3f }, false, nowMs));
	StepAll(nowMs, 33, 6, server, clients);

	// Both peers must receive each other's drive-by WeaponFireEvent, both peds took damage, and carId is UNHARMED!
	WeaponFireNotification fromPax{}, fromDrv{};
	assert(clients[0]->PopWeaponFireEvent(fromPax) && fromPax.shooterPlayerId == clients[1]->LocalPlayerId() && fromPax.weaponType == 3u);
	assert(clients[1]->PopWeaponFireEvent(fromDrv) && fromDrv.shooterPlayerId == clients[0]->LocalPlayerId() && fromDrv.weaponType == 3u);
	const ManagedNetEntity *carEnt = server.Ownership().Find(carId);
	const ManagedNetEntity *lPed = server.Ownership().Find(leftPedId);
	const ManagedNetEntity *rPed = server.Ownership().Find(rightPedId);
	assert(carEnt != nullptr && carEnt->health == 1000u);
	assert(lPed != nullptr && lPed->health < 100u);
	assert(rPed != nullptr && rPed->health < 100u);

	// Passenger leaves seat 1: local seat clears immediately (0 ms client-side exit, no snap-back),
	// then passenger boards rear-right seat (3) and leaves cleanly as well.
	assert(clients[1]->RequestLeaveVehicleSeat(carId));
	assert(clients[1]->LocalVehicleId() == kInvalidEntityId && clients[1]->LocalVehicleSeat() == 7u);
	StepAll(nowMs, 33, 8, server, clients);
	assert(clients[1]->LocalVehicleId() == kInvalidEntityId && clients[1]->LocalVehicleSeat() == 7u);
	assert(server.Ownership().Find(carId)->seatOccupants[1] == kInvalidPlayerId);

	assert(clients[1]->RequestVehicleSeat(carId, 3));
	StepAll(nowMs, 33, 8, server, clients);
	assert(clients[1]->LocalVehicleId() == carId && clients[1]->LocalVehicleSeat() == 3u);
	assert(clients[1]->RequestLeaveVehicleSeat(carId));
	assert(clients[1]->LocalVehicleId() == kInvalidEntityId && clients[1]->LocalVehicleSeat() == 7u);
	StepAll(nowMs, 33, 8, server, clients);
	assert(server.Ownership().Find(carId)->seatOccupants[3] == kInvalidPlayerId);

	for(auto &c : clients) c->Disconnect();
	server.Stop();
	std::printf("  multi-seat driver + passenger simultaneous Uzi drive-by sync PASS\n");
}

} // namespace

int main()
{
	std::printf("Running test-net-phase2...\n");
	TestDistributedEntityLifecycleBatchingAndLeaseMigration();
	TestLiveEnetMultiSeatVrPassengerAndComfortCarjack();
	TestWaveSurvivalProgressionAndTrafficQuotaCaps();
	TestMaxWantedStarCapEnforcement();
	TestProjectileAndFlamethrowerLoopback();
	TestMultiSeatDriverAndPassengerDriveBySync();
	std::printf("test-net-phase2 PASS\n");
	return 0;
}
