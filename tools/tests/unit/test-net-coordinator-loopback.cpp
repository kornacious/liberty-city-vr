#include "NetCoordinator.h"
#include "NetTransport.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

using namespace lcvr::net;

namespace {

void TestFourClientLoopbackWithLossLatencyAndBandwidthBudget()
{
	// 80 ms one-way latency (~160 ms RTT), 15 ms jitter, 5% unreliable snapshot loss.
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 80, 15, 5, 0xCAFEBABEu });

	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::StandaloneHeadset; // 4-player Quest/Pico listen-server tier!
	cfg.manifest.engine = EngineVariant::Classic;
	cfg.manifest.weapons = WeaponTableVariant::StockGta3;
	cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
	cfg.manifest.arena = ArenaMapId::RedLight;
	cfg.manifest.maxPlayers = 4;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x1010u;
	cfg.playerInterestRadiusMeters = 300.0f;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());
	assert(server.RoomCode().size() == 7 && server.RoomCode().rfind("LC-", 0) == 0);

	// 2 Quest clients (PC Classic Rigid) + 2 PCVR clients (Original Xbox Skinned) in one lobby.
	std::vector<std::unique_ptr<NetClientSession>> clients;
	for(int i = 0; i < 4; ++i){
		SessionManifest cm = cfg.manifest;
		cm.hostTier = (i < 2) ? HostTier::StandaloneHeadset : HostTier::DesktopPcvr;
		cm.assetPack = (i < 2) ? AssetPackVariant::PcClassicRigid : AssetPackVariant::OriginalXboxSkinned;
		auto c = std::make_unique<NetClientSession>(
			cm,
			"Player" + std::to_string(i),
			std::make_unique<LoopbackSimTransport>(hub),
			0x2000u + static_cast<uint64_t>(i) * 17u);
		assert(c->Connect("127.0.0.1", server.BoundPort()));
		clients.push_back(std::move(c));
	}

	uint32_t nowMs = 0;
	for(int tick = 0; tick < 30; ++tick){
		nowMs += 33;
		server.Step(nowMs);
		for(auto &c : clients) c->Step(nowMs);
	}

	assert(server.ConnectedPlayerCount() == 4);
	for(auto &c : clients){
		assert(c->GetState() == NetClientSession::State::Connected);
		assert(c->ServerRoomCode() == server.RoomCode());
	}

	// Verify bandwidth over 2 seconds of 20 Hz Quest-host snapshots + spatial interest culling:
	// Players 0, 1, 2 stand near RedLight (940, -430); Player 3 stands 600 m away in Staunton.
	const Vec3 positions[4] = {
		{ 940.0f, -430.0f, 15.0f },
		{ 950.0f, -430.0f, 15.0f },
		{ 945.0f, -420.0f, 15.0f },
		{ 300.0f, -430.0f, 15.0f } // >300 m away -> spatially culled from 0/1/2
	};

	const uint64_t bytesBeforeClient0 = clients[0]->GetTransportStats().bytesSent;
	const uint32_t simStartMs = nowMs;
	const uint8_t snapHz = RecommendedSnapshotHz(HostTier::StandaloneHeadset, 4);
	assert(snapHz == 20);
	const uint32_t snapIntervalMs = 1000u / snapHz; // 50 ms

	uint32_t lastSnapSentMs = nowMs;
	for(int step = 0; step < 80; ++step){ // 2.64 seconds simulated
		nowMs += 33;
		if(nowMs - lastSnapSentMs >= snapIntervalMs){
			lastSnapSentMs = nowMs;
			for(int i = 0; i < 4; ++i){
				NetVrRigSnapshot rig{};
				rig.tickSeq = static_cast<uint16_t>(step);
				rig.rootPos = positions[i];
				rig.headLocalOffset = { 0.10f, 0.0f, 0.0f };
				rig.rightHand.propKind = VrHandPropKind::Weapon;
				rig.rightHand.weaponType = 2;
				assert(clients[i]->SendVrRigSnapshot(rig));
			}
		}
		server.Step(nowMs);
		for(auto &c : clients) c->Step(nowMs);
	}

	const uint64_t bytesDeltaClient0 = clients[0]->GetTransportStats().bytesSent - bytesBeforeClient0;
	const double elapsedSec = static_cast<double>(nowMs - simStartMs) * 0.001;
	const double client0UpKbps = (static_cast<double>(bytesDeltaClient0) * 8.0) / (elapsedSec * 1000.0);
	std::printf("  4-client Quest-host simulated client upstream: %.2f kbps (budget < 65 kbps)\n", client0UpKbps);
	assert(client0UpKbps < 65.0);

	// Client 0 must have received rigs for nearby peers 1 & 2, and NOT far-away peer 3 (>300m).
	NetVrRigSnapshot sampled{};
	assert(clients[0]->SampleRemoteRig(clients[1]->LocalPlayerId(), nowMs, sampled));
	assert(clients[0]->SampleRemoteRig(clients[2]->LocalPlayerId(), nowMs, sampled));
	assert(!clients[0]->SampleRemoteRig(clients[3]->LocalPlayerId(), nowMs, sampled));

	// Lag-compensated Deathmatch headshot: Client 0 shoots Client 1's 6DoF head center (rewound 100 ms).
	const Vec3 targetHead = { 950.10f, -430.0f, 15.0f + kStandingPelvisToEyeZ };
	DamageClaim claim{};
	claim.targetPlayerId = clients[1]->LocalPlayerId();
	claim.clientShotServerTimeMs = nowMs - 100u;
	claim.rayOrigin = { 940.10f, -430.0f, 15.0f + kStandingPelvisToEyeZ };
	claim.rayDir = { targetHead.x - claim.rayOrigin.x, 0.0f, 0.0f };
	claim.maxRangeMeters = 50.0f;
	claim.weaponType = 2;
	claim.baseDamage = 35;
	assert(clients[0]->SendDamageClaim(claim));

	for(int tick = 0; tick < 20; ++tick){
		nowMs += 33;
		server.Step(nowMs);
		for(auto &c : clients) c->Step(nowMs);
	}

	PlayerScoreEntry score0{}, score1{};
	assert(server.GetPlayerScore(clients[0]->LocalPlayerId(), score0));
	assert(server.GetPlayerScore(clients[1]->LocalPlayerId(), score1));
	assert(score0.kills == 1 && score0.score == 150);
	assert(score1.deaths == 1);
	assert(!clients[0]->ReceivedDamageEvents().empty());
	assert(clients[0]->ReceivedDamageEvents().back().headshot);
	assert(clients[0]->ReceivedDamageEvents().back().killed);
	// Respawn point must move victim away from shooter's RedLight position (no spawn-camping).
	const Vec3 resp = clients[0]->ReceivedDamageEvents().back().respawnPos;
	const float respDist = std::hypot(resp.x - positions[0].x, resp.y - positions[0].y);
	assert(respDist > 40.0f);
	assert(!clients[0]->LastScoreboard().empty());
}

void TestLiveEnetUdpLoopback()
{
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.engine = EngineVariant::Classic;
	cfg.manifest.weapons = WeaponTableVariant::StockGta3;
	cfg.manifest.mode = GameModeId::FreeRoamNoTraffic;
	cfg.manifest.maxPlayers = 8;
	cfg.port = 0; // Ephemeral OS-assigned port so parallel CTest workers never collide
	cfg.deterministicCryptoSeed = 0x9999u;

	NetCoordinator server(cfg, CreateEnetUdpTransport());
	assert(server.Start());
	const uint16_t boundPort = server.BoundPort();
	assert(boundPort != 0);

	SessionManifest m0 = cfg.manifest;
	m0.assetPack = AssetPackVariant::PcClassicRigid;
	SessionManifest m1 = cfg.manifest;
	m1.assetPack = AssetPackVariant::OriginalXboxSkinned;

	NetClientSession c0(m0, "LiveQuest", CreateEnetUdpTransport(), 0x7001u);
	NetClientSession c1(m1, "LivePCVR", CreateEnetUdpTransport(), 0x7002u);

	// Also verify mismatched Upstate client is cleanly rejected over live ENet UDP!
	SessionManifest mBad = cfg.manifest;
	mBad.engine = EngineVariant::Upstate;
	NetClientSession cBad(mBad, "MismatchUpstate", CreateEnetUdpTransport(), 0x7003u);

	assert(c0.Connect("127.0.0.1", boundPort));
	assert(c1.Connect("127.0.0.1", boundPort));
	assert(cBad.Connect("127.0.0.1", boundPort));

	const auto t0 = std::chrono::steady_clock::now();
	uint32_t nowMs = 0;
	for(int i = 0; i < 200; ++i){
		nowMs = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - t0).count());
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
		cBad.Step(nowMs);
		if(c0.GetState() == NetClientSession::State::Connected &&
		   c1.GetState() == NetClientSession::State::Connected &&
		   cBad.GetState() == NetClientSession::State::Rejected)
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	assert(c0.GetState() == NetClientSession::State::Connected);
	assert(c1.GetState() == NetClientSession::State::Connected);
	assert(cBad.GetState() == NetClientSession::State::Rejected);
	assert(cBad.LastRejectReason() == RejectReason::EngineVariantMismatch);
	assert(server.ConnectedPlayerCount() == 2);

	// Send live 6DoF VR rigs over ENet UDP Channel::Snapshots.
	NetVrRigSnapshot r0{};
	r0.rootPos = { 10.0f, 20.0f, 15.0f };
	NetVrRigSnapshot r1{};
	r1.rootPos = { 18.0f, 20.0f, 15.0f };
	for(int i = 0; i < 25; ++i){
		nowMs = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - t0).count());
		r0.tickSeq = static_cast<uint16_t>(i);
		r1.tickSeq = static_cast<uint16_t>(i);
		c0.SendVrRigSnapshot(r0);
		c1.SendVrRigSnapshot(r1);
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	NetVrRigSnapshot out{};
	assert(c0.SampleRemoteRig(c1.LocalPlayerId(), nowMs, out));
	assert(c1.SampleRemoteRig(c0.LocalPlayerId(), nowMs, out));

	// Verify WeaponFireEvent relay (Client 0 -> Server Studio queue + Client 1, not echoed back to Client 0).
	assert(c0.SendWeaponFire(
		5u /* AK47 */, 1u,
		{ 10.2f, 20.5f, 16.2f }, { 1.0f, 0.0f, 0.0f },
		{ 18.0f, 20.5f, 16.2f }, true));

	bool gotServerFire = false;
	bool gotPeerFire = false;
	WeaponFireNotification srvFire{};
	WeaponFireNotification peerFire{};
	for(int i = 0; i < 40 && (!gotServerFire || !gotPeerFire); ++i){
		nowMs = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - t0).count());
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
		if(!gotServerFire && server.PopServerWeaponFireEvent(srvFire))
			gotServerFire = true;
		if(!gotPeerFire && c1.PopWeaponFireEvent(peerFire))
			gotPeerFire = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotServerFire);
	assert(gotPeerFire);
	assert(srvFire.shooterPlayerId == c0.LocalPlayerId());
	assert(srvFire.weaponType == 5u);
	assert(srvFire.hasImpact);
	assert(peerFire.shooterPlayerId == c0.LocalPlayerId());
	assert(peerFire.weaponType == 5u);
	assert(peerFire.hasImpact);
	WeaponFireNotification echoCheck{};
	assert(!c0.PopWeaponFireEvent(echoCheck));

	// Verify NetVehicleSnapshot appearance (colour1/2, extra0/1), lights/engine/damage flags,
	// clock-offset sync, smooth Hermite interpolation, and late-join visual parity over live ENet UDP.
	const uint16_t carId = server.ServerSpawnWorldEntity(
		NetEntityKind::Vehicle, 116u /* MI_POLICE */, { 15.0f, 22.0f, 15.0f },
		OwnershipTier::PromotedActive, 42u, 77u, 1, -1);
	assert(carId != kInvalidEntityId);
	NetVehicleSnapshot vs{};
	vs.entityId = carId;
	vs.modelId = 116u;
	vs.position = { 15.0f, 22.0f, 15.0f };
	vs.orientation = { 0.0f, 0.0f, 0.0f, 1.0f };
	vs.linearVel = { 10.0f, 0.0f, 0.0f };
	vs.steerAngle = 0.25f;
	vs.throttleBrake = 0.6f;
	vs.health = 1000u;
	vs.flags = NetVehicleSnapshot::PackFlags(7u /* MI_MALE01 / cop */, true, false, true, true);
	vs.damageMask = VEH_DMG_BONNET | VEH_DMG_BUMP_FRONT;
	assert(vs.DriverModelId() == 7u);
	assert(vs.SirenOn());
	assert(!vs.DriverDead());
	assert(vs.LightsOn());
	assert(vs.EngineOn());

	// Stream two timestamped snapshots 100 ms apart to verify live buffer interpolation.
	const uint32_t snapT0 = nowMs;
	server.ServerStreamWorldEntities(snapT0, {}, { vs });
	for(int i = 0; i < 20; ++i){
		nowMs = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - t0).count());
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	NetVehicleSnapshot vs2 = vs;
	vs2.position = { 16.0f, 22.0f, 15.0f };
	vs2.steerAngle = -0.25f;
	const uint32_t snapT1 = snapT0 + 100u;
	server.ServerStreamWorldEntities(snapT1, {}, { vs2 });

	bool gotCarSnap = false;
	NetVehicleSnapshot rxCar{};
	for(int i = 0; i < 40 && !gotCarSnap; ++i){
		nowMs = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - t0).count());
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
		if(c1.GetVehicleSnapshot(carId, rxCar) && rxCar.position.x > 15.5f)
			gotCarSnap = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotCarSnap);
	assert(rxCar.DriverModelId() == 7u);
	assert(rxCar.SirenOn());
	assert(!rxCar.DriverDead());
	assert(rxCar.LightsOn());
	assert(rxCar.EngineOn());
	assert(rxCar.damageMask == (VEH_DMG_BONNET | VEH_DMG_BUMP_FRONT));

	const ManagedNetEntity *cliEnt = c1.FindEntity(carId);
	assert(cliEnt != nullptr);
	assert(cliEnt->colour1 == 42u && cliEnt->colour2 == 77u);
	assert(cliEnt->extra0 == 1 && cliEnt->extra1 == -1);

	// Sample exact midpoint between snapT0 and snapT1 (target = snapT0 + 50 => render = snapT0 + 160 with delay 110).
	NetVehicleSnapshot interpCar{};
	assert(c1.SampleVehicleSnapshot(carId, snapT0 + 160u, interpCar, 110u));
	assert(std::fabs(interpCar.position.x - 15.5f) < 0.08f);
	assert(std::fabs(interpCar.steerAngle) < 0.05f);

	// Verify late-joining client with a skewed local clock (+45,000 ms server lead) syncs clock & receives colour/extras!
	NetClientSession cLate(m1, "LateJoiner", CreateEnetUdpTransport(), 0xCC01u);
	assert(cLate.Connect("127.0.0.1", boundPort));
	constexpr uint32_t kServerClockLeadMs = 45000u;
	uint32_t lateLocalMs = 0;
	for(int i = 0; i < 120 && cLate.GetState() != NetClientSession::State::Connected; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		cLate.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(cLate.GetState() == NetClientSession::State::Connected);
	assert(cLate.HasServerClockSync());
	const uint32_t estSrvMs = cLate.EstimatedServerTimeMs(lateLocalMs);
	const int64_t clockErrMs = static_cast<int64_t>(estSrvMs) - static_cast<int64_t>(kServerClockLeadMs + lateLocalMs);
	assert(std::llabs(clockErrMs) < 250);
	const ManagedNetEntity *lateEnt = cLate.FindEntity(carId);
	assert(lateEnt != nullptr);
	assert(lateEnt->colour1 == 42u && lateEnt->colour2 == 77u);
	assert(lateEnt->extra0 == 1 && lateEnt->extra1 == -1);

	// Milestone 2: verify EntityInteractionEvent, temporary promotion, NetPedAnimState replication,
	// and server-owned vehicle hijack + clean exit release over live ENet UDP.
	const uint16_t pedId = server.ServerSpawnWorldEntity(
		NetEntityKind::AmbientPed, 7u, { 12.0f, 20.0f, 15.0f }, OwnershipTier::CruiseOwned);
	assert(pedId != kInvalidEntityId);
	for(int i = 0; i < 30 && c1.FindEntity(pedId) == nullptr; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c0.Step(lateLocalMs);
		c1.Step(lateLocalMs);
		cLate.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(c1.FindEntity(pedId) != nullptr);

	assert(c1.SendEntityInteraction(pedId, EntityInteractionKind::MeleeHit, { 11.0f, 20.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, 25.0f));
	bool gotInteraction = false;
	EntityInteractionNotification rxInter{};
	for(int i = 0; i < 40 && !gotInteraction; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		if(server.PopServerEntityInteractionEvent(rxInter))
			gotInteraction = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotInteraction);
	assert(rxInter.entityId == pedId);
	assert(rxInter.instigatorPlayerId == c1.LocalPlayerId());
	assert(rxInter.kind == EntityInteractionKind::MeleeHit);
	assert(server.IsEntityTemporarilyPromoted(pedId, kServerClockLeadMs + lateLocalMs));

	// Stream NetPedAnimState::HitStagger + live anim stack and confirm cLate receives it via SampleAmbientPedSnapshot.
	NetAmbientPedSnapshot pedSnap{};
	pedSnap.entityId = pedId;
	pedSnap.modelId = 7u;
	pedSnap.position = { 12.5f, 20.0f, 15.0f };
	pedSnap.velocity = { 4.5f, 0.0f, 0.0f };
	pedSnap.headingRad = 1.2f;
	pedSnap.animState = static_cast<uint8_t>(NetPedAnimState::HitStagger);
	pedSnap.health = 75u;
	pedSnap.animGroup = 8u; // ASSOCGRP_GANG1
	pedSnap.animLayerCount = 2u;
	pedSnap.animLayers[0] = { 39u, 0.95f, 0.30f, 1.0f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_PARTIAL };
	pedSnap.animLayers[1] = { 1u,  0.65f, 0.50f, 1.15f, PED_ANIM_FLAG_RUNNING | PED_ANIM_FLAG_REPEAT };
	server.ServerStreamWorldEntities(kServerClockLeadMs + lateLocalMs, { pedSnap }, {});
	bool gotPedAnim = false;
	NetAmbientPedSnapshot rxPed{};
	for(int i = 0; i < 40 && !gotPedAnim; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		cLate.Step(lateLocalMs);
		if(cLate.SampleAmbientPedSnapshot(pedId, cLate.EstimatedServerTimeMs(lateLocalMs), rxPed))
			gotPedAnim = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotPedAnim);
	assert(rxPed.animState == static_cast<uint8_t>(NetPedAnimState::HitStagger));
	assert(rxPed.animGroup == 8u && rxPed.animLayerCount == 2u);
	assert(rxPed.animLayers[0].animId == 39u && rxPed.animLayers[0].IsPartial());
	assert(rxPed.animLayers[1].animId == 1u && rxPed.animLayers[1].IsRepeating());

	// Hijack server-owned carId from c1 -> ownership transfers from kServerWorldOwnerId to c1, then cleanly leaves.
	assert(c1.RequestVehicleSeat(carId, 0));
	for(int i = 0; i < 40 && c1.LocalVehicleId() != carId; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		cLate.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(c1.LocalVehicleId() == carId && c1.LocalVehicleSeat() == 0);
	const ManagedNetEntity *srvCarAfter = server.Ownership().Find(carId);
	assert(srvCarAfter != nullptr && srvCarAfter->ownerPlayerId == c1.LocalPlayerId());

	assert(c1.RequestLeaveVehicleSeat(carId));
	for(int i = 0; i < 40 && c1.LocalVehicleId() != kInvalidEntityId; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(c1.LocalVehicleId() == kInvalidEntityId && c1.LocalVehicleSeat() == 7);

	// Milestone 3: verify WorldEnvironmentSync (clock, weather, traffic light phase) + late-join delivery,
	// and WorldEffectEvent (Explosion & PropBreak) relay without echoing back to the instigator.
	NetWorldEnvironmentSnapshot env{};
	env.gameHour = 21;
	env.gameMinute = 45;
	env.msPerGameMinute = 1000;
	env.oldWeather = 2; // Rainy
	env.newWeather = 3; // Foggy
	env.forcedWeather = 2;
	env.SetWeatherInterp(0.5f);
	env.trafficLightPhaseMs = 9123u;
	server.ServerUpdateWorldEnvironment(env, kServerClockLeadMs + lateLocalMs);

	for(int i = 0; i < 40 && (!c0.HasWorldEnvironment() || !c1.HasWorldEnvironment()); ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c0.Step(lateLocalMs);
		c1.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(c0.HasWorldEnvironment() && c1.HasWorldEnvironment());
	assert(c1.WorldEnvironment().gameHour == 21 && c1.WorldEnvironment().gameMinute == 45);
	assert(c1.WorldEnvironment().oldWeather == 2 && c1.WorldEnvironment().newWeather == 3);
	assert(c1.WorldEnvironment().forcedWeather == 2);
	assert(std::fabs(c1.WorldEnvironment().WeatherInterp() - 0.5f) < 0.02f);
	assert(c1.WorldEnvironment().trafficLightPhaseMs == 9123u);

	// Fresh client joining after WorldEnvironmentSync must receive the current environment automatically on welcome.
	NetClientSession cEnvLate(m1, "EnvLateJoiner", CreateEnetUdpTransport(), 0xDD02u);
	assert(cEnvLate.Connect("127.0.0.1", boundPort));
	for(int i = 0; i < 120 && !cEnvLate.HasWorldEnvironment(); ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		cEnvLate.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(cEnvLate.GetState() == NetClientSession::State::Connected);
	assert(cEnvLate.HasWorldEnvironment());
	assert(cEnvLate.WorldEnvironment().gameHour == 21 && cEnvLate.WorldEnvironment().trafficLightPhaseMs == 9123u);

	// Verify WorldEffectEvent (PropBreak + Explosion) reaches server queue & peer c1, not echoed back to c0.
	assert(c0.SendWorldEffect(
		WorldEffectKind::PropBreak, 0u, 1226u /* lamppost */,
		{ 14.0f, 20.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, 8.5f));
	bool gotSrvFx = false, gotPeerFx = false;
	WorldEffectNotification srvFx{}, peerFx{};
	for(int i = 0; i < 40 && (!gotSrvFx || !gotPeerFx); ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c0.Step(lateLocalMs);
		c1.Step(lateLocalMs);
		if(!gotSrvFx && server.PopServerWorldEffectEvent(srvFx)) gotSrvFx = true;
		if(!gotPeerFx && c1.PopWorldEffectEvent(peerFx)) gotPeerFx = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotSrvFx && gotPeerFx);
	assert(srvFx.kind == WorldEffectKind::PropBreak && srvFx.modelId == 1226u && srvFx.instigatorPlayerId == c0.LocalPlayerId());
	assert(peerFx.kind == WorldEffectKind::PropBreak && peerFx.modelId == 1226u && peerFx.instigatorPlayerId == c0.LocalPlayerId());
	WorldEffectNotification echoFx{};
	assert(!c0.PopWorldEffectEvent(echoFx));

	// Verify PedSpeech broadcast reaches nearby client c1 (within 65 m), NPC retaliation damage hits c1,
	// and ServerNpcReclaimVehicle cleanly evicts c1 back to kServerWorldOwnerId with a curb-eject event.
	WorldEffectNotification pedTalk{};
	pedTalk.kind = WorldEffectKind::PedSpeech;
	pedTalk.subType = 119u; // SOUND_PED_CAR_JACKED
	pedTalk.modelId = pedId;
	pedTalk.position = { 10.0f, 18.0f, 15.0f };
	server.ServerBroadcastWorldEffect(pedTalk);
	bool gotSpeech = false;
	WorldEffectNotification recvSpeech{};
	for(int i = 0; i < 40 && !gotSpeech; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		if(c1.PopWorldEffectEvent(recvSpeech) && recvSpeech.kind == WorldEffectKind::PedSpeech)
			gotSpeech = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotSpeech && recvSpeech.subType == 119u && recvSpeech.modelId == pedId);

	// Re-hijack carId as c1, then have an angry NPC reclaim it -> c1 receives PopPendingEjectEvent.
	assert(c1.RequestVehicleSeat(carId, 0));
	for(int i = 0; i < 40 && c1.LocalVehicleId() != carId; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(c1.LocalVehicleId() == carId);
	assert(server.ServerNpcReclaimVehicle(carId, c1.LocalPlayerId()));
	bool gotNpcEject = false;
	SeatTransitionEvent npcEjectEv{};
	for(int i = 0; i < 40 && !gotNpcEject; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		if(c1.PopPendingEjectEvent(npcEjectEv))
			gotNpcEject = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotNpcEject && npcEjectEv.vehicleId == carId && npcEjectEv.ejectedPlayerId == c1.LocalPlayerId());
	assert(c1.LocalVehicleId() == kInvalidEntityId && c1.LocalVehicleSeat() == 7);
	const ManagedNetEntity *reclaimed = server.Ownership().Find(carId);
	assert(reclaimed != nullptr && reclaimed->ownerPlayerId == kServerWorldOwnerId &&
	       reclaimed->seatOccupants[0] == kInvalidPlayerId);

	// Verify ServerApplyNpcDamageToPlayer delivers DamageAppliedEvent from kServerWorldOwnerId.
	const size_t prevDmgCount = c1.ReceivedDamageEvents().size();
	assert(server.ServerApplyNpcDamageToPlayer(c1.LocalPlayerId(), 12u, kServerClockLeadMs + lateLocalMs));
	for(int i = 0; i < 40 && c1.ReceivedDamageEvents().size() == prevDmgCount; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(c1.ReceivedDamageEvents().size() > prevDmgCount);
	const DamageOutcome &npcDmg = c1.ReceivedDamageEvents().back();
	assert(npcDmg.shooterId == kServerWorldOwnerId && npcDmg.targetId == c1.LocalPlayerId() &&
	       npcDmg.damageApplied == 12u && !npcDmg.killed);

	// Verify server-rewind hitscan validation on WeaponFireEvent:
	// Stream a moving ambient ped at t0=(20, 20, 15) and t1=(24, 20, 15) 140 ms later.
	// Client c1 shoots toward t0=(20, 20, 15.62) with clientShotServerTimeMs = t0 -> server rewinds,
	// registers the sniper headshot, kills the ped authoritatively, and relays hitKind=WEAPON_HIT_PED!
	const uint16_t rewindPedId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 9u, { 20.0f, 20.0f, 15.0f });
	assert(rewindPedId != kInvalidEntityId);
	const uint32_t t0SrvMs = kServerClockLeadMs + lateLocalMs;
	NetAmbientPedSnapshot rwP0{};
	rwP0.entityId = rewindPedId;
	rwP0.modelId = 9u;
	rwP0.position = { 20.0f, 20.0f, 15.0f };
	rwP0.velocity = { 28.0f, 0.0f, 0.0f };
	rwP0.health = 100u;
	server.ServerStreamWorldEntities(t0SrvMs, { rwP0 }, {});
	lateLocalMs += 140u;
	const uint32_t t1SrvMs = kServerClockLeadMs + lateLocalMs;
	NetAmbientPedSnapshot rwP1 = rwP0;
	rwP1.position = { 24.0f, 20.0f, 15.0f }; // Moved 4 m away by current server time!
	server.ServerStreamWorldEntities(t1SrvMs, { rwP1 }, {});
	server.Step(t1SrvMs);

	// c1 aims directly at the rewound head position (20, 20, 15.62) from (20, 10, 15.62).
	assert(c1.SendWeaponFire(
		7u, 1u,
		{ 20.0f, 10.0f, 15.62f }, { 0.0f, 1.0f, 0.0f },
		{ 20.0f, 90.0f, 15.62f }, false,
		t0SrvMs, 777u, WEAPON_HIT_WORLD, kInvalidEntityId));

	bool gotRewoundFire = false;
	WeaponFireNotification rxFire{};
	for(int i = 0; i < 40 && !gotRewoundFire; ++i){
		lateLocalMs += 5u;
		server.Step(kServerClockLeadMs + lateLocalMs);
		c1.Step(lateLocalMs);
		cLate.Step(lateLocalMs);
		if(cLate.PopWeaponFireEvent(rxFire) && rxFire.hitEntityId == rewindPedId)
			gotRewoundFire = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(gotRewoundFire);
	assert(rxFire.hasImpact && rxFire.hitKind == WEAPON_HIT_PED && rxFire.hitEntityId == rewindPedId);
	assert(rxFire.spreadSeed == 777u && rxFire.shotSeq > 0u);
	const ManagedNetEntity *killedByRewind = server.Ownership().Find(rewindPedId);
	assert(killedByRewind != nullptr && killedByRewind->destroyed && killedByRewind->health == 0u);
	// Authoritative server-rewind hit MUST enqueue a server damage event for dedicated-server/Studio world sync.
	bool gotServerRewindDmg = false;
	WorldEntityDamageEvent srvDmg{};
	while(server.PopServerEntityDamageEvent(srvDmg)){
		if(srvDmg.entityId == rewindPedId && srvDmg.destroyed && srvDmg.remainingHealth == 0u &&
		   srvDmg.attackerPlayerId == c1.LocalPlayerId()){
			gotServerRewindDmg = true;
			break;
		}
	}
	assert(gotServerRewindDmg);

	// Verify per-client AOI relevancy (StandaloneHeadset vs DesktopPcvr) + dynamic enter/exit spawn/despawn
	// + automatic 35 m proximity check + VehicleRam impulse relay over live ENet UDP!
	{
		SessionManifest mQuest = m1;
		mQuest.hostTier = HostTier::StandaloneHeadset;
		NetClientSession cQuest(mQuest, "QuestAoi", CreateEnetUdpTransport(), 0xEE01u);
		assert(cQuest.Connect("127.0.0.1", boundPort));
		for(int i = 0; i < 120 && cQuest.GetState() != NetClientSession::State::Connected; ++i){
			lateLocalMs += 5u;
			server.Step(kServerClockLeadMs + lateLocalMs);
			cQuest.Step(lateLocalMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		assert(cQuest.GetState() == NetClientSession::State::Connected);

		// Place c1 (PCVR) and cQuest (StandaloneHeadset) both at (0, 0, 15).
		NetVrRigSnapshot rigOrigin{};
		rigOrigin.rootPos = { 0.0f, 0.0f, 15.0f };
		rigOrigin.tickSeq = 100u;
		assert(c1.SendVrRigSnapshot(rigOrigin));
		assert(cQuest.SendVrRigSnapshot(rigOrigin));
		for(int i = 0; i < 30; ++i){
			lateLocalMs += 10u;
			server.Step(kServerClockLeadMs + lateLocalMs);
			c1.Step(lateLocalMs);
			cQuest.Step(lateLocalMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}

		// Spawn 3 ambient peds: near (20 m), mid-far (180 m: PCVR-only), and ultra-far (400 m: culled for both).
		const uint16_t aoiNearId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 9u, { 20.0f, 0.0f, 15.0f });
		const uint16_t aoiMidId  = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 9u, { 180.0f, 0.0f, 15.0f });
		const uint16_t aoiFarId  = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 9u, { 400.0f, 0.0f, 15.0f });
		assert(server.IsEntityNearAnyPlayer({ 20.0f, 0.0f, 15.0f }, 35.0f));
		assert(!server.IsEntityNearAnyPlayer({ 180.0f, 0.0f, 15.0f }, 35.0f));

		for(int i = 0; i < 30; ++i){
			lateLocalMs += 10u;
			server.Step(kServerClockLeadMs + lateLocalMs);
			c1.Step(lateLocalMs);
			cQuest.Step(lateLocalMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(c1.FindEntity(aoiNearId) != nullptr);
		assert(c1.FindEntity(aoiMidId) != nullptr);
		assert(c1.FindEntity(aoiFarId) == nullptr);
		assert(cQuest.FindEntity(aoiNearId) != nullptr);
		assert(cQuest.FindEntity(aoiMidId) == nullptr); // Outside Standalone 150 m far radius
		assert(cQuest.FindEntity(aoiFarId) == nullptr);

		// Walk Quest client closer to (100, 0, 15) -> aoiMidId (distance 80 m) dynamically enters Quest AOI!
		rigOrigin.rootPos = { 100.0f, 0.0f, 15.0f };
		rigOrigin.tickSeq = 101u;
		assert(cQuest.SendVrRigSnapshot(rigOrigin));
		for(int i = 0; i < 45 && cQuest.FindEntity(aoiMidId) == nullptr; ++i){
			lateLocalMs += 15u;
			server.Step(kServerClockLeadMs + lateLocalMs);
			cQuest.Step(lateLocalMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(cQuest.FindEntity(aoiMidId) != nullptr);

		// Walk Quest client away to (-100, 0, 15) (distance 280 m > 175 m hysteresis) -> dynamically despawns!
		rigOrigin.rootPos = { -100.0f, 0.0f, 15.0f };
		rigOrigin.tickSeq = 102u;
		assert(cQuest.SendVrRigSnapshot(rigOrigin));
		for(int i = 0; i < 45 && cQuest.FindEntity(aoiMidId) != nullptr; ++i){
			lateLocalMs += 15u;
			server.Step(kServerClockLeadMs + lateLocalMs);
			cQuest.Step(lateLocalMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(cQuest.FindEntity(aoiMidId) == nullptr);
		assert(server.GetPlayerAoiEntityCount(cQuest.LocalPlayerId()) < server.GetPlayerAoiEntityCount(c1.LocalPlayerId()));

		// Verify VehicleRam impulse forwards from cQuest to c1's owned car.
		assert(c1.RequestVehicleSeat(carId, 0));
		for(int i = 0; i < 30 && c1.LocalVehicleId() != carId; ++i){
			lateLocalMs += 5u;
			server.Step(kServerClockLeadMs + lateLocalMs);
			c1.Step(lateLocalMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(cQuest.SendEntityInteraction(carId, EntityInteractionKind::VehicleRam, { 8.0f, 10.0f, 15.0f }, { 1.0f, 0.0f, 0.0f }, 12.0f));
		bool gotRam = false;
		EntityInteractionNotification ramEv{};
		for(int i = 0; i < 40 && !gotRam; ++i){
			lateLocalMs += 5u;
			server.Step(kServerClockLeadMs + lateLocalMs);
			c1.Step(lateLocalMs);
			cQuest.Step(lateLocalMs);
			if(c1.PopEntityInteractionEvent(ramEv) && ramEv.kind == EntityInteractionKind::VehicleRam && ramEv.entityId == carId)
				gotRam = true;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(gotRam && std::fabs(ramEv.intensity - 12.0f) < 0.05f);
		cQuest.Disconnect();
	}

	std::printf("  live ENet UDP 127.0.0.1:%u Milestones 1+2+3 + ServerRewind + AOI/VehicleRam PASS\n",
		static_cast<unsigned>(boundPort));
}

} // namespace

int main()
{
	std::printf("Running test-net-coordinator-loopback...\n");
	TestFourClientLoopbackWithLossLatencyAndBandwidthBudget();
	TestLiveEnetUdpLoopback();
	std::printf("test-net-coordinator-loopback PASS\n");
	return 0;
}
