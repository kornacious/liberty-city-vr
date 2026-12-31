#include "NetCoordinator.h"
#include "NetDistributedWorld.h"
#include "NetMatchRules.h"
#include "NetRoomBroker.h"
#include "NetServerFavorites.h"
#include "NetSoloArcade.h"
#include "NetSpawnResolver.h"
#include "NetStudioConfig.h"
#include "NetVoiceSpatializer.h"
#include "NetWantedEscalation.h"
#include "WorldSession.h"
#include "PlayerAvatarCatalog.h"
#include "client/FlatVrRigInput.h"
#include "client/NetClientTransition.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace lcvr::net;

namespace {

void TestReplicaRangeAndUnbuiltSpotGuard()
{
	// 160 m build / 200 m drop hysteresis prevents boundary thrashing.
	assert(ReplicaInRange(false, 159.0f, 0.0f));
	assert(!ReplicaInRange(false, 165.0f, 0.0f));
	assert(ReplicaInRange(true, 185.0f, 0.0f));   // Still held inside 200 m hysteresis band
	assert(!ReplicaInRange(true, 205.0f, 0.0f));  // Dropped past 200 m

	assert(UnbuiltWorthNoting(true, 290.0f, 0.0f));
	assert(!UnbuiltWorthNoting(true, 310.0f, 0.0f));
	assert(UnbuiltWorthNoting(false, 140.0f, 0.0f));
	assert(!UnbuiltWorthNoting(false, 160.0f, 0.0f));

	const Vec3 unbuiltCars[1] = { { 100.0f, 200.0f, 15.0f } };
	const Vec3 unbuiltPeds[1] = { { 50.0f, 60.0f, 15.0f } };
	assert(SpotTakenByUnbuilt({ 102.0f, 200.0f, 15.0f }, 1.5f, true, false, unbuiltCars, 1, unbuiltPeds, 1));
	assert(!SpotTakenByUnbuilt({ 110.0f, 200.0f, 15.0f }, 1.5f, true, false, unbuiltCars, 1, unbuiltPeds, 1));
	assert(SpotTakenByUnbuilt({ 51.0f, 60.0f, 15.0f }, 0.8f, false, true, unbuiltCars, 1, unbuiltPeds, 1));
	assert(!SpotTakenByUnbuilt({ 55.0f, 60.0f, 15.0f }, 0.8f, false, true, unbuiltCars, 1, unbuiltPeds, 1));
	std::printf("  [PASS] Replica 160m/200m hysteresis & unbuilt-spot collision guard\n");
}

void TestAmbientCreditScheduler()
{
	std::vector<Vec3> peers = { { 0.0f, 0.0f, 15.0f } };
	std::vector<AmbientStreamCandidate> rows(12);
	for(size_t i = 0; i < rows.size(); ++i){
		rows[i].entityId = static_cast<uint16_t>(100 + i);
		rows[i].position = { static_cast<float>(20 + i * 25), 0.0f, 15.0f };
		rows[i].neverSent = false;
	}
	rows[11].urgentStateChanged = true; // Far row with siren/death change must jump to front!

	auto b0 = PickAmbientStreamBatch(rows, peers, 4);
	assert(b0.size() == 4u);
	assert(b0[0] == 11u); // Urgent row goes first

	// Over 12 ticks every single row must get turns (no starvation of far entities!).
	std::vector<int> sentCounts(rows.size(), 0);
	for(int tick = 0; tick < 12; ++tick){
		auto batch = PickAmbientStreamBatch(rows, peers, 4);
		for(size_t idx : batch)
			++sentCounts[idx];
	}
	for(size_t i = 0; i < rows.size(); ++i)
		assert(sentCounts[i] >= 1);
	assert(sentCounts[0] > sentCounts[10]); // Close entities still stream much more frequently than far ones!
	std::printf("  [PASS] Credit-based round-robin ambient stream scheduler\n");
}

void TestAdoptionStatusAndCopHandoverPolicies()
{
	std::vector<AdoptPeerCandidate> peers = {
		{ 1, { 100.0f, 0.0f, 15.0f }, true },
		{ 2, { 40.0f, 0.0f, 15.0f }, true },
		{ 3, { 300.0f, 0.0f, 15.0f }, true }
	};
	assert(SelectBestAdopter({ 30.0f, 0.0f, 15.0f }, 0, peers) == 2u);
	assert(SelectBestAdopter({ 600.0f, 0.0f, 15.0f }, 0, peers) == kInvalidPlayerId);

	assert(PlanPedAdoption(true, true, false, AmbientPedKind::Civilian, false) == AdoptPlan::Convert);
	assert(PlanPedAdoption(true, true, true, AmbientPedKind::Civilian, false) == AdoptPlan::Release);
	assert(PlanPedAdoption(true, true, false, AmbientPedKind::Cop, true) == AdoptPlan::RebuildAsCop);
	assert(PlanPedAdoption(true, true, false, AmbientPedKind::Cop, false) == AdoptPlan::Release);

	assert(PlanCarAdoption(true, true, false, false) == AdoptPlan::Convert);
	assert(PlanCarAdoption(true, true, false, true) == AdoptPlan::KeepForClaim);
	assert(PlanCarAdoption(true, true, true, false) == AdoptPlan::Release);

	// Vehicle status & AI suppression rules (never STATUS_SIMPLE!).
	assert(StatusAfterSeating(kVehStatusAbandoned, true) == kVehStatusPhysics);
	assert(StatusAfterSeating(kVehStatusAbandoned, false) == kVehStatusAbandoned);
	assert(StatusAfterSeating(kVehStatusWrecked, true) == kVehStatusWrecked);
	assert(!CarAiMayRun(kVehStatusPhysics, true, false));
	assert(CarAiMayRun(kVehStatusPhysics, true, true));
	assert(CarAiMayRun(kVehStatusPhysics, false, false));

	// Scripted in-game cutscene / garage autopilot preservation vs. hijacked ambient cruise clearing:
	// - Cipriani's Chauffeur & garage exits (TEMPACT_GOFORWARD, MISSION_GOTOCOORDS, STATUS_PLAYER_DISABLED,
	//   or widescreen/player-control-disabled sequences) must preserve native AutoPilot.
	constexpr uint8_t kMissionGotoCoords = 8u;
	constexpr uint8_t kTempActGoForward = 8u;
	assert(ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPhysics, kCarMissionNone, kTempActGoForward, true, true, true));
	assert(ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPhysics, kMissionGotoCoords, kTempActionNone, true, true, true));
	assert(ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPlayerDisabled, kCarMissionNone, kTempActionNone, true, true, true));
	assert(ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPhysics, kCarMissionNone, kTempActGoForward, false, true, false));
	assert(ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPhysics, kMissionGotoCoords, kTempActionNone, true, false, false));
	// - Normal gameplay hijacking an ambient cruising car or exiting a parked session car
	//   must still clear leftover ambient AI cruise so it never drives off driverless.
	assert(!ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPlayer, kCarMissionCruise, kTempActionNone, false, false, false));
	assert(!ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPhysics, kCarMissionCruise, kTempActionNone, false, false, false));
	assert(!ShouldPreserveLocalScriptedAutopilot(
		kVehStatusPhysics, kCarMissionNone, kTempActionNone, false, false, false));

	// Cop handover: peer wanted within 30 m & host unwanted -> hand over to peer; respects 10 s cooldown.
	std::vector<CopHandoverPeer> copPeers = {
		{ 1, { 10.0f, 0.0f, 15.0f }, 3u, true },
		{ 2, { 5.0f, 0.0f, 15.0f }, 0u, true }
	};
	assert(DecideCopHandoverTarget({ 0.0f, 0.0f, 15.0f }, 0, 0, { 0.0f, 0.0f, 15.0f }, copPeers, 0, 5000u) == 1u);
	assert(DecideCopHandoverTarget({ 0.0f, 0.0f, 15.0f }, 0, 0, { 0.0f, 0.0f, 15.0f }, copPeers, 4000u, 8000u) == kInvalidPlayerId);
	// If host is ALSO wanted and closer, do NOT hand away the host's pursuing cop!
	assert(DecideCopHandoverTarget({ 0.0f, 0.0f, 15.0f }, 0, 2, { 5.0f, 0.0f, 15.0f }, copPeers, 0, 15000u) == kInvalidPlayerId);

	// Police counter room for wanted player on a busy street full of peers' traffic replicas.
	assert(CopsTheGateSees(2, 3) == 5);
	const auto room = ComputeTrafficRoomForPolice(8, 1, 10, 2, 4, 3, 2, 6, 20000u, 5000u);
	assert(room.Any() && room.randomDelta == 8 && room.lawDelta == 1 && room.capDelta == 9);

	std::printf("  [PASS] Adoption, vehicle STATUS_PHYSICS, cop handover & counter room policies\n");
}

void TestPlanWantedAndSharedDeadlockPrevention()
{
	// 1. PerPlayer lone player: PlanWanted NEVER writes while engine climbs naturally (preserves chaos!).
	{
		WantedPlanInput in{};
		in.policy = WantedPolicy::PerPlayer;
		in.engineStars = 2;
		in.lastAppliedStars = 1;
		in.ownEarnedStars = 1;
		const auto out = PlanWanted(in);
		assert(!out.shouldWriteEngine && out.targetStars == 2 && out.newOwnEarnedStars == 2 && !out.isBorrowed);
	}
	// 2. PerPlayer shared car: passenger gets driver's 4*, and adopted stars become passenger's own on exit.
	{
		WantedPlanInput in{};
		in.policy = WantedPolicy::PerPlayer;
		in.engineStars = 0;
		in.lastAppliedStars = 0;
		in.ownEarnedStars = 0;
		in.vehicleCoOccupantMaxStars = 4;
		const auto out = PlanWanted(in);
		assert(out.shouldWriteEngine && out.targetStars == 4 && out.newOwnEarnedStars == 4);
	}
	// 3. SharedCoop anti-deadlock trace:
	//    A earns 4 -> B borrows 4 (isBorrowed=true) -> A dies -> A reports 0 -> B drops to 0!
	{
		WantedPlanInput bIn{};
		bIn.policy = WantedPolicy::SharedCoop;
		bIn.engineStars = 0;
		bIn.lastAppliedStars = 0;
		bIn.ownEarnedStars = 0;
		bIn.sessionNonBorrowedMaxStars = 4; // From A
		const auto b1 = PlanWanted(bIn);
		assert(b1.shouldWriteEngine && b1.targetStars == 4 && b1.newOwnEarnedStars == 0 && b1.isBorrowed);

		// Now A died -> non-borrowed floor drops to 0 -> B clears!
		bIn.engineStars = 4;
		bIn.lastAppliedStars = b1.newAppliedStars;
		bIn.ownEarnedStars = b1.newOwnEarnedStars;
		bIn.sessionNonBorrowedMaxStars = 0;
		const auto b2 = PlanWanted(bIn);
		assert(b2.shouldWriteEngine && b2.targetStars == 0 && !b2.isBorrowed);
	}
	// 4. WantedPeerHold: Pay'n'Spray clears to 0 while car-mate's stale snapshot still reports 4 -> held at 0!
	{
		WantedPeerHold hold{};
		HoldWantedPeer(hold, 4u, 0u, 10000u);
		assert(CountedWantedLevel(hold, 4u, 10500u) == 0u); // Stale 4 capped to 0
		assert(CountedWantedLevel(hold, 0u, 10600u) == 0u); // Peer caught up -> hold released
		assert(!hold.active);

		// If peer never drops after 3 s, hold expires so real stars re-apply.
		HoldWantedPeer(hold, 4u, 0u, 20000u);
		assert(CountedWantedLevel(hold, 4u, 23500u) == 4u);
		assert(!hold.active);
	}
	std::printf("  [PASS] PlanWanted (PerPlayer, SharedCoop anti-deadlock, 3s Pay'n'Spray hold)\n");
}

void TestThreeClientV3DistributedLoopback()
{
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 18, 3, 0, 0x9090u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::LibertyCity;
	cfg.manifest.traffic = TrafficDensityMode::Normal;
	cfg.manifest.wanted = WantedPolicy::PerPlayer;
	cfg.manifest.maxWantedStars = 6;
	cfg.manifest.highStarEvasionDecay = false;
	cfg.manifest.allowCheats = true;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x5555u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	SessionManifest m = cfg.manifest;
	m.hostTier = HostTier::DesktopPcvr;
	NetClientSession c0(m, "AliceVR", std::make_unique<LoopbackSimTransport>(hub), 0x1111u);
	NetClientSession c1(m, "BobFlat", std::make_unique<LoopbackSimTransport>(hub), 0x2222u);
	NetClientSession c2(m, "CarolStaunton", std::make_unique<LoopbackSimTransport>(hub), 0x3333u);

	assert(c0.Connect("127.0.0.1", server.BoundPort()));
	assert(c1.Connect("127.0.0.1", server.BoundPort()));
	assert(c2.Connect("127.0.0.1", server.BoundPort()));

	uint32_t nowMs = 0;
	auto pump = [&](int ticks) {
		for(int t = 0; t < ticks; ++t){
			nowMs += 33;
			server.Step(nowMs);
			c0.Step(nowMs);
			c1.Step(nowMs);
			c2.Step(nowMs);
		}
	};
	pump(20);
	assert(c0.GetState() == NetClientSession::State::Connected);
	assert(c1.GetState() == NetClientSession::State::Connected);
	assert(c2.GetState() == NetClientSession::State::Connected);

	// Alice & Bob in Portland (25 m apart); Carol far away in Staunton (~850 m away).
	NetVrRigSnapshot r0{}, r1{}, r2{};
	r0.rootPos = { 900.0f, -430.0f, 15.0f };
	r1.rootPos = { 925.0f, -430.0f, 15.0f };
	r2.rootPos = { 100.0f, -950.0f, 26.0f };
	c0.SendVrRigSnapshot(r0);
	c1.SendVrRigSnapshot(r1);
	c2.SendVrRigSnapshot(r2);
	pump(10);

	// 1. Alice spawns an ambient cop (pedType=1) and police car via tempId -> server assigns netIds.
	assert(c0.ClaimLocalAmbientEntity(1001u, NetEntityKind::AmbientPed, kModelCop, { 912.0f, -430.0f, 15.0f }, 1u));
	assert(c0.ClaimLocalAmbientEntity(1002u, NetEntityKind::Vehicle, kModelPolice, { 915.0f, -430.0f, 15.0f }, 0u, 0u, 1u, -1, -1));
	pump(10);

	EntityAssignNetIdEvent aCop{}, aCar{};
	assert(c0.PopAssignedEntityNetId(aCop) && aCop.tempId == 1001u);
	assert(c0.PopAssignedEntityNetId(aCar) && aCar.tempId == 1002u);
	assert(c0.FindEntity(aCop.entityId) != nullptr && c0.FindEntity(aCop.entityId)->ownerPlayerId == c0.LocalPlayerId());
	assert(c0.FindEntity(aCar.entityId) != nullptr && c0.FindEntity(aCar.entityId)->ownerPlayerId == c0.LocalPlayerId());
	assert(c1.FindEntity(aCop.entityId) != nullptr);
	assert(c1.FindEntity(aCar.entityId) != nullptr);
	// Pump past AOI sync ticks (250ms+): owner c0 must never be AOI-despawned, while distant c2 (850m) stays clean.
	pump(15);
	assert(c0.FindEntity(aCop.entityId) != nullptr);
	assert(c0.FindEntity(aCar.entityId) != nullptr);
	assert(c2.FindEntity(aCop.entityId) == nullptr);
	assert(c2.FindEntity(aCar.entityId) == nullptr);

	// 2. Cop handover from Alice to wanted Bob.
	assert(c0.SendCopHandover(aCop.entityId, aCar.entityId, c1.LocalPlayerId()));
	pump(10);
	EntityAdoptEvent ad1{}, ad2{};
	assert(c1.PopEntityAdoptEvent(ad1) && ad1.pursuitHandover && ad1.newOwnerPlayerId == c1.LocalPlayerId());
	assert(c1.PopEntityAdoptEvent(ad2) && ad2.pursuitHandover && ad2.newOwnerPlayerId == c1.LocalPlayerId());

	// 3. Speech, Respray, PickupTaken, and owner-authoritative PlayerHealthSync (with invulnerable flag!).
	assert(c1.SendPedSpeech(aCop.entityId, 123u));
	assert(c1.SendRespray(aCar.entityId, 6u, 6u));
	assert(c1.SendPickupTaken(SharedPickupKind::PoliceBribe, { 925.0f, -430.0f, 15.0f }));
	assert(c0.SendPlayerHealthSync(100u, 50u, true, true, 0xFFFFu));
	pump(10);

	PedSpeechNotification sp{};
	assert(c0.PopPedSpeechEvent(sp) && sp.entityId == aCop.entityId && sp.soundId == 123u);
	ResprayNotification rs{};
	assert(c0.PopResprayEvent(rs) && rs.vehicleId == aCar.entityId && rs.colour1 == 6u);
	PickupTakenNotification pk{};
	assert(c0.PopPickupTakenEvent(pk) && pk.kind == SharedPickupKind::PoliceBribe);
	PlayerHealthNotification ph{};
	assert(c1.PopPlayerHealthEvent(ph) && ph.playerId == c0.LocalPlayerId() && ph.invulnerable);

	// 4. Bob disconnects -> his Portland cop & cruiser seamlessly adopt to nearby Alice (NOT Carol in Staunton!).
	c1.Disconnect();
	pump(10);
	bool aliceAdoptedCop = false, aliceAdoptedCar = false;
	EntityAdoptEvent ad{};
	while(c0.PopEntityAdoptEvent(ad)){
		if(ad.entityId == aCop.entityId && ad.newOwnerPlayerId == c0.LocalPlayerId()) aliceAdoptedCop = true;
		if(ad.entityId == aCar.entityId && ad.newOwnerPlayerId == c0.LocalPlayerId()) aliceAdoptedCar = true;
	}
	assert(aliceAdoptedCop && aliceAdoptedCar);

	// 5. Flatscreen simulated VR rig math check (retained from V2).
	FlatVrInputState fi{};
	fi.bodyYawRad = 0.0f;
	fi.lookYawRad = 0.25f;
	fi.lookPitchRad = 0.15f;
	fi.aiming = true;
	fi.handMode = FlatHandMode::DualWield;
	fi.activeWeaponType = 3;
	const FlatSimulatedRigPose simRig = BuildFlatSimulatedRigPose(fi);
	assert(simRig.leftHand.weaponType == 3 && simRig.rightHand.weaponType == 3);

	std::printf("  [PASS] 3-client V3 distributed loopback (tempClaim, copHandover, speech/respray/health, disconnect adopt)\n");
}

void TestV3Phase4CustodianCombatAndLocoSync()
{
	// 1. LocoWeight[5] + locoPhase wire round-trip & circular phase interpolation.
	NetVrRigSnapshot r0{};
	r0.playerId = 1;
	r0.rootPos = { 900.0f, -420.0f, 15.0f };
	r0.locoWeight = { 40u, 215u, 0u, 0u, 0u };
	r0.locoPhase = 240u;
	r0.SetWantedAndFlags(3u, false, true);

	ByteWriter w(128);
	r0.Encode(w);
	assert(w.Size() == kVrRigSnapshotWireBytes);
	ByteReader r(w.Buffer().data(), w.Buffer().size());
	NetVrRigSnapshot rDec{};
	assert(rDec.Decode(r));
	assert(rDec.locoWeight == r0.locoWeight);
	assert(rDec.locoPhase == 240u);
	assert(rDec.WantedStars() == 3u && !rDec.WantedBorrowed() && rDec.Invulnerable());

	// 2. Driver -> Custodian -> VehicleSettled & Invulnerable cheat protection over loopback.
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 12, 2, 0, 0x51A4u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
	cfg.manifest.arena = ArenaMapId::LibertyCity;
	cfg.manifest.traffic = TrafficDensityMode::Normal;
	cfg.manifest.wanted = WantedPolicy::PerPlayer;
	cfg.manifest.allowCheats = true;
	cfg.port = 23331;
	cfg.deterministicCryptoSeed = 0x51A4ULL;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	SessionManifest cm = cfg.manifest;
	cm.hostTier = HostTier::DesktopPcvr;
	NetClientSession c0(cm, "Driver", std::make_unique<LoopbackSimTransport>(hub), 0x5201ULL);
	NetClientSession c1(cm, "Observer", std::make_unique<LoopbackSimTransport>(hub), 0x5202ULL);
	assert(c0.Connect("127.0.0.1", server.BoundPort()));
	assert(c1.Connect("127.0.0.1", server.BoundPort()));

	uint32_t t = 1000;
	auto pump = [&](int steps) {
		for(int i = 0; i < steps; ++i){
			t += 20;
			server.Step(t);
			c0.Step(t);
			c1.Step(t);
		}
	};
	pump(15);
	assert(c0.GetState() == NetClientSession::State::Connected);
	assert(c1.GetState() == NetClientSession::State::Connected);

	// Place both players nearby; c1 turns on godmode/invulnerability cheat.
	NetVrRigSnapshot s0{}, s1{};
	s0.rootPos = { 900.0f, -420.0f, 15.0f };
	s1.rootPos = { 906.0f, -420.0f, 15.0f };
	s1.SetWantedAndFlags(0u, false, true);
	c0.SendVrRigSnapshot(s0);
	c1.SendVrRigSnapshot(s1);
	pump(5);

	// c0 fires a lethal headshot DamageClaim at invulnerable c1 -> must be rejected cleanly!
	DamageClaim dc{};
	dc.targetPlayerId = c1.LocalPlayerId();
	dc.clientShotServerTimeMs = t;
	dc.rayOrigin = { 900.0f, -420.0f, 15.64f };
	dc.rayDir = { 1.0f, 0.0f, 0.0f };
	dc.maxRangeMeters = 50.0f;
	dc.weaponType = 2;
	dc.baseDamage = 100;
	c0.SendDamageClaim(dc);
	pump(5);
	assert(c1.ReceivedDamageEvents().empty());

	// c0 claims an ambient car, boards seat 0 (CarPromoted), then exits (VehicleCustody -> VehicleSettled).
	assert(c0.ClaimLocalAmbientEntity(7001u, NetEntityKind::Vehicle, 110u, { 902.0f, -420.0f, 15.0f }, 0u, 3u, 5u));
	pump(5);
	EntityAssignNetIdEvent aCar{};
	assert(c0.PopAssignedEntityNetId(aCar));
	assert(c0.RequestVehicleSeat(aCar.entityId, 0));
	pump(5);
	CarPromotedEvent promo{};
	assert(c1.PopCarPromotedEvent(promo) && promo.vehicleId == aCar.entityId && promo.driverPlayerId == c0.LocalPlayerId());

	assert(c0.RequestLeaveVehicleSeat(aCar.entityId));
	pump(5);
	VehicleCustodyEvent custStart{};
	assert(c0.PopVehicleCustodyEvent(custStart) && custStart.vehicleId == aCar.entityId &&
	       custStart.custodianPlayerId == c0.LocalPlayerId());

	// Custodian streams rolling vehicle snapshot -> accepted and relayed to c1!
	NetVehicleSnapshot vs{};
	vs.entityId = aCar.entityId;
	vs.leaseEpoch = custStart.leaseEpoch;
	vs.modelId = 110u;
	vs.position = { 904.5f, -420.0f, 15.0f };
	vs.flags = NetVehicleSnapshot::PackFlags(0u, false, false, true, true, true, true);
	assert(c0.SendVehicleSnapshot(vs));
	pump(4);
	NetVehicleSnapshot rxVs{};
	assert(c1.GetVehicleSnapshot(aCar.entityId, rxVs) && std::fabs(rxVs.position.x - 904.5f) < 0.05f && rxVs.HornOn());

	// Car settles -> custodian sends VehicleSettled -> custody cleared on all clients!
	assert(c0.SendVehicleSettled(aCar.entityId));
	pump(5);
	VehicleCustodyEvent custEnd{};
	assert(c1.PopVehicleCustodyEvent(custEnd));
	// Drain initial start event on c1 if present before end event.
	if(custEnd.custodianPlayerId == c0.LocalPlayerId())
		assert(c1.PopVehicleCustodyEvent(custEnd));
	assert(custEnd.vehicleId == aCar.entityId && custEnd.custodianPlayerId == kInvalidPlayerId);

	std::printf("  [PASS] V3-4 custodian settle, CarPromoted, invulnerable cheat guard, and locoWeight/locoPhase\n");
}

void TestV3Phase5PoliceWantedResprayBribeAndHeli()
{
	// 1. PlanWanted: PerPlayer shared-car adoption, SharedCoop borrow + 3s peer hold, Disabled.
	{
		WantedPlanInput in{};
		in.policy = WantedPolicy::PerPlayer;
		in.engineStars = 0;
		in.lastAppliedStars = 0;
		in.ownEarnedStars = 0;
		in.maxWantedStars = 4;
		in.vehicleCoOccupantMaxStars = 5;
		const WantedPlanOutput out = PlanWanted(in);
		assert(out.targetStars == 4 && out.shouldWriteEngine && out.newOwnEarnedStars == 4 && !out.isBorrowed);
	}
	{
		// SharedCoop: player clears stars at Pay'n'Spray -> 3s peer hold blocks stale 4-star snapshot!
		WantedPeerHold hold{};
		HoldWantedPeer(hold, 4u, 0u, 1000u);
		assert(CountedWantedLevel(hold, 4u, 1200u) == 0u);
		assert(CountedWantedLevel(hold, 4u, 3999u) == 0u);
		// Once peer drops below 4 (they received respray too) or 3s passes, hold releases cleanly.
		assert(CountedWantedLevel(hold, 0u, 1500u) == 0u && !hold.active);
	}
	{
		// Nearest GTA III police station selection across Portland / Staunton / Shoreside.
		const Vec3 pStation = GetNearestPoliceStationSpawn({ 900.0f, -450.0f, 15.0f });
		const Vec3 sStation = GetNearestPoliceStationSpawn({ 150.0f, -950.0f, 26.0f });
		const Vec3 vStation = GetNearestPoliceStationSpawn({ -1100.0f, -100.0f, 58.0f });
		assert(pStation.x > 1000.0f);
		assert(sStation.x > 200.0f && sStation.x < 500.0f);
		assert(vStation.x < -1000.0f);
	}

	// 2. Loopback test: ResprayEvent + PickupTaken(Bribe) + Native CHeli::pHelis[0..1] relay.
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 2, 0, 0x6100u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::LibertyCity;
	cfg.manifest.wanted = WantedPolicy::SharedCoop;
	cfg.manifest.maxWantedStars = 6;
	cfg.manifest.highStarEvasionDecay = false;
	cfg.port = 23332;
	cfg.deterministicCryptoSeed = 0x6100ULL;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	SessionManifest cm = cfg.manifest;
	cm.hostTier = HostTier::DesktopPcvr;
	NetClientSession c0(cm, "WantedDriver", std::make_unique<LoopbackSimTransport>(hub), 0x6201ULL);
	NetClientSession c1(cm, "CoopPartner", std::make_unique<LoopbackSimTransport>(hub), 0x6202ULL);
	assert(c0.Connect("127.0.0.1", server.BoundPort()));
	assert(c1.Connect("127.0.0.1", server.BoundPort()));

	uint32_t t = 1000;
	auto pump = [&](int steps) {
		for(int i = 0; i < steps; ++i){
			t += 20;
			server.Step(t);
			c0.Step(t);
			c1.Step(t);
		}
	};
	pump(15);
	assert(c0.GetState() == NetClientSession::State::Connected);
	assert(c1.GetState() == NetClientSession::State::Connected);

	// Claim car, damage it, then respray -> health restores to 1000 & colour syncs to partner.
	assert(c0.ClaimLocalAmbientEntity(8001u, NetEntityKind::Vehicle, 110u, { 925.0f, -355.0f, 15.0f }, 0u, 1u, 1u));
	pump(5);
	EntityAssignNetIdEvent aCar{};
	assert(c0.PopAssignedEntityNetId(aCar));
	assert(c0.SendWorldEntityDamage(aCar.entityId, 400u, 2u));
	pump(4);
	assert(c0.SendRespray(aCar.entityId, 14u, 22u));
	pump(5);
	ResprayNotification rEv{};
	assert(c1.PopResprayEvent(rEv) && rEv.vehicleId == aCar.entityId && rEv.colour1 == 14u && rEv.colour2 == 22u);
	const ManagedNetEntity *srvCar = server.Ownership().Find(aCar.entityId);
	assert(srvCar != nullptr && srvCar->health == 1000u && srvCar->colour1 == 14u && srvCar->colour2 == 22u);

	// Police Bribe pickup relay.
	assert(c0.SendPickupTaken(SharedPickupKind::PoliceBribe, { 910.0f, -400.0f, 15.0f }));
	pump(5);
	PickupTakenNotification pEv{};
	assert(c1.PopPickupTakenEvent(pEv) && pEv.kind == SharedPickupKind::PoliceBribe);

	// Native CHeli::pHelis[0] relay (active -> tail-off -> inactive).
	NetPoliceHeliState hs{};
	hs.heliSlot = 0;
	hs.phase = HELI_PHASE_ACTIVE;
	hs.targetPlayerId = c0.LocalPlayerId();
	hs.heliId = 2u;
	hs.position = { 920.0f, -410.0f, 52.0f };
	hs.searchLightIntensity = 1.0f;
	hs.flags = HELI_FLAG_SPOTLIGHT | HELI_FLAG_FIRING;
	assert(c0.SendPoliceHeliUpdate(hs, true));
	pump(5);
	assert(c1.HasPoliceHeliState(0) && c1.CurrentPoliceHeliState(0).phase == HELI_PHASE_ACTIVE &&
	       c1.CurrentPoliceHeliState(0).heliId == 2u);

	hs.phase = HELI_PHASE_TAIL_OFF;
	hs.flags |= HELI_FLAG_SCORCHED;
	assert(c0.SendPoliceHeliUpdate(hs, true));
	pump(5);
	assert(c1.CurrentPoliceHeliState(0).phase == HELI_PHASE_TAIL_OFF && c1.CurrentPoliceHeliState(0).Scorched());

	hs.phase = HELI_PHASE_INACTIVE;
	assert(c0.SendPoliceHeliUpdate(hs, true));
	pump(5);
	assert(!c1.CurrentPoliceHeliState(0).IsActive());

	// 3. Cop live release MUST despawn cleanly (zero EntityAdopt ping-pong between nearby peers!).
	NetVrRigSnapshot p0{}, p1{};
	p0.rootPos = { 910.0f, -330.0f, 10.0f };
	p1.rootPos = { 914.0f, -330.0f, 10.0f };
	c0.SendVrRigSnapshot(p0);
	c1.SendVrRigSnapshot(p1);
	pump(4);
	assert(c0.ClaimLocalAmbientEntity(8099u, NetEntityKind::AmbientPed, 1u, { 912.0f, -330.0f, 10.0f },
	                                  static_cast<uint8_t>(AmbientPedKind::Cop)));
	pump(5);
	EntityAssignNetIdEvent aCop{};
	assert(c0.PopAssignedEntityNetId(aCop));
	assert(c0.ReleaseAmbientEntity(aCop.entityId));
	pump(6);
	EntityAdoptEvent strayAdopt{};
	assert(!c1.PopEntityAdoptEvent(strayAdopt));
	assert(server.Ownership().Find(aCop.entityId) == nullptr);

	// 4. Singleplayer-authentic 60 s dead ped / wrecked vehicle lifetime + synchronized owner despawn:
	//    Dead peds and wrecked vehicles must NOT vanish after 3.5 s / 8 s (so Ambulances & Firetrucks
	//    have time to arrive), and when the owner releases them, all peers despawn in lockstep.
	assert(c0.ClaimLocalAmbientEntity(8101u, NetEntityKind::AmbientPed, 34u, { 912.0f, -328.0f, 10.0f }, 0u));
	assert(c0.ClaimLocalAmbientEntity(8102u, NetEntityKind::Vehicle, 110u, { 915.0f, -328.0f, 10.0f }, 0u));
	pump(5);
	EntityAssignNetIdEvent aPed{}, aWreckCar{};
	assert(c0.PopAssignedEntityNetId(aPed));
	assert(c0.PopAssignedEntityNetId(aWreckCar));
	assert(c0.SendWorldEntityDamage(aPed.entityId, 200u, 2u));
	assert(c0.SendWorldEntityDamage(aWreckCar.entityId, 2000u, 0u));
	pump(5);
	assert(server.Ownership().Find(aPed.entityId) != nullptr && server.Ownership().Find(aPed.entityId)->destroyed);
	assert(server.Ownership().Find(aWreckCar.entityId) != nullptr && server.Ownership().Find(aWreckCar.entityId)->destroyed);
	// Advance 25 seconds (well past old 3.5 s / 8 s timers): both corpse and wreck must STILL exist!
	for(int step2s = 0; step2s < 13; ++step2s){
		t += 2000u;
		pump(2);
	}
	assert(server.Ownership().Find(aPed.entityId) != nullptr);
	assert(server.Ownership().Find(aWreckCar.entityId) != nullptr);
	assert(c1.FindEntity(aPed.entityId) != nullptr && c1.FindEntity(aPed.entityId)->destroyed);
	assert(c1.FindEntity(aWreckCar.entityId) != nullptr && c1.FindEntity(aWreckCar.entityId)->destroyed);
	// When owner's native GTA III reaps after 60 s and sends Release, both server and peer despawn together.
	assert(c0.ReleaseAmbientEntity(aPed.entityId));
	assert(c0.ReleaseAmbientEntity(aWreckCar.entityId));
	pump(5);
	assert(server.Ownership().Find(aPed.entityId) == nullptr);
	assert(server.Ownership().Find(aWreckCar.entityId) == nullptr);
	assert(c1.FindEntity(aPed.entityId) == nullptr);
	assert(c1.FindEntity(aWreckCar.entityId) == nullptr);

	// 5. Paramedic CPR revive sync: dead ped revived by owner clears server destroyed/pending-despawn
	//    state, broadcasts WorldEntityDamage(destroyed=false, hp=100) to all peers, and survives >70 s.
	assert(c0.ClaimLocalAmbientEntity(8103u, NetEntityKind::AmbientPed, 34u, { 912.0f, -326.0f, 10.0f }, 0u));
	pump(5);
	EntityAssignNetIdEvent aRevPed{};
	assert(c0.PopAssignedEntityNetId(aRevPed));
	assert(c0.SendWorldEntityDamage(aRevPed.entityId, 200u, 2u));
	pump(5);
	assert(server.Ownership().Find(aRevPed.entityId)->destroyed);
	assert(c1.FindEntity(aRevPed.entityId)->destroyed);
	{ WorldEntityDamageEvent drain{}; while(c1.PopWorldEntityDamageEvent(drain)) {} }
	assert(c0.SendPedRevived(aRevPed.entityId, 100u));
	pump(5);
	assert(!server.Ownership().Find(aRevPed.entityId)->destroyed);
	assert(server.Ownership().Find(aRevPed.entityId)->health == 100u);
	assert(c1.FindEntity(aRevPed.entityId) != nullptr && !c1.FindEntity(aRevPed.entityId)->destroyed);
	WorldEntityDamageEvent revEv{};
	bool sawReviveEv = false;
	while(c1.PopWorldEntityDamageEvent(revEv)){
		if(revEv.entityId == aRevPed.entityId && !revEv.destroyed && revEv.remainingHealth == 100u)
			sawReviveEv = true;
	}
	assert(sawReviveEv);
	// Advance 70 seconds: cancelled pendingDeadDespawns_ must NOT reap the revived ped!
	for(int step2s = 0; step2s < 35; ++step2s){
		t += 2000u;
		pump(2);
	}
	assert(server.Ownership().Find(aRevPed.entityId) != nullptr && !server.Ownership().Find(aRevPed.entityId)->destroyed);

	// 6. Vehicle seat capacity enforcement: 2-door Banshee clamps rear seat claims to seat 1 (max 2 seats),
	//    and 1-seat vehicles deny passenger seat claims outright.
	assert(c0.ClaimLocalAmbientEntity(8104u, NetEntityKind::Vehicle, 119u, { 916.0f, -326.0f, 10.0f }, 0u));
	pump(5);
	EntityAssignNetIdEvent aBanshee{};
	assert(c0.PopAssignedEntityNetId(aBanshee));
	assert(c0.RequestVehicleSeat(aBanshee.entityId, 0u, 2u));
	pump(4);
	assert(c0.LocalVehicleSeat() == 0u);
	assert(c1.RequestVehicleSeat(aBanshee.entityId, 3u, 2u)); // Rear seat on 2-door car -> clamped to 1
	pump(5);
	assert(c1.LocalVehicleId() == aBanshee.entityId && c1.LocalVehicleSeat() == 1u);
	// 1-seat vehicle rejects passenger claims cleanly.
	assert(c0.ClaimLocalAmbientEntity(8105u, NetEntityKind::Vehicle, 122u, { 920.0f, -326.0f, 10.0f }, 0u));
	pump(5);
	EntityAssignNetIdEvent aRhino{};
	assert(c0.PopAssignedEntityNetId(aRhino));
	assert(c1.RequestVehicleSeat(aRhino.entityId, 1u, 1u));
	pump(5);
	assert(c1.LocalVehicleId() == aBanshee.entityId); // Denied; remained in previous seat

	// 7. Distant respawn/teleport relay (e.g. busted -> police station 400 m away outside AOI):
	//    Peer 1 standing at the arrest spot must IMMEDIATELY see Peer 0 move to the police station
	//    (never leaving Peer 0's ghost body behind at the old arrest spot).
	p0.rootPos = { 1142.8f, -675.2f, 14.9f }; // Portland View Police Station (>400 m from Red Light)
	p0.inVehicle = false;
	c0.SendVrRigSnapshot(p0);
	pump(5);
	NetVrRigSnapshot p0SeenByP1{};
	assert(c1.SampleRemoteRig(c0.LocalPlayerId(), t, p0SeenByP1));
	assert(std::fabs(p0SeenByP1.rootPos.x - 1142.8f) < 1.0f &&
	       std::fabs(p0SeenByP1.rootPos.y - (-675.2f)) < 1.0f);

	// 8. Server keepalive prevents false idle timeouts over 20+ seconds, while stopping the server
	//    or 15 s silence immediately flags WasUnexpectedlyDisconnected() for the 3-2-1 SP return.
	for(int i = 0; i < 12; ++i){
		t += 2000u;
		server.Step(t);
		c0.Step(t);
		c1.Step(t);
	}
	assert(c0.GetState() == NetClientSession::State::Connected && !c0.WasUnexpectedlyDisconnected());
	assert(c1.GetState() == NetClientSession::State::Connected && !c1.WasUnexpectedlyDisconnected());

	// Simulate 15 seconds of total server silence (e.g. host crashed / Wi-Fi dropped): c1 times out.
	t += NetClientSession::kServerResponseTimeoutMs + 100u;
	c1.Step(t);
	assert(c1.WasUnexpectedlyDisconnected());
	assert(c1.GetState() == NetClientSession::State::Disconnected);

	// Graceful server stop notifies remaining clients immediately.
	server.Stop();
	c0.Step(t + 33u);
	assert(c0.WasUnexpectedlyDisconnected());

	std::printf("  [PASS] V3-5 PlanWanted/PeerHold, Pay'n'Spray respray, Police Bribe, native CHeli[0..1], zero-pingpong cop release, 60s SP lifetimes, medic CPR revive sync, 2-door seat caps, distant respawn relay & 15s keepalive/disconnect watchdog\n");
}

void TestV37CompetitiveAndWaveLifecycle()
{
	// 1. Armour absorption + precision headshot bypass.
	uint8_t hp = 100u, arm = 50u;
	ApplyPvpDamageWithArmour(hp, arm, PvpWeaponBaseDamage(2u, false), false); // Colt45 body: 25 dmg
	assert(arm == 25u && hp == 100u);
	ApplyPvpDamageWithArmour(hp, arm, PvpWeaponBaseDamage(4u, false), false); // Shotgun body: 75 dmg -> 25 arm + 50 hp
	assert(arm == 0u && hp == 50u);
	hp = 100u; arm = 100u;
	ApplyPvpDamageWithArmour(hp, arm, PvpWeaponBaseDamage(2u, true), true); // Colt45 headshot bypasses armour
	assert(hp == 0u && arm == 100u);

	// 2. Deathmatch match lifecycle: armour sync, spawn protection after kill, firing clears spawn
	//    protection, kill limit -> PostMatch podium -> 8s -> Countdown -> 3s -> Active Round 2!
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 2, 0, 0x7700u });
	CoordinatorConfig cfg{};
	cfg.port = 23314;
	cfg.serverName = "V3-7 DM Test";
	cfg.manifest.protocolVersion = kProtocolVersion;
	cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
	cfg.manifest.arena = ArenaMapId::Portland;
	cfg.manifest.allowCheats = false;
	cfg.manifest.maxPlayers = 8;
	cfg.matchKillLimit = 2;
	cfg.matchTimeLimitSec = 180;
	cfg.deterministicCryptoSeed = 0x770011u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	NetClientSession c0(cfg.manifest, "Fighter0", std::make_unique<LoopbackSimTransport>(hub), 0x770022u);
	NetClientSession c1(cfg.manifest, "Fighter1", std::make_unique<LoopbackSimTransport>(hub), 0x770033u);
	assert(c0.Connect("127.0.0.1", 23314));
	assert(c1.Connect("127.0.0.1", 23314));

	uint32_t t = 1000u;
	auto pump = [&](int steps) {
		for(int i = 0; i < steps; ++i){
			t += 33u;
			server.Step(t);
			c0.Step(t);
			c1.Step(t);
		}
	};
	pump(15);
	assert(c0.GetState() == NetClientSession::State::Connected);
	assert(c1.GetState() == NetClientSession::State::Connected);
	assert(c0.CurrentMatchState().phase == MatchPhase::Active);
	assert(c0.CurrentMatchState().roundNumber == 1u);

	// Place Fighter0 and Fighter1 facing each other; give Fighter1 50 armour.
	NetVrRigSnapshot r0{}, r1{};
	r0.rootPos = { 1000.0f, -690.0f, 15.0f }; r0.postureFlags = VR_POSTURE_ALIVE;
	r1.rootPos = { 1010.0f, -690.0f, 15.0f }; r1.postureFlags = VR_POSTURE_ALIVE;
	c1.SendPlayerHealthSync(100u, 50u, true, false);
	for(int i = 0; i < 6; ++i){
		r0.tickSeq = static_cast<uint16_t>(i + 1);
		r1.tickSeq = static_cast<uint16_t>(i + 1);
		c0.SendVrRigSnapshot(r0);
		c1.SendVrRigSnapshot(r1);
		pump(2);
	}

	// Body shot (Colt45 = 25) should reduce Fighter1's armour from 50 -> 25 while keeping HP = 100.
	DamageClaim bodyShot{};
	bodyShot.targetPlayerId = c1.LocalPlayerId();
	bodyShot.clientShotServerTimeMs = t;
	bodyShot.rayOrigin = { 1000.0f, -690.0f, 15.14f };
	bodyShot.rayDir = { 1.0f, 0.0f, 0.0f };
	bodyShot.maxRangeMeters = 40.0f;
	bodyShot.weaponType = 2u;
	bodyShot.baseDamage = PvpWeaponBaseDamage(2u, false);
	assert(c0.SendDamageClaim(bodyShot));
	pump(5);
	assert(!c1.ReceivedDamageEvents().empty());
	assert(c1.ReceivedDamageEvents().back().remainingHealth == 100u);
	assert(c1.ReceivedDamageEvents().back().remainingArmour == 25u);
	assert(!c1.ReceivedDamageEvents().back().killed);

	// Headshot kills Fighter1 -> grants 3 s spawn protection to Fighter1!
	DamageClaim headShot = bodyShot;
	headShot.clientShotServerTimeMs = t;
	headShot.rayOrigin = { 1000.0f, -690.0f, r1.WorldHeadCenter().z };
	assert(c0.SendDamageClaim(headShot));
	pump(5);
	assert(c1.ReceivedDamageEvents().back().killed);
	assert(c1.ReceivedDamageEvents().back().headshot);
	const size_t evCountAfterKill1 = c1.ReceivedDamageEvents().size();

	// Immediate follow-up shot during 7 s anti-spawn-camp protection must be rejected (even if victim fires)!
	const Vec3 respawnPos = c1.ReceivedDamageEvents().back().respawnPos;
	r0.rootPos = { respawnPos.x - 5.0f, respawnPos.y, respawnPos.z };
	r1.rootPos = respawnPos;
	for(int i = 0; i < 4; ++i){
		r0.tickSeq = static_cast<uint16_t>(20 + i);
		r1.tickSeq = static_cast<uint16_t>(20 + i);
		c0.SendVrRigSnapshot(r0);
		c1.SendVrRigSnapshot(r1);
		pump(1);
	}
	DamageClaim spawnCamp = headShot;
	spawnCamp.clientShotServerTimeMs = t;
	spawnCamp.rayOrigin = { respawnPos.x - 5.0f, respawnPos.y, r1.WorldHeadCenter().z };
	assert(c0.SendDamageClaim(spawnCamp));
	pump(4);
	assert(c1.ReceivedDamageEvents().size() == evCountAfterKill1); // Blocked by 7 s spawn protection!

	// Advance past 7 s spawn protection -> second headshot reaches killLimit=2 -> PostMatch!
	for(int s = 0; s < 8; ++s){
		t += 1000u;
		r1.tickSeq = static_cast<uint16_t>(40 + s);
		c1.SendVrRigSnapshot(r1);
		pump(1);
	}
	spawnCamp.clientShotServerTimeMs = t;
	assert(c0.SendDamageClaim(spawnCamp));
	pump(5);
	assert(c1.ReceivedDamageEvents().size() == evCountAfterKill1 + 1u);
	assert(c1.ReceivedDamageEvents().back().killed);
	assert(server.CurrentMatchState().phase == MatchPhase::PostMatch);
	assert(server.CurrentMatchState().winnerIdOrTeam == c0.LocalPlayerId());
	assert(c0.CurrentMatchState().phase == MatchPhase::PostMatch);

	// Advance 8.5 s (in 1 s steps) -> transitions to Countdown Round 2 -> advance 3.5 s -> Active Round 2 with reset scores!
	for(int s = 0; s < 9; ++s){ t += 1000u; pump(2); }
	assert(server.CurrentMatchState().phase == MatchPhase::Countdown);
	assert(server.CurrentMatchState().roundNumber == 2u);
	assert(c0.CurrentMatchState().phase == MatchPhase::Countdown);
	for(int s = 0; s < 4; ++s){ t += 1000u; pump(2); }
	assert(server.CurrentMatchState().phase == MatchPhase::Active);
	assert(server.CurrentMatchState().roundNumber == 2u);
	PlayerScoreEntry p0Score{};
	assert(server.GetPlayerScore(c0.LocalPlayerId(), p0Score) && p0Score.kills == 0u && p0Score.score == 0u);

	// 3. Wave Survival distributed combatant metadata (AmbientPedKind::WaveEnemy + faction weapon in extra0).
	auto waveHub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 2, 0, 0x8800u });
	CoordinatorConfig wcfg{};
	wcfg.port = 23315;
	wcfg.manifest.protocolVersion = kProtocolVersion;
	wcfg.manifest.mode = GameModeId::WaveSurvival;
	wcfg.manifest.arena = ArenaMapId::Portland;
	wcfg.manifest.maxPlayers = 4;
	wcfg.deterministicCryptoSeed = 0x880011u;
	NetCoordinator wServer(wcfg, std::make_unique<LoopbackSimTransport>(waveHub));
	assert(wServer.Start());
	NetClientSession wc0(wcfg.manifest, "Survivor0", std::make_unique<LoopbackSimTransport>(waveHub), 0x880022u);
	assert(wc0.Connect("127.0.0.1", 23315));
	uint32_t wt = 1000u;
	for(int i = 0; i < 20; ++i){
		wt += 33u;
		wServer.Step(wt);
		wc0.Step(wt);
	}
	assert(wc0.GetState() == NetClientSession::State::Connected);
	NetVrRigSnapshot wr{};
	wr.rootPos = { 995.0f, -690.0f, 15.0f }; wr.postureFlags = VR_POSTURE_ALIVE;
	wc0.SendVrRigSnapshot(wr);
	for(int i = 0; i < 25; ++i){
		wt += 33u;
		wServer.Step(wt);
		wc0.Step(wt);
	}
	assert(wc0.CurrentWaveState().waveNumber == 1u);
	size_t wavePedCount = 0;
	for(const auto &ekv : wc0.KnownEntities()){
		if(ekv.second.kind == NetEntityKind::AmbientPed &&
		   ekv.second.pedType == static_cast<uint8_t>(AmbientPedKind::WaveEnemy)){
			assert(ekv.second.extra0 == 2); // Wave 1 Leone Mob -> Colt 45
			assert(ekv.second.health == 100u);
			++wavePedCount;
		}
	}
	assert(wavePedCount >= 4u);

	// 4. Verify curated open-street objective coordinates for LibertyCity / Staunton / Shoreside.
	ObjectiveModeController objCtrl;
	objCtrl.Reset(GameModeId::GtaRace, ArenaMapId::Portland);
	assert(objCtrl.State().checkpointCount == 11u);
	assert(std::fabs(objCtrl.State().checkpoints[0].x - 835.8f) < 25.0f);
	objCtrl.Reset(GameModeId::FenTy7_Domination, ArenaMapId::Staunton);
	assert(ObjectiveStateSnapshot::kDomZoneCount == 5u);
	assert(std::fabs(objCtrl.State().domZonePos[2].x - 121.8f) < 5.0f);
	// Verify Rat Race randomizes spawn position across consecutive rounds.
	objCtrl.Reset(GameModeId::FenTy6_RatRace, ArenaMapId::Portland, 1u, 6u, false, 1111u);
	const Vec3 ratR1 = objCtrl.State().ratPos;
	objCtrl.Reset(GameModeId::FenTy6_RatRace, ArenaMapId::Portland, 2u, 6u, false, 2222u);
	const Vec3 ratR2 = objCtrl.State().ratPos;
	assert(std::hypot(ratR1.x - ratR2.x, ratR1.y - ratR2.y) > 15.0f);
	// Verify Wave Survival respawns tightly around alive squadmates & DM/TDM respects >= 35 m safe separation.
	const Vec3 matePos{ 950.0f, -450.0f, 15.0f };
	const Vec3 waveResp = SelectWaveSurvivalSquadSpawn(ArenaMapId::Portland, 1u, { matePos }, 777u);
	const float dMate = std::hypot(waveResp.x - matePos.x, waveResp.y - matePos.y);
	assert(dMate >= 7.0f && dMate <= 18.0f);
	const Vec3 dmResp = SelectBestFreeForAllSpawnSeed(ArenaMapId::Chinatown, 2u, { { 995.0f, -690.0f, 14.0f } }, 4242u, 35.0f);
	assert(std::hypot(dmResp.x - 995.0f, dmResp.y - (-690.0f)) >= 35.0f);
	objCtrl.Reset(GameModeId::CopsAndCrooks, ArenaMapId::Shoreside);
	// Point A (Airport) -> Midpoint Cops (Pike Creek) -> Point B (Cedar Grove), never camping getaway!
	assert(std::fabs(objCtrl.State().crooksSpawnPos.x - (-1243.9f)) < 25.0f);
	assert(std::fabs(objCtrl.State().getawayPos.x - (-685.6f)) < 25.0f);
	const float dCopsToGetaway = std::hypot(
		objCtrl.State().copsSpawnPos.x - objCtrl.State().getawayPos.x,
		objCtrl.State().copsSpawnPos.y - objCtrl.State().getawayPos.y);
	const float dCopsToCrooks = std::hypot(
		objCtrl.State().copsSpawnPos.x - objCtrl.State().crooksSpawnPos.x,
		objCtrl.State().copsSpawnPos.y - objCtrl.State().crooksSpawnPos.y);
	assert(dCopsToGetaway >= 200.0f && dCopsToCrooks >= 200.0f);

	std::printf("  [PASS] V3-7 PvP armour/headshots, 3s spawn protection, DM/TDM match lifecycle (Active->PostMatch->Countdown->Round2), WaveSurvival distributed WaveEnemy metadata & curated street objectives\n");
}

void TestV37bModeIdentityAndNewArenas()
{
	// 1. Verify all 5 new compact Staunton & Shoreside arenas have valid bounds, street seeds,
	//    opposing team base spawns, curated pickups, and LAN beacon decode acceptance.
	const ArenaMapId newArenas[5] = {
		ArenaMapId::BellevillePark,
		ArenaMapId::FortStaunton,
		ArenaMapId::Torrington,
		ArenaMapId::FrancisAirport,
		ArenaMapId::CochraneDam
	};
	for(ArenaMapId a : newArenas){
		assert(IsCompactArena(a));
		const ArenaBounds b = GetArenaBounds(a);
		assert(!b.openWorld && b.radiusMeters >= 180.0f && b.radiusMeters <= 250.0f);
		const auto base0 = GetArenaTeamBaseSeeds(a, 0u);
		const auto base1 = GetArenaTeamBaseSeeds(a, 1u);
		const float sep = std::hypot(base0[0].x - base1[0].x, base0[0].y - base1[0].y);
		assert(sep >= 120.0f); // Red & Blue bases must be cleanly separated!

		ArenaPickupManager pm;
		pm.LoadArena(a, true);
		assert(pm.Slots().size() == 8u);
		assert(pm.Slots()[0].kind == ArenaPickupKind::Health);

		LanDiscoveryBeacon beacon{};
		beacon.mode = GameModeId::FenTy7_Domination;
		beacon.arena = a;
		beacon.roomCode = "LC-TEST";
		beacon.serverName = "District Arena";
		ByteWriter bw;
		beacon.Encode(bw);
		ByteReader br(bw.Buffer().data(), bw.Size());
		LanDiscoveryBeacon decoded{};
		assert(decoded.Decode(br) && decoded.arena == a);
	}

	// 2. Verify Stash the Cash rotating drop-off + full carried loot drop + high-roller bonus.
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::FenTy4_StashTheCash, ArenaMapId::BellevillePark);
		std::vector<ObjectiveScoreAward> awards;
		const Vec3 initialStash = ctrl.State().stashZonePos;
		assert(ctrl.Step(100, { { 0, 0, ctrl.State().cashPositions[0], true, false } }, awards));
		assert(ctrl.Step(200, { { 0, 0, ctrl.State().cashPositions[1], true, false } }, awards));
		assert(ctrl.State().playerCarriedCash[0] == 1000u);
		// Dying drops ALL $1000 into the dropped briefcase (never destroys $500!).
		assert(ctrl.OnPlayerKilled(0, 1, { 50.0f, -720.0f, 22.8f }, 300, awards));
		assert(ctrl.State().playerCarriedCash[0] == 0u);
		assert(ctrl.State().cashValues[0] == 1000u);
		// Killer picks up the $1000 bag and banks -> +25% high-roller bonus ($1250) & stash rotates!
		assert(ctrl.Step(400, { { 1, 1, ctrl.State().cashPositions[0], true, false } }, awards));
		assert(ctrl.State().playerCarriedCash[1] == 1000u);
		assert(ctrl.Step(500, { { 1, 1, initialStash, true, false } }, awards));
		assert(ctrl.State().playerBankedCash[1] == 1250u);
		assert(std::hypot(ctrl.State().stashZonePos.x - initialStash.x,
		                  ctrl.State().stashZonePos.y - initialStash.y) > 5.0f);
	}

	// 3. Verify Cops & Crooks info asymmetry (Cop radar tracks Boss, Crook sees Getaway; requires both teams).
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::CopsAndCrooks, ArenaMapId::Torrington);
		std::vector<ObjectiveScoreAward> awards;
		const Vec3 getaway = ctrl.State().getawayPos;
		// Solo Crook cannot win unopposed with 0 Cops!
		ctrl.Step(100, { { 0, 0, getaway, true, true } }, awards);
		assert(!ctrl.State().bothTeamsPresent && !ctrl.State().roundEnded);
		// With Cop present, Cop's primary nav target is Boss position, NOT Getaway!
		const Vec3 bossSpot{ 280.0f, -1080.0f, 26.0f };
		ctrl.Step(200, { { 0, 0, bossSpot, true, true }, { 1, 1, { 360.0f, -1200.0f, 25.9f }, true, true } }, awards);
		assert(ctrl.State().bothTeamsPresent);
		const Vec3 crookNav = PrimaryNavigationTargetForPlayer(ctrl.State(), 0u, 0u);
		const Vec3 copNav = PrimaryNavigationTargetForPlayer(ctrl.State(), 1u, 1u);
		assert(std::fabs(crookNav.x - getaway.x) < 1.0f);
		assert(std::fabs(copNav.x - bossSpot.x) < 1.0f);
	}

	// 4. Verify Stealth nameplate hiding, Co-op Friendly Fire manifest flag, and Wave Survival Team Lives/Wipe.
	{
		RadarTargetState farEnemy{};
		farEnemy.playerId = 2; farEnemy.teamId = 1; farEnemy.alive = true;
		farEnemy.position = { 40.0f, 0.0f, 15.0f };
		assert(!IsEnemyNameplateVisible(GameModeId::FenTy1_DeathmatchStealth, 0u, { 0.0f, 0.0f, 15.0f }, farEnemy, 5000u));
		farEnemy.position = { 6.0f, 0.0f, 15.0f };
		assert(IsEnemyNameplateVisible(GameModeId::FenTy1_DeathmatchStealth, 0u, { 0.0f, 0.0f, 15.0f }, farEnemy, 5000u));

		SessionManifest m{};
		m.friendlyFire = true;
		m.arena = ArenaMapId::FrancisAirport;
		ByteWriter mw;
		m.Serialize(mw);
		ByteReader mr(mw.Buffer().data(), mw.Size());
		SessionManifest md{};
		assert(md.Deserialize(mr) && md.friendlyFire && md.arena == ArenaMapId::FrancisAirport);
		assert(IsPvpDamageAllowed(GameModeId::FreeRoamCoop, true));
		assert(!IsPvpDamageAllowed(GameModeId::FreeRoamCoop, false));

		WaveSurvivalController wc;
		wc.Start(1000u, 1u);
		const uint8_t startLives = wc.State().teamLivesRemaining;
		assert(startLives >= 2u);
		for(uint8_t i = 0; i < startLives; ++i)
			assert(wc.RecordPlayerDeath(2000u + i * 100u));
		assert(wc.State().teamWiped && wc.State().intermission);
	}

	std::printf("  [PASS] V3-7b 5 new Staunton/Shoreside arenas, opposing team bases, Stash loot/rotation, Cops&Crooks asymmetry, Stealth tags, Co-op FF & Wave team-wipe\n");
}

void TestV37cStagingTeamBalanceAndCrewSeats()
{
	// 1. Cops 'n' Crooks with default minPlayers=4 requires 2+ Crooks & 2+ Cops, allows team select during staging,
	//    blocks unbalanced 3v1 start, and auto-transitions to Countdown + Passenger Boss seat once balanced 2v2!
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 5, 0, 0, 0x37C1u });
	CoordinatorConfig cfg{};
	cfg.port = 23319;
	cfg.manifest.protocolVersion = kProtocolVersion;
	cfg.manifest.mode = GameModeId::CopsAndCrooks;
	cfg.manifest.arena = ArenaMapId::Torrington;
	cfg.manifest.minPlayersToStart = DefaultMinPlayersForMode(GameModeId::CopsAndCrooks);
	assert(cfg.manifest.minPlayersToStart == 4u);
	cfg.manifest.maxPlayers = 8;
	cfg.deterministicCryptoSeed = 0x37C001u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());
	assert(server.CurrentMatchState().phase == MatchPhase::WaitingForTeams);

	std::vector<std::unique_ptr<NetClientSession>> clients;
	for(int i = 0; i < 4; ++i){
		clients.push_back(std::make_unique<NetClientSession>(
			cfg.manifest, "P" + std::to_string(i), std::make_unique<LoopbackSimTransport>(hub), 0x37C100u + i));
	}
	uint32_t nowMs = 1000u;
	auto pump = [&](int steps) {
		for(int s = 0; s < steps; ++s){
			nowMs += 33u;
			server.Step(nowMs);
			for(auto &c : clients) c->Step(nowMs);
		}
	};

	// Connect 3 players -> still WaitingForTeams (NeedMorePlayers 3/4).
	for(int i = 0; i < 3; ++i)
		assert(clients[i]->Connect("127.0.0.1", 23319));
	pump(25);
	assert(server.CurrentMatchState().phase == MatchPhase::WaitingForTeams);
	assert(server.CurrentMatchState().waitReason == MatchWaitReason::NeedMorePlayers);
	assert(clients[0]->HasReceivedObjectiveState());

	// Player 1 switches from Cops (1) to Crooks (0) during staging -> 3 Crooks, 0 Cops.
	assert(clients[1]->RequestTeamSelect(0u));
	pump(10);
	assert(clients[1]->LocalTeamId() == 0u);

	// Connect 4th player -> auto-assigned to Cops (1), making 3v1 (NeedCrewMembers -> still WaitingForTeams!).
	assert(clients[3]->Connect("127.0.0.1", 23319));
	pump(25);
	assert(server.CurrentMatchState().phase == MatchPhase::WaitingForTeams);
	assert(server.CurrentMatchState().waitReason == MatchWaitReason::NeedCrewMembers);

	// Auto-balance -> 2 Crooks & 2 Cops -> immediately transitions to Countdown (5 s head start)!
	server.AutoBalanceTeams(nowMs);
	pump(10);
	assert(server.CurrentMatchState().phase == MatchPhase::Countdown);
	assert(server.CurrentMatchState().team0Count == 2u && server.CurrentMatchState().team1Count == 2u);

	// Verify Cops 'n' Crooks crew seat assignments: Crook 0 = Driver (seat 0), Crook 1 = PASSENGER BOSS (seat 1)!
	const auto &os = clients[0]->CurrentObjectiveState();
	assert(os.crewAssignments.size() == 4u);
	bool foundDriverCrook = false, foundBossPassenger = false, foundDriverCop = false, foundGunnerCop = false;
	for(const auto &ca : os.crewAssignments){
		if(ca.teamId == 0u && ca.seatIndex == 0u){
			foundDriverCrook = true;
			assert(ca.playerId != os.bossPlayerId);
		}
		if(ca.teamId == 0u && ca.seatIndex == 1u){
			foundBossPassenger = true;
			assert(ca.playerId == os.bossPlayerId);
		}
		if(ca.teamId == 1u && ca.seatIndex == 0u) foundDriverCop = true;
		if(ca.teamId == 1u && ca.seatIndex == 1u) foundGunnerCop = true;
	}
	assert(foundDriverCrook && foundBossPassenger && foundDriverCop && foundGunnerCop);

	// Verify strict-even teams toggle rejects 2v1 while default |T0-T1|<=1 allows 2v1.
	{
		auto hub2 = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 5, 0, 0, 0x37C2u });
		CoordinatorConfig cfg2{};
		cfg2.port = 23320;
		cfg2.manifest.protocolVersion = kProtocolVersion;
		cfg2.manifest.mode = GameModeId::FenTy2_TeamDeathmatch;
		cfg2.manifest.arena = ArenaMapId::Chinatown;
		cfg2.manifest.minPlayersToStart = 3u;
		cfg2.manifest.requireStrictEvenTeams = true;
		cfg2.deterministicCryptoSeed = 0x37C002u;
		NetCoordinator srv2(cfg2, std::make_unique<LoopbackSimTransport>(hub2));
		assert(srv2.Start());
		std::vector<std::unique_ptr<NetClientSession>> cls2;
		for(int i = 0; i < 3; ++i){
			cls2.push_back(std::make_unique<NetClientSession>(
				cfg2.manifest, "T" + std::to_string(i), std::make_unique<LoopbackSimTransport>(hub2), 0x37C200u + i));
			assert(cls2.back()->Connect("127.0.0.1", 23320));
		}
		uint32_t t2 = 1000u;
		for(int s = 0; s < 25; ++s){
			t2 += 33u;
			srv2.Step(t2);
			for(auto &c : cls2) c->Step(t2);
		}
		// 2v1 with requireStrictEvenTeams=true stays in WaitingForTeams (TeamsUnbalanced)!
		assert(srv2.CurrentMatchState().phase == MatchPhase::WaitingForTeams);
		assert(srv2.CurrentMatchState().waitReason == MatchWaitReason::TeamsUnbalanced);
	}

	std::printf("  [PASS] V3-7c WaitingForTeams staging gate, TeamSelectRequest, AutoBalance, strict-even toggle & Cops&Crooks Driver+Passenger Boss crew seating\n");
}

void TestV37dRaceLoopsIslandBoxesAndCopsCrooksCaptain()
{
	// 1. Full-island bounding boxes cover 100% of island edges while excluding neighboring islands.
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 1272.2f, 80.0f, 14.0f }).inside);     // Harwood North
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 1600.0f, -1080.0f, 20.0f }).inside);  // Portland Lighthouse
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 1210.0f, -1150.0f, 15.0f }).inside);  // Docks South Pier
	assert(!EvaluateArenaBoundary(ArenaMapId::Portland, { 523.7f, -639.0f, 16.0f }).inside);   // Staunton excluded

	assert(EvaluateArenaBoundary(ArenaMapId::Staunton, { 183.5f, 80.0f, 16.2f }).inside);      // North Campus / Stadium
	assert(EvaluateArenaBoundary(ArenaMapId::Staunton, { 87.25f, -1660.0f, 28.3f }).inside);   // Bedford South Pier
	assert(EvaluateArenaBoundary(ArenaMapId::Staunton, { 523.7f, -639.0f, 16.0f }).inside);    // Asuka East Condo
	assert(!EvaluateArenaBoundary(ArenaMapId::Staunton, { 892.75f, -425.75f, 14.8f }).inside); // Portland excluded

	assert(EvaluateArenaBoundary(ArenaMapId::Shoreside, { -1700.0f, -1020.0f, 11.2f }).inside); // Airport West/South Runway
	assert(EvaluateArenaBoundary(ArenaMapId::Shoreside, { -720.0f, 520.0f, 59.0f }).inside);    // Cochrane Dam North
	assert(!EvaluateArenaBoundary(ArenaMapId::Shoreside, { 38.75f, -725.375f, 22.8f }).inside); // Staunton excluded

	// 2. Authentic main-road GTA Race loops on all 3 islands (starts at CP 1 so no arrow lingers on start grid).
	{
		ObjectiveModeController rc;
		rc.Reset(GameModeId::GtaRace, ArenaMapId::Portland);
		assert(rc.State().checkpointCount == 11u);
		const Vec3 firstNav = PrimaryNavigationTargetForPlayer(rc.State(), 0, 0);
		assert(std::fabs(firstNav.x - rc.State().checkpoints[1].x) < 0.01f);
		assert(std::fabs(firstNav.y - rc.State().checkpoints[1].y) < 0.01f);
		// Passing within 15 m of CP 1 registers reliably across multi-lane asphalt avenues.
		std::vector<ObjectiveScoreAward> raceAwards;
		const Vec3 nearCp1{ rc.State().checkpoints[1].x + 14.5f, rc.State().checkpoints[1].y, rc.State().checkpoints[1].z };
		assert(rc.Step(500, { { 0, 0, nearCp1, true, true } }, raceAwards));
		assert(raceAwards.size() == 1u && rc.State().raceProgress[0].nextCheckpoint == 2u);
		rc.Reset(GameModeId::GtaRace, ArenaMapId::Staunton);
		assert(rc.State().checkpointCount == 10u);
		rc.Reset(GameModeId::GtaRace, ArenaMapId::Shoreside);
		assert(rc.State().checkpointCount == 10u);
	}

	// 2b. Cops 'n' Crooks direct PvP gun + melee damage between Crooks and Cops (plus stale health sync guard).
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 2, 0, 0xC09Cu });
		CoordinatorConfig scfg{};
		scfg.port = 23319;
		scfg.serverName = "V3-7d CnC PvP Test";
		scfg.manifest.protocolVersion = kProtocolVersion;
		scfg.manifest.mode = GameModeId::CopsAndCrooks;
		scfg.manifest.arena = ArenaMapId::Portland;
		scfg.manifest.minPlayersToStart = 2;
		scfg.manifest.traffic = TrafficDensityMode::Off;
		scfg.manifest.wanted = WantedPolicy::Disabled;
		scfg.manifest.friendlyFire = false;
		scfg.deterministicCryptoSeed = 0xC09C2001ULL;

		NetCoordinator srv(scfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(srv.Start());

		NetClientSession cCrook(scfg.manifest, "Crook1", std::make_unique<LoopbackSimTransport>(hub), 0xC09C2002ULL);
		NetClientSession cCop(scfg.manifest, "Cop1", std::make_unique<LoopbackSimTransport>(hub), 0xC09C2003ULL);
		assert(cCrook.Connect("127.0.0.1", 23319));
		assert(cCop.Connect("127.0.0.1", 23319));

		uint32_t t = 1000u;
		auto pump = [&](int steps) {
			for(int i = 0; i < steps; ++i){
				t += 50u;
				srv.Step(t);
				cCrook.Step(t);
				cCop.Step(t);
			}
		};
		pump(20);
		assert(cCrook.GetState() == NetClientSession::State::Connected);
		assert(cCop.GetState() == NetClientSession::State::Connected);
		assert(cCrook.LocalTeamId() != cCop.LocalTeamId());

		// Advance past 5 s Cops 'n' Crooks countdown + 3 s spawn protection -> MatchPhase::Active.
		NetVrRigSnapshot r0{}, r1{};
		r0.rootPos = { 904.0f, -426.0f, 15.0f }; r0.postureFlags = VR_POSTURE_ALIVE;
		r1.rootPos = { 904.0f, -424.2f, 15.0f }; r1.postureFlags = VR_POSTURE_ALIVE;
		for(int i = 0; i < 180; ++i){
			r0.tickSeq = static_cast<uint16_t>(i + 1);
			r1.tickSeq = static_cast<uint16_t>(i + 1);
			cCrook.SendVrRigSnapshot(r0);
			cCop.SendVrRigSnapshot(r1);
			pump(1);
		}
		assert(cCrook.CurrentMatchState().phase == MatchPhase::Active);

		// Crook shoots Cop directly (legs hitbox) -> accepted!
		DamageClaim gunClaim{};
		gunClaim.targetPlayerId = cCop.LocalPlayerId();
		gunClaim.clientShotServerTimeMs = t;
		gunClaim.rayOrigin = { 904.0f, -426.0f, 14.62f };
		gunClaim.rayDir = { 0.0f, 1.0f, 0.0f };
		gunClaim.maxRangeMeters = 40.0f;
		gunClaim.weaponType = 3u; // Uzi
		gunClaim.baseDamage = 20u;
		assert(cCrook.SendDamageClaim(gunClaim));

		// Cop hits Crook with melee bat (1.8 m range) -> accepted!
		DamageClaim meleeClaim{};
		meleeClaim.targetPlayerId = cCrook.LocalPlayerId();
		meleeClaim.clientShotServerTimeMs = t;
		meleeClaim.rayOrigin = { 904.0f, -424.2f, 15.14f };
		meleeClaim.rayDir = { 0.0f, -1.0f, 0.0f };
		meleeClaim.maxRangeMeters = 2.8f;
		meleeClaim.weaponType = 1u; // Baseball Bat
		meleeClaim.baseDamage = 28u;
		assert(cCop.SendDamageClaim(meleeClaim));
		pump(10);

		bool copTookGunHit = false;
		bool crookTookMeleeHit = false;
		for(const auto &d : cCop.ReceivedDamageEvents()){
			if(d.targetId == cCop.LocalPlayerId() && d.shooterId == cCrook.LocalPlayerId() && d.damageApplied >= 20u)
				copTookGunHit = true;
		}
		for(const auto &d : cCrook.ReceivedDamageEvents()){
			if(d.targetId == cCrook.LocalPlayerId() && d.shooterId == cCop.LocalPlayerId() && d.damageApplied >= 28u)
				crookTookMeleeHit = true;
		}
		assert(copTookGunHit);
		assert(crookTookMeleeHit);

		// Stale in-flight PlayerHealthSync(100, 0) from Cop right after taking damage must NOT heal Cop back to 100!
		cCop.SendPlayerHealthSync(100u, 0u, true, false);
		pump(2);
		gunClaim.clientShotServerTimeMs = t;
		assert(cCrook.SendDamageClaim(gunClaim));
		pump(6);
		assert(cCop.ReceivedDamageEvents().back().remainingHealth <= 60u);

		// Kill Cop (headshot) -> verify Cops 'n' Crooks mid-round respawn lands ~250 m away (randomized, inside Portland, not at original spawn)!
		DamageClaim hs = gunClaim;
		hs.clientShotServerTimeMs = t;
		hs.rayOrigin = { 904.0f, -426.0f, r1.WorldHeadCenter().z };
		assert(cCrook.SendDamageClaim(hs));
		pump(8);
		const auto &killEv = cCop.ReceivedDamageEvents().back();
		assert(killEv.killed);
		const float respawnDist = std::hypot(killEv.respawnPos.x - r1.rootPos.x, killEv.respawnPos.y - r1.rootPos.y);
		assert(respawnDist >= 200.0f && respawnDist <= 300.0f);
		assert(EvaluateArenaBoundary(ArenaMapId::Portland, killEv.respawnPos).inside);
	}

	// 3. Cops 'n' Crooks: 2-round series -> 1-1 tie triggers sudden-death bonus round, CS-style Boss/Driver/Captain/Getaway rotation,
	//    >4 Crooks overflow into Car #1, and Captain death -> Stale Intel -> Cop 48m proximity re-acquisition!
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::CopsAndCrooks, ArenaMapId::Portland, 1u, /*targetRounds=*/2u, false);
		std::vector<ObjectiveScoreAward> awards;
		const Vec3 g1 = ctrl.State().getawayPos;

		// 5 Crooks (P0..P4 -> Car #0 holds 4, P4 overflows into Car #1!) + 2 Cops (P5, P6)
		std::vector<ObjectivePlayerInput> p5v2 = {
			{ 0, 0, { 892.0f, -426.0f, 15.0f }, true, true },
			{ 1, 0, { 892.0f, -426.0f, 15.0f }, true, true },
			{ 2, 0, { 892.0f, -426.0f, 15.0f }, true, true },
			{ 3, 0, { 892.0f, -426.0f, 15.0f }, true, true },
			{ 4, 0, { 912.0f, -426.0f, 15.0f }, true, true },
			{ 5, 1, { 1210.0f, -822.0f, 15.0f }, true, true },
			{ 6, 1, { 1210.0f, -822.0f, 15.0f }, true, true }
		};
		assert(ctrl.Step(1000, p5v2, awards));
		const uint8_t r1Boss = ctrl.State().bossPlayerId;
		const uint8_t r1Captain = ctrl.State().captainPlayerId;
		assert(r1Boss != kInvalidPlayerId && r1Captain != kInvalidPlayerId);
		assert(ctrl.State().captainAlive && !ctrl.State().bossIntelStale);
		bool sawCar1Overflow = false;
		for(const auto &ca : ctrl.State().crewAssignments){
			if(ca.teamId == 0u && ca.crewCarIndex == 1u)
				sawCar1Overflow = true;
		}
		assert(sawCar1Overflow);

		// Kill the Police Captain -> Boss tracking immediately becomes STALE & freezes lastKnownPos!
		assert(ctrl.OnPlayerKilled(r1Captain, 0u, { 1210.0f, -822.0f, 15.0f }, 1200, awards));
		assert(!ctrl.State().captainAlive && ctrl.State().bossIntelStale);
		const Vec3 frozenSpot = ctrl.State().bossLastKnownPos;
		// Boss drives far away (100m away from remaining Cop P5) -> lastKnownPos stays frozen & stale!
		for(auto &pl : p5v2){
			if(pl.playerId == r1Boss) pl.position = { 1000.0f, -426.0f, 15.0f };
			if(pl.playerId == r1Captain) pl.alive = false;
		}
		ctrl.Step(1400, p5v2, awards);
		assert(ctrl.State().bossIntelStale);
		assert(std::fabs(ctrl.State().bossLastKnownPos.x - frozenSpot.x) < 1.0f);

		// Surviving Cop drives within 35m of Boss -> re-acquires live Boss signal for all Cops!
		for(auto &pl : p5v2){
			if(pl.teamId == 1u && pl.alive) pl.position = { 1020.0f, -426.0f, 15.0f };
		}
		assert(ctrl.Step(1600, p5v2, awards));
		assert(!ctrl.State().bossIntelStale);
		assert(std::fabs(ctrl.State().bossLastKnownPos.x - 1000.0f) < 1.0f);

		// Round 1: Boss escapes -> Crooks 1-0!
		for(auto &pl : p5v2){ if(pl.playerId == r1Boss) pl.position = g1; }
		assert(ctrl.Step(2000, p5v2, awards));
		assert(ctrl.State().roundEnded && ctrl.State().teamRoundWins[0] == 1u && !ctrl.State().matchComplete);

		// Intermission finishes -> Round 2 rotates Boss, Captain, AND Getaway location!
		assert(ctrl.Step(10500, p5v2, awards));
		assert(!ctrl.State().roundEnded && ctrl.State().roundNumber == 2u);
		assert(std::hypot(ctrl.State().getawayPos.x - g1.x, ctrl.State().getawayPos.y - g1.y) > 20.0f);
		for(auto &pl : p5v2){ pl.alive = true; pl.position = { 892.0f, -426.0f, 15.0f }; }
		assert(ctrl.Step(10700, p5v2, awards));
		const uint8_t r2Boss = ctrl.State().bossPlayerId;
		const uint8_t r2Captain = ctrl.State().captainPlayerId;
		assert(r2Boss != r1Boss && r2Captain != r1Captain);

		// Round 2: Cops eliminate Boss -> Tied 1-1 after 2 target rounds -> triggers SUDDEN-DEATH BONUS ROUND!
		assert(ctrl.OnPlayerKilled(r2Boss, r2Captain, { 900.0f, -426.0f, 15.0f }, 11000, awards));
		assert(ctrl.State().roundEnded && ctrl.State().teamRoundWins[1] == 1u);
		assert(ctrl.State().isBonusTiebreakerRound && !ctrl.State().matchComplete);

		// Bonus Round 3: Cops kill Boss -> Overall match complete, Cops win 2-1!
		assert(ctrl.Step(19500, p5v2, awards));
		assert(ctrl.State().isBonusTiebreakerRound && ctrl.State().roundNumber == 3u);
		ctrl.Step(19700, p5v2, awards);
		assert(ctrl.OnPlayerKilled(ctrl.State().bossPlayerId, ctrl.State().captainPlayerId, { 900.0f, -426.0f, 15.0f }, 20000, awards));
		assert(ctrl.State().matchComplete && ctrl.State().matchWinnerTeam == 1u);
	}

	// 4. End-to-end Coordinator + 4-Client Cops 'n' Crooks Boss kill -> Round 2 Countdown rollover sync:
	// Verify os.roundNumber == ms.roundNumber == 2, !os.roundEnded, rotated non-empty crewAssignments
	// (with Boss in Seat 1 and a Driver in Seat 0 on BOTH teams), and bossPos reset cleanly to Point A!
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 8, 2, 0, 0xC09Du });
		CoordinatorConfig cfg{};
		cfg.port = 23320;
		cfg.serverName = "V3-7d CnC Round2 Test";
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::CopsAndCrooks;
		cfg.manifest.arena = ArenaMapId::Portland;
		cfg.manifest.minPlayersToStart = 4;
		cfg.manifest.matchTargetRounds = 3;
		cfg.manifest.requireStrictEvenTeams = true;
		cfg.deterministicCryptoSeed = 0xC09C2026ull;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());

		std::array<std::unique_ptr<NetClientSession>, 4> clis;
		for(int i = 0; i < 4; ++i){
			clis[i] = std::make_unique<NetClientSession>(
				cfg.manifest, "P" + std::to_string(i),
				std::make_unique<LoopbackSimTransport>(hub),
				0xC09C2030ull + static_cast<uint64_t>(i));
			assert(clis[i]->Connect("127.0.0.1", cfg.port));
		}

		uint32_t t = 1000u;
		auto pump = [&](int ticks) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				for(int i = 0; i < 4; ++i)
					clis[i]->Step(t);
			}
		};
		pump(25);
		for(int i = 0; i < 4; ++i)
			assert(clis[i]->GetState() == NetClientSession::State::Connected);

		// Wait through the 5 s Round 1 Countdown into Active.
		for(int k = 0; k < 140 && clis[0]->CurrentMatchState().phase != MatchPhase::Active; ++k)
			pump(1);
		assert(clis[0]->CurrentMatchState().phase == MatchPhase::Active);
		const uint8_t r1Boss = clis[0]->CurrentObjectiveState().bossPlayerId;
		assert(r1Boss != kInvalidPlayerId && clis[0]->CurrentObjectiveState().roundNumber == 1u);

		// Stream rig snapshots placing everyone alive, then kill the Mafia Boss via lethal health sync.
		for(int i = 0; i < 4; ++i){
			NetVrRigSnapshot snap{};
			snap.tickSeq = 10u;
			snap.rootPos = { 1050.0f + float(i) * 2.0f, -600.0f, 15.0f };
			snap.postureFlags = VR_POSTURE_ALIVE | VR_POSTURE_GROUNDED;
			clis[i]->SendVrRigSnapshot(snap);
		}
		pump(6);
		int bossCliIdx = -1;
		for(int i = 0; i < 4; ++i){
			if(clis[i]->LocalPlayerId() == r1Boss){ bossCliIdx = i; break; }
		}
		assert(bossCliIdx >= 0);
		clis[bossCliIdx]->SendPlayerHealthSync(0u, 0u, false, false, 0u);
		pump(10);
		assert(clis[0]->CurrentObjectiveState().roundEnded);
		assert(clis[0]->CurrentObjectiveState().teamRoundWins[1] == 1u);

		// Advance past 8 s intermission -> Round 2 Countdown must arrive with synchronized round numbers
		// AND rotated non-empty crewAssignments for ALL 4 players (each team has Seat 0 driver + Seat 1 Boss/Captain)!
		for(int k = 0; k < 220; ++k){
			pump(1);
			if(clis[0]->CurrentMatchState().phase == MatchPhase::Countdown &&
			   clis[0]->CurrentMatchState().roundNumber == 2u &&
			   !clis[0]->CurrentObjectiveState().roundEnded &&
			   clis[0]->CurrentObjectiveState().roundNumber == 2u)
				break;
		}
		for(int i = 0; i < 4; ++i){
			const auto &ms = clis[i]->CurrentMatchState();
			const auto &os = clis[i]->CurrentObjectiveState();
			assert(ms.phase == MatchPhase::Countdown);
			assert(ms.roundNumber == 2u);
			assert(os.roundNumber == 2u);
			assert(!os.roundEnded);
			assert(os.crewAssignments.size() == 4u);
			assert(os.bossPlayerId != r1Boss);
			int crookDrivers = 0, copDrivers = 0;
			for(const auto &ca : os.crewAssignments){
				if(ca.seatIndex == 0u){
					if(ca.teamId == 0u) ++crookDrivers;
					else ++copDrivers;
				}
			}
			assert(crookDrivers == 1 && copDrivers == 1);
		}
		coord.Stop();
	}

	std::printf("  [PASS] V3-7d Full-island boxes, main-road GTA Race loops, Cops&Crooks series+tiebreaker, CS rotation, 5+ car overflow & Captain stale-intel tracking\n");
}

void TestV37fP0IntegrityAndOvertime()
{
	// 1. P0-1: Wave Survival team wipe despawns all active wave enemies & owner disconnect replaces wave enemy without softlock.
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9001u });
		CoordinatorConfig cfg{};
		cfg.port = 23325;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::WaveSurvival;
		cfg.manifest.arena = ArenaMapId::Chinatown;
		cfg.manifest.minPlayersToStart = 1;
		cfg.manifest.maxPlayers = 4;
		cfg.deterministicCryptoSeed = 0x900101u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "W0", std::make_unique<LoopbackSimTransport>(hub), 0x900102u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "W1", std::make_unique<LoopbackSimTransport>(hub), 0x900103u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				if(c0) c0->Step(t);
				if(c1) c1->Step(t);
			}
		};
		pump(25);
		assert(c0->GetState() == NetClientSession::State::Connected);
		assert(c1->GetState() == NetClientSession::State::Connected);

		NetVrRigSnapshot s0{}, s1{};
		s0.tickSeq = 1; s0.rootPos = { 995.0f, -690.0f, 14.8f }; s0.postureFlags = VR_POSTURE_ALIVE;
		s1.tickSeq = 1; s1.rootPos = { 1005.0f, -690.0f, 14.8f }; s1.postureFlags = VR_POSTURE_ALIVE;
		c0->SendVrRigSnapshot(s0);
		c1->SendVrRigSnapshot(s1);
		pump(40);
		assert(coord.CurrentWaveState().waveNumber == 1u);
		assert(coord.CurrentWaveState().activeSpawned > 0u);

		// Disconnect P1 (who owns roughly half of spawned wave enemies): their wave enemies despawn
		// and WaveSurvivalController decrements activeSpawned so replacement spawns arrive for P0!
		const uint16_t remBefore = coord.CurrentWaveState().remainingAlive;
		c1->Disconnect();
		c1.reset();
		pump(30);
		assert(coord.CurrentWaveState().remainingAlive == remBefore);
		assert(coord.CurrentWaveState().activeSpawned > 0u);

		// Drain all remaining team lives via PlayerHealthSync deaths -> teamWiped must immediately despawn all wave enemies!
		const uint8_t livesLeft = coord.CurrentWaveState().teamLivesRemaining;
		for(uint8_t i = 0; i < livesLeft; ++i){
			c0->SendPlayerHealthSync(0u, 0u, false, false, 0u);
			pump(4);
			if(i + 1u < livesLeft){
				c0->SendPlayerHealthSync(100u, 0u, true, false, 0xFFFFu);
				pump(4);
			}
		}
		assert(coord.CurrentWaveState().teamWiped);
		assert(coord.Ownership().Entities().empty());

		// Last player disconnects -> wave controller cleanly resets to wave 0.
		c0->Disconnect();
		c0.reset();
		pump(10);
		assert(coord.CurrentWaveState().waveNumber == 0u);
		coord.Stop();
	}

	// 2. P0-2: Non-PvP death drops CTF flag + increments scoreboard deaths; disconnect returns emptied team match to WaitingForTeams.
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9002u });
		CoordinatorConfig cfg{};
		cfg.port = 23326;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::FenTy5_CaptureTheFlag;
		cfg.manifest.arena = ArenaMapId::BellevillePark;
		cfg.manifest.minPlayersToStart = 2;
		cfg.manifest.maxPlayers = 4;
		cfg.matchTimeLimitSec = 10;
		cfg.deterministicCryptoSeed = 0x900201u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "Red0", std::make_unique<LoopbackSimTransport>(hub), 0x900202u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "Blu1", std::make_unique<LoopbackSimTransport>(hub), 0x900203u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				if(c0) c0->Step(t);
				if(c1) c1->Step(t);
			}
		};
		pump(25);
		for(int k = 0; k < 100 && coord.CurrentMatchState().phase != MatchPhase::Active; ++k)
			pump(1);
		assert(coord.CurrentMatchState().phase == MatchPhase::Active);

		// Red player (P0, team 0) walks onto Blue Flag (flag 1) -> picks it up!
		const Vec3 blueBase = coord.CurrentObjectiveState().flagPos[1];
		const Vec3 redBase = coord.CurrentObjectiveState().flagPos[0];
		NetVrRigSnapshot r0{}, r1{};
		r0.tickSeq = 2; r0.rootPos = blueBase; r0.postureFlags = VR_POSTURE_ALIVE;
		r1.tickSeq = 2; r1.rootPos = { redBase.x + 25.0f, redBase.y, redBase.z }; r1.postureFlags = VR_POSTURE_ALIVE;
		c0->SendVrRigSnapshot(r0);
		c1->SendVrRigSnapshot(r1);
		pump(10);
		assert(coord.CurrentObjectiveState().flagStatus[1] == CtfFlagStatus::Carried);
		assert(coord.CurrentObjectiveState().carrierPlayerId[1] == c0->LocalPlayerId());

		// Non-PvP death (e.g. drowning/explosion) via PlayerHealthSync(alive=false) MUST drop Blue Flag AND credit death!
		c0->SendPlayerHealthSync(0u, 0u, false, false, 0u);
		pump(8);
		assert(coord.CurrentObjectiveState().flagStatus[1] == CtfFlagStatus::Dropped);
		PlayerScoreEntry ps0{};
		assert(coord.GetPlayerScore(c0->LocalPlayerId(), ps0) && ps0.deaths == 1u);

		// P0 respawns, picks up dropped Blue Flag again, then disconnects -> flag drops AND match pauses back to WaitingForTeams!
		c0->SendPlayerHealthSync(100u, 0u, true, false, 0xFFFFu);
		r0.tickSeq = 3; r0.rootPos = coord.CurrentObjectiveState().flagPos[1];
		c0->SendVrRigSnapshot(r0);
		pump(8);
		assert(coord.CurrentObjectiveState().flagStatus[1] == CtfFlagStatus::Carried);

		c0->Disconnect();
		c0.reset();
		pump(10);
		assert(coord.CurrentMatchState().phase == MatchPhase::WaitingForTeams);
		coord.Stop();
	}

	// 3. P0-3: Objective timeout (Cops win Cops'n'Crooks; tied CTF triggers +60s Overtime then Draw) & TDM Overtime + Draw.
	{
		// 3a. Direct ObjectiveModeController::ConcludeOnTimeLimit checks
		ObjectiveModeController cnc;
		cnc.Reset(GameModeId::CopsAndCrooks, ArenaMapId::Portland, 1u, 3u, false, 777u);
		std::vector<ObjectiveScoreAward> awards;
		cnc.Step(1000u, { { 0, 0, cnc.State().crooksSpawnPos, true, true }, { 1, 1, cnc.State().copsSpawnPos, true, true } }, awards);
		bool needOt = false;
		assert(cnc.ConcludeOnTimeLimit(2000u, true, needOt));
		assert(!needOt && cnc.State().roundEnded && cnc.State().winnerIdOrTeam == 1u);

		// Tied Domination: first timeout asks for Overtime, second timeout resolves as Draw (kInvalidPlayerId).
		ObjectiveModeController dom;
		dom.Reset(GameModeId::FenTy7_Domination, ArenaMapId::Chinatown, 1u, 1u, false, 888u);
		assert(!dom.ConcludeOnTimeLimit(2000u, true, needOt) && needOt && !dom.State().roundEnded);
		assert(dom.ConcludeOnTimeLimit(62000u, false, needOt) && !needOt && dom.State().roundEnded);
		assert(dom.State().winnerIdOrTeam == kInvalidPlayerId);

		// 3b. End-to-end TDM tie at matchTimeLimitSec -> triggers +60s Overtime instead of Red bias, then Draw after OT!
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9003u });
		CoordinatorConfig cfg{};
		cfg.port = 23327;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::FenTy2_TeamDeathmatch;
		cfg.manifest.arena = ArenaMapId::Chinatown;
		cfg.manifest.minPlayersToStart = 2;
		cfg.manifest.maxPlayers = 4;
		cfg.matchKillLimit = 20;
		cfg.matchTimeLimitSec = 5; // Short 5 s regulation for fast test
		cfg.deterministicCryptoSeed = 0x900301u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "R0", std::make_unique<LoopbackSimTransport>(hub), 0x900302u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "B1", std::make_unique<LoopbackSimTransport>(hub), 0x900303u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks, uint32_t dtMs = 50u) {
			for(int k = 0; k < ticks; ++k){
				t += dtMs;
				coord.Step(t);
				c0->Step(t);
				c1->Step(t);
			}
		};
		pump(25);
		for(int k = 0; k < 100 && coord.CurrentMatchState().phase != MatchPhase::Active; ++k)
			pump(1);
		assert(coord.CurrentMatchState().phase == MatchPhase::Active);

		// Advance 6 s past the 5 s regulation limit while tied 0-0 -> MUST stay Active with ~60 s Overtime!
		pump(12, 500u);
		assert(coord.CurrentMatchState().phase == MatchPhase::Active);
		assert(coord.CurrentMatchState().remainingSec >= 55u && coord.CurrentMatchState().remainingSec <= 60u);

		// Advance 62 s past the 60 s Overtime while still tied 0-0 -> PostMatch Draw (winnerIdOrTeam == kInvalidPlayerId)!
		pump(125, 500u);
		assert(coord.CurrentMatchState().phase == MatchPhase::PostMatch);
		assert(coord.CurrentMatchState().winnerIdOrTeam == kInvalidPlayerId);
		coord.Stop();
	}

	std::printf("  [PASS] V3-7f P0-1 Wave wipe/disconnect recovery, P0-2 non-PvP death/disconnect objective & team-staging rules, P0-3 timeout/Overtime/Draw resolution\n");
}

void TestV37gP1PolishAndReplication()
{
	// 1. P1-1: Domination target score 1800, 2x multi-player capture speed (3 teammates = 15 s), contested mask & wire codec.
	{
		ObjectiveModeController dom;
		dom.Reset(GameModeId::FenTy7_Domination, ArenaMapId::Chinatown, 1u, 1u, false, 1234u);
		assert(dom.State().domTargetScore == 1800u);
		const Vec3 z0 = dom.State().domZonePos[0];
		std::vector<ObjectiveScoreAward> awards;

		// 3 Red teammates stand on Zone A -> 2.0x speed captures neutral -> Red (-100) in ~15 s (NOT 30 s)!
		uint32_t t = 1000u;
		for(int i = 0; i < 64; ++i){
			t += 250u;
			dom.Step(t, { { 0, 0, z0, true, false }, { 2, 0, z0, true, false }, { 4, 0, z0, true, false } }, awards);
		}
		assert(dom.State().domOwnerTeam[0] == 0u && dom.State().domProgress[0] == -100);
		assert(dom.State().domContestedMask == 0u);

		// Blue enters Zone A while Red is still inside -> CONTESTED! Progress freezes and bit 0 is set.
		t += 1000u;
		assert(dom.Step(t, { { 0, 0, z0, true, false }, { 1, 1, z0, true, false } }, awards));
		assert(dom.State().domContestedMask == 1u);
		assert(dom.State().domProgress[0] == -100);

		// Verify domContestedMask round-trips cleanly over ObjectiveStateSnapshot wire codec.
		ByteWriter w;
		dom.State().Encode(w);
		ByteReader r(w.Buffer().data(), w.Size());
		ObjectiveStateSnapshot decoded{};
		assert(decoded.Decode(r));
		assert(decoded.domTargetScore == 1800u && decoded.domContestedMask == 1u);
	}

	// 2. P1-2: PickupTakenEvent carries exact pickupId + ArenaPickupManager::MarkPickupClaimedById.
	{
		ArenaPickupManager pm;
		pm.LoadArena(ArenaMapId::Chinatown, true);
		assert(pm.Slots()[3].available);
		assert(pm.MarkPickupClaimedById(3u, 5000u));
		assert(!pm.Slots()[3].available);
		assert(!pm.MarkPickupClaimedById(3u, 5100u)); // Already on cooldown
	}

	// 3. P1-2 + P1-3 + P1-4 end-to-end loopback: PickupTakenEvent pickupId relay, Wave enemy kill/score credit,
	//    and replicated 7 s spawn shield broadcast to BOTH local player and remote peers (+ auto-expiry to 0).
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9101u });
		CoordinatorConfig cfg{};
		cfg.port = 23328;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::WaveSurvival;
		cfg.manifest.arena = ArenaMapId::Chinatown;
		cfg.manifest.minPlayersToStart = 1;
		cfg.manifest.maxPlayers = 4;
		cfg.deterministicCryptoSeed = 0x910101u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "P0", std::make_unique<LoopbackSimTransport>(hub), 0x910102u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "P1", std::make_unique<LoopbackSimTransport>(hub), 0x910103u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks, uint32_t dtMs = 50u) {
			for(int k = 0; k < ticks; ++k){
				t += dtMs;
				coord.Step(t);
				c0->Step(t);
				c1->Step(t);
			}
		};
		pump(25);

		// P1-2: Client 0 sends pickupId=3 -> Client 1 receives exact pickupId=3!
		assert(c0->SendPickupTaken(SharedPickupKind::Weapon, { 995.0f, -690.0f, 15.0f }, 3u));
		pump(6);
		PickupTakenNotification pEv{};
		bool gotPickupId3 = false;
		while(c1->PopPickupTakenEvent(pEv)){
			if(pEv.pickupId == 3u && pEv.collectorPlayerId == c0->LocalPlayerId())
				gotPickupId3 = true;
		}
		assert(gotPickupId3);

		// P1-3: Spawn Wave 1 enemy, kill via SendWorldEntityDamage -> killer gets +1 kill & +125 score (no double count)!
		NetVrRigSnapshot s0{};
		s0.tickSeq = 1; s0.rootPos = { 995.0f, -690.0f, 14.8f }; s0.postureFlags = VR_POSTURE_ALIVE;
		c0->SendVrRigSnapshot(s0);
		pump(40);
		uint16_t waveEid = kInvalidEntityId;
		for(const auto &ekv : coord.Ownership().Entities()){
			if(ekv.second.pedType == static_cast<uint8_t>(AmbientPedKind::WaveEnemy)){
				waveEid = ekv.first;
				break;
			}
		}
		assert(waveEid != kInvalidEntityId);
		assert(c0->SendWorldEntityDamage(waveEid, 500u, 2u));
		assert(c0->ReportWaveEnemyKilled(waveEid)); // Redundant report must NOT double-credit!
		pump(8);
		PlayerScoreEntry sc0{};
		assert(coord.GetPlayerScore(c0->LocalPlayerId(), sc0));
		assert(sc0.kills == 1u && sc0.score == 125u);

		// P1-4: P0 dies & respawns -> server broadcasts 7 s spawn shield to BOTH P0 (self) and P1 (remote),
		// then auto-broadcasts expiry (spawnProtected == false) after 7.5 s!
		c0->SendPlayerHealthSync(0u, 0u, false, false, 0u);
		pump(4);
		c0->SendPlayerHealthSync(100u, 0u, true, false, 0xFFFFu);
		pump(6);
		bool p0SawOwnShield = false, p1SawP0Shield = false;
		PlayerHealthNotification hEv{};
		while(c0->PopPlayerHealthEvent(hEv)){
			if(hEv.playerId == c0->LocalPlayerId() && hEv.spawnProtected && hEv.shieldRemainingSec >= 6u)
				p0SawOwnShield = true;
		}
		while(c1->PopPlayerHealthEvent(hEv)){
			if(hEv.playerId == c0->LocalPlayerId() && hEv.spawnProtected && hEv.shieldRemainingSec >= 6u)
				p1SawP0Shield = true;
		}
		assert(p0SawOwnShield && p1SawP0Shield);

		// Advance past 7 s shield expiry + delivery ticks -> server notifies both P0 and P1!
		pump(24, 500u);
		bool p0SawShieldEnd = false, p1SawShieldEnd = false;
		while(c0->PopPlayerHealthEvent(hEv)){
			if(hEv.playerId == c0->LocalPlayerId() && !hEv.spawnProtected && hEv.shieldRemainingSec == 0u)
				p0SawShieldEnd = true;
		}
		while(c1->PopPlayerHealthEvent(hEv)){
			if(hEv.playerId == c0->LocalPlayerId() && !hEv.spawnProtected && hEv.shieldRemainingSec == 0u)
				p1SawShieldEnd = true;
		}
		assert(p0SawShieldEnd && p1SawShieldEnd);
		coord.Stop();
	}

	std::printf("  [PASS] V3-7g P1-1 Domination 1800pt/2x-speed/contested, P1-2 pickupId sync, P1-3 Wave kill/score credit, P1-4 replicated 7s spawn shield\n");
}

void TestV37hP1RaceAndCarrierVehicleRules()
{
	// 1. P1-6: GTA Race requires being inside a vehicle to register checkpoints (walking across on foot is ignored).
	{
		ObjectiveModeController race;
		race.Reset(GameModeId::GtaRace, ArenaMapId::Portland, 1u, 1u, false, 999u);
		const Vec3 cp1 = race.State().checkpoints[1];
		std::vector<ObjectiveScoreAward> awards;

		// Player 0 walks onto CP 1 ON FOOT (inVehicle == false) -> must NOT advance checkpoint!
		race.Step(1000u, { { 0u, 0u, cp1, true, false, 7u } }, awards);
		assert(race.State().raceProgress.size() == 1u);
		assert(race.State().raceProgress[0].nextCheckpoint == 1u);
		assert(awards.empty());

		// Player 0 drives through CP 1 IN VEHICLE (inVehicle == true) -> advances to CP 2!
		assert(race.Step(1200u, { { 0u, 0u, cp1, true, true, 0u } }, awards));
		assert(race.State().raceProgress[0].nextCheckpoint == 2u);
		assert(!awards.empty());
	}

	// 2. P1-7: CTF & Rat Race carriers restricted to on-foot or passenger seat (drivers cannot pick up; driving forces drop;
	//    passenger seat IS permitted so a teammate can drive the carrier!).
	{
		ObjectiveModeController ctf;
		ctf.Reset(GameModeId::FenTy5_CaptureTheFlag, ArenaMapId::BellevillePark, 1u, 1u, false, 1111u);
		const Vec3 blueFlag = ctf.State().flagPos[1];
		std::vector<ObjectiveScoreAward> awards;

		// Red player in DRIVER seat (inVehicle=true, seat=0) cannot scoop Blue Flag!
		ctf.Step(1000u, { { 0u, 0u, blueFlag, true, true, 0u } }, awards);
		assert(ctf.State().flagStatus[1] == CtfFlagStatus::AtBase);

		// Red player in PASSENGER seat (inVehicle=true, seat=1) CAN grab and carry Blue Flag!
		assert(ctf.Step(1200u, { { 0u, 0u, blueFlag, true, true, 1u } }, awards));
		assert(ctf.State().flagStatus[1] == CtfFlagStatus::Carried && ctf.State().carrierPlayerId[1] == 0u);
		assert(ctf.IsPlayerCarryingRestrictedObjective(0u));

		// If carrier switches to DRIVER seat (seat=0), flag immediately drops!
		assert(ctf.Step(1400u, { { 0u, 0u, { blueFlag.x + 10.0f, blueFlag.y, blueFlag.z }, true, true, 0u } }, awards));
		assert(ctf.State().flagStatus[1] == CtfFlagStatus::Dropped);
		assert(!ctf.IsPlayerCarryingRestrictedObjective(0u));

		// Rat Race: driver cannot pick up; passenger can hold; switching to driver drops bullion!
		ObjectiveModeController rat;
		rat.Reset(GameModeId::FenTy6_RatRace, ArenaMapId::Chinatown, 1u, 1u, false, 2222u);
		const Vec3 ratPos = rat.State().ratPos;
		rat.Step(1000u, { { 0u, 0u, ratPos, true, true, 0u } }, awards);
		assert(rat.State().ratCarrierPlayerId == kInvalidPlayerId);
		assert(rat.Step(1200u, { { 0u, 0u, ratPos, true, true, 2u } }, awards));
		assert(rat.State().ratCarrierPlayerId == 0u && rat.IsPlayerCarryingRestrictedObjective(0u));
		assert(rat.Step(1400u, { { 0u, 0u, ratPos, true, true, 0u } }, awards));
		assert(rat.State().ratCarrierPlayerId == kInvalidPlayerId);
	}

	// 3. P1-7 End-to-End Coordinator SeatClaimRequest: carrier rejected for seat 0 (driver) but GRANTED seat 1 (passenger)!
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9201u });
		CoordinatorConfig cfg{};
		cfg.port = 23329;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::FenTy6_RatRace;
		cfg.manifest.arena = ArenaMapId::Chinatown;
		cfg.manifest.minPlayersToStart = 2;
		cfg.manifest.maxPlayers = 4;
		cfg.deterministicCryptoSeed = 0x920101u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "R0", std::make_unique<LoopbackSimTransport>(hub), 0x920102u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "R1", std::make_unique<LoopbackSimTransport>(hub), 0x920103u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				c0->Step(t);
				c1->Step(t);
			}
		};
		pump(25);
		for(int k = 0; k < 100 && coord.CurrentMatchState().phase != MatchPhase::Active; ++k)
			pump(1);
		assert(coord.CurrentMatchState().phase == MatchPhase::Active);

		// P0 grabs the Rat Bullion on foot!
		const Vec3 ratPos = coord.CurrentObjectiveState().ratPos;
		NetVrRigSnapshot s0{}, s1{};
		s0.tickSeq = 2; s0.rootPos = ratPos; s0.postureFlags = VR_POSTURE_ALIVE; s0.inVehicle = false; s0.vehicleSeat = 7u;
		s1.tickSeq = 2; s1.rootPos = { ratPos.x + 15.0f, ratPos.y, ratPos.z }; s1.postureFlags = VR_POSTURE_ALIVE;
		c0->SendVrRigSnapshot(s0);
		c1->SendVrRigSnapshot(s1);
		pump(10);
		assert(coord.CurrentObjectiveState().ratCarrierPlayerId == c0->LocalPlayerId());

		// Spawn a vehicle near P0; P0 tries to claim Seat 0 (Driver) -> REJECTED! Seat 1 (Passenger) -> GRANTED!
		const uint16_t vehId = coord.ServerSpawnWorldEntity(NetEntityKind::Vehicle, 110u, ratPos);
		pump(6);
		const size_t beforeSeats = c0->ReceivedSeatEvents().size();
		assert(c0->RequestVehicleSeat(vehId, 0u, 4u));
		pump(6);
		assert(c0->ReceivedSeatEvents().size() > beforeSeats);
		assert(!c0->ReceivedSeatEvents().back().granted);

		const size_t beforePass = c0->ReceivedSeatEvents().size();
		assert(c0->RequestVehicleSeat(vehId, 1u, 4u));
		pump(6);
		assert(c0->ReceivedSeatEvents().size() > beforePass);
		assert(c0->ReceivedSeatEvents().back().granted && c0->ReceivedSeatEvents().back().assignedSeat == 1u);
		coord.Stop();
	}

	// 4. P1-7 Stealth Bat +25 takedown bonus verification (125 pts + lethal 1-hit kill for weaponType=1 in Stealth DM).
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9202u });
		CoordinatorConfig cfg{};
		cfg.port = 23330;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::FenTy1_DeathmatchStealth;
		cfg.manifest.arena = ArenaMapId::Chinatown;
		cfg.manifest.minPlayersToStart = 2;
		cfg.manifest.maxPlayers = 4;
		cfg.deterministicCryptoSeed = 0x920201u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "Bat0", std::make_unique<LoopbackSimTransport>(hub), 0x920202u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "Vic1", std::make_unique<LoopbackSimTransport>(hub), 0x920203u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				c0->Step(t);
				c1->Step(t);
			}
		};
		pump(25);
		for(int k = 0; k < 100 && coord.CurrentMatchState().phase != MatchPhase::Active; ++k)
			pump(1);

		NetVrRigSnapshot s0{}, s1{};
		s0.tickSeq = 3; s0.rootPos = { 995.0f, -690.0f, 15.0f }; s0.postureFlags = VR_POSTURE_ALIVE;
		s1.tickSeq = 3; s1.rootPos = { 995.0f, -688.0f, 15.0f }; s1.postureFlags = VR_POSTURE_ALIVE;
		c0->SendVrRigSnapshot(s0);
		c1->SendVrRigSnapshot(s1);
		pump(6);

		DamageClaim batClaim{};
		batClaim.targetPlayerId = c1->LocalPlayerId();
		batClaim.clientShotServerTimeMs = t;
		batClaim.rayOrigin = { 995.0f, -690.0f, 15.1f };
		batClaim.rayDir = { 0.0f, 1.0f, 0.0f };
		batClaim.maxRangeMeters = 4.0f;
		batClaim.weaponType = 1u; // WEAPONTYPE_BASEBALLBAT
		batClaim.baseDamage = 25u;
		assert(c0->SendDamageClaim(batClaim));
		pump(8);

		PlayerScoreEntry sc0{};
		assert(coord.GetPlayerScore(c0->LocalPlayerId(), sc0));
		assert(sc0.kills == 1u && sc0.score == 125u); // 100 + 25 Stealth Bat bonus!
		coord.Stop();
	}

	std::printf("  [PASS] V3-7h P1-6 GTA Race in-vehicle checkpoints, P1-7 CTF/Rat on-foot/passenger-only seat lock & Stealth Bat +25 takedown bonus\n");
}

void TestV37iP2ConfigParityAndRaceClasses()
{
	// 1. SessionManifest v23 wire round-trip of kill limit, time limit, objective target, and race vehicle class.
	{
		SessionManifest m{};
		m.mode = GameModeId::GtaRace;
		m.arena = ArenaMapId::Staunton;
		m.matchKillLimit = 35u;
		m.matchTimeLimitSec = 600u;
		m.objectiveTargetValue = 4u;
		m.raceVehicleClass = RaceVehicleClass::Super;
		ByteWriter bw;
		m.Serialize(bw);
		ByteReader br(bw.Buffer().data(), bw.Size());
		SessionManifest dec{};
		assert(dec.Deserialize(br));
		assert(dec.matchKillLimit == 35u);
		assert(dec.matchTimeLimitSec == 600u);
		assert(dec.objectiveTargetValue == 4u);
		assert(dec.raceVehicleClass == RaceVehicleClass::Super);
	}

	// 2. NetStudioSavedConfig INI round-trip for ObjectiveTargetValue and RaceVehicleClass.
	{
		NetStudioSavedConfig cfg{};
		cfg.objectiveTargetValue = 2400;
		cfg.raceVehicleClassIdx = static_cast<int>(RaceVehicleClass::Chaos);
		const std::string ini = SerializeNetStudioConfig(cfg);
		NetStudioSavedConfig parsed{};
		assert(ParseNetStudioConfig(ini, parsed));
		assert(parsed.objectiveTargetValue == 2400);
		assert(parsed.raceVehicleClassIdx == static_cast<int>(RaceVehicleClass::Chaos));
	}

	// 3. ObjectiveModeController custom objective target overrides across all 5 tunable modes.
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::FenTy4_StashTheCash, ArenaMapId::Chinatown, 1u, 1u, false, 1u, 4000u);
		assert(ctrl.State().cashWinTarget == 4000u);
		ctrl.Reset(GameModeId::FenTy5_CaptureTheFlag, ArenaMapId::BellevillePark, 1u, 1u, false, 2u, 5u);
		assert(ctrl.State().captureLimit == 5u);
		ctrl.Reset(GameModeId::FenTy6_RatRace, ArenaMapId::Chinatown, 1u, 1u, false, 3u, 90u);
		assert(ctrl.State().ratTargetScore == 90u);
		ctrl.Reset(GameModeId::FenTy7_Domination, ArenaMapId::Chinatown, 1u, 1u, false, 4u, 2400u);
		assert(ctrl.State().domTargetScore == 2400u);
		ctrl.Reset(GameModeId::GtaRace, ArenaMapId::Portland, 1u, 1u, false, 5u, 4u);
		assert(ctrl.State().targetLaps == 4u);
	}

	// 4. End-to-end Coordinator -> Client manifest & objective target sync (GTA Race 4 laps + Super Cheetah class).
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9301u });
		CoordinatorConfig cfg{};
		cfg.port = 23331;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::GtaRace;
		cfg.manifest.arena = ArenaMapId::Portland;
		cfg.manifest.minPlayersToStart = 1;
		cfg.manifest.matchTimeLimitSec = 420u;
		cfg.manifest.objectiveTargetValue = 4u;
		cfg.manifest.raceVehicleClass = RaceVehicleClass::Super;
		cfg.deterministicCryptoSeed = 0x930101u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "Racer0", std::make_unique<LoopbackSimTransport>(hub), 0x930102u);
		assert(c0->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		for(int k = 0; k < 30; ++k){
			t += 50u;
			coord.Step(t);
			c0->Step(t);
		}
		assert(c0->GetState() == NetClientSession::State::Connected);
		assert(c0->ServerManifest().matchTimeLimitSec == 420u);
		assert(c0->ServerManifest().objectiveTargetValue == 4u);
		assert(c0->ServerManifest().raceVehicleClass == RaceVehicleClass::Super);
		assert(c0->CurrentObjectiveState().targetLaps == 4u);
		coord.Stop();
	}

	std::printf("  [PASS] V3-7i P2-1 Manifest v23 config parity, INI persistence, objective target overrides & GTA Race vehicle classes\n");
}

void TestV38SpatialVoiceCoopRadioAndCarRadioSync()
{
	// 1. SpeakerSpatialStream gainMultiplier scaling (0.0 muted vs 0.5 vs 1.5) in TeamRadio & Proximity3D.
	{
		int16_t tone[kVoiceFrameSamples]{};
		for(size_t i = 0; i < kVoiceFrameSamples; ++i)
			tone[i] = static_cast<int16_t>(8000.0 * std::sin(2.0 * 3.14159265 * 440.0 * double(i) / 16000.0));
		std::vector<uint8_t> enc;
		ImaAdpcmCodec::Encode20ms(tone, enc);

		auto measurePeak = [&](float gainMult, VoiceChannelMode mode) -> float {
			SpeakerSpatialStream st;
			for(uint16_t s = 0; s < 3u; ++s){
				VoiceWirePacket p{ 1u, mode, VoiceCodecId::ImaAdpcm16k, s, enc };
				assert(st.PushPacket(p));
			}
			std::array<float, SpeakerSpatialStream::kFrame48kSamples * 2u> mix{};
			st.Mix20ms48kStereo({ 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 },
				{ 2.0f, 0.0f, 0.0f }, mode, mix.data(), gainMult);
			float peak = 0.0f;
			for(float v : mix) peak = std::max(peak, std::fabs(v));
			return peak;
		};
		assert(measurePeak(0.0f, VoiceChannelMode::Proximity3D) == 0.0f);
		const float pLow = measurePeak(0.5f, VoiceChannelMode::TeamRadio);
		const float pHigh = measurePeak(1.5f, VoiceChannelMode::TeamRadio);
		assert(pLow > 0.01f && pHigh > pLow * 2.5f);
	}

	// 2. Co-op Sandbox map-wide TeamRadio routing + 38 m Proximity3D spatial culling + VehicleRadioSync (live & late-boarding).
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x9801u });
		CoordinatorConfig cfg{};
		cfg.port = 23332;
		cfg.manifest.protocolVersion = kProtocolVersion;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.arena = ArenaMapId::LibertyCity;
		cfg.manifest.maxPlayers = 4;
		cfg.deterministicCryptoSeed = 0x980101u;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "Driver", std::make_unique<LoopbackSimTransport>(hub), 0x980102u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "Pass1", std::make_unique<LoopbackSimTransport>(hub), 0x980103u);
		auto c2 = std::make_unique<NetClientSession>(cfg.manifest, "Pass2", std::make_unique<LoopbackSimTransport>(hub), 0x980104u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));
		assert(c2->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				c0->Step(t);
				c1->Step(t);
				c2->Step(t);
			}
		};
		pump(25);

		// Place P0 in Portland and P1 900 m away in Staunton.
		NetVrRigSnapshot r0{}, r1{}, r2{};
		r0.tickSeq = 1; r0.rootPos = { 900.0f, -430.0f, 15.0f }; r0.postureFlags = VR_POSTURE_ALIVE;
		r1.tickSeq = 1; r1.rootPos = { 0.0f, -430.0f, 22.0f };   r1.postureFlags = VR_POSTURE_ALIVE;
		r2.tickSeq = 1; r2.rootPos = { 902.0f, -430.0f, 15.0f }; r2.postureFlags = VR_POSTURE_ALIVE;
		c0->SendVrRigSnapshot(r0);
		c1->SendVrRigSnapshot(r1);
		c2->SendVrRigSnapshot(r2);
		pump(8);

		int16_t tone[kVoiceFrameSamples]{};
		for(size_t i = 0; i < kVoiceFrameSamples; ++i) tone[i] = 4000;
		std::vector<uint8_t> enc;
		ImaAdpcmCodec::Encode20ms(tone, enc);

		// Proximity3D from P0 reaches nearby P2 (2 m) but NOT distant P1 (900 m).
		assert(c0->SendVoiceFrame(VoiceChannelMode::Proximity3D, VoiceCodecId::ImaAdpcm16k, 1u, enc.data(), enc.size()));
		pump(6);
		VoiceWirePacket vp{};
		assert(!c1->PopVoicePacket(vp));
		assert(c2->PopVoicePacket(vp) && vp.speakerPlayerId == c0->LocalPlayerId());

		// TeamRadio in Co-op Sandbox reaches distant P1 (900 m) across islands!
		assert(c0->SendVoiceFrame(VoiceChannelMode::TeamRadio, VoiceCodecId::ImaAdpcm16k, 2u, enc.data(), enc.size()));
		pump(6);
		assert(c1->PopVoicePacket(vp) && vp.mode == VoiceChannelMode::TeamRadio && vp.speakerPlayerId == c0->LocalPlayerId());

		// Synchronized Car Radio: P0 claims Driver seat, tunes station 7 at 45200 ms -> P2 receives exact trackPosMs!
		const uint16_t vehId = coord.ServerSpawnWorldEntity(NetEntityKind::Vehicle, 110u, { 900.0f, -430.0f, 15.0f });
		pump(6);
		assert(c0->RequestVehicleSeat(vehId, 0u, 4u));
		pump(6);
		assert(c0->SendVehicleRadioSync(vehId, 7u, 45200u, 0u));
		pump(6);
		VehicleRadioNotification rv{};
		bool p2GotLiveRadio = false;
		while(c2->PopVehicleRadioEvent(rv)){
			if(rv.vehicleId == vehId && rv.radioStation == 7u && rv.trackPosMs == 45200u && rv.sentServerTimeMs > 0u)
				p2GotLiveRadio = true;
		}
		assert(p2GotLiveRadio);

		// Advance server time by 500 ms, then P1 boards as passenger (seat 1) -> server auto-sends extrapolated trackPosMs!
		pump(10);
		while(c1->PopVehicleRadioEvent(rv)) {}
		assert(c1->RequestVehicleSeat(vehId, 1u, 4u));
		pump(6);
		bool p1GotCachedRadio = false;
		while(c1->PopVehicleRadioEvent(rv)){
			if(rv.vehicleId == vehId && rv.radioStation == 7u && rv.trackPosMs >= 45500u && rv.sentServerTimeMs > 0u)
				p1GotCachedRadio = true;
		}
		assert(p1GotCachedRadio);

		// Custom USERTRACK (9) carries customTrackHash so passengers without matching custom files stay silent.
		assert(c0->SendVehicleRadioSync(vehId, 9u, 12345u, 0xCAFEBABEu));
		pump(6);
		bool p1GotCustomHash = false;
		while(c1->PopVehicleRadioEvent(rv)){
			if(rv.vehicleId == vehId && rv.radioStation == 9u && rv.trackPosMs == 12345u && rv.customTrackHash == 0xCAFEBABEu)
				p1GotCustomHash = true;
		}
		assert(p1GotCustomHash);
		coord.Stop();
	}

	std::printf("  [PASS] V3-8 Spatial voice gain/mute scaling, Co-op map-wide TeamRadio, and Driver->Passenger VehicleRadioSync\n");
}

void TestV310OpenWorldActivitiesAndInfra()
{
	// 1. NetWorldEnvironmentSnapshot deterministic world cycle (trains + traffic lights) & lift bridge phase round-trip.
	{
		NetWorldEnvironmentSnapshot env{};
		env.gameHour = 19u;
		env.gameMinute = 42u;
		env.worldCyclePhaseMs = 195432u; // inside 0x3FFFF (262,144 ms)
		env.bridgePhaseMs = 54000u;      // STATE_LIFT_PART_MOVING_UP (40% lifted)
		ComputeBridgeStateAndLiftFromPhase(env.bridgePhaseMs, env.bridgeState, env.bridgeLiftQ);
		assert(env.bridgeState == 5u && std::fabs(env.BridgeLiftRatio() - 0.40f) < 0.01f);
		env.trainTrackPosQ = { 1200u, 4800u, 9600u, 0xFFFFu };
		ByteWriter w(64);
		env.Encode(w);
		ByteReader r(w.Buffer().data(), w.Buffer().size());
		NetWorldEnvironmentSnapshot dec{};
		assert(dec.Decode(r));
		assert(dec.bridgeState == 5u);
		assert(dec.worldCyclePhaseMs == 195432u && dec.bridgePhaseMs == 54000u);
		assert(std::fabs(dec.BridgeLiftRatio() - 0.40f) < 0.01f);
		assert(dec.trainTrackPosQ[0] == 1200u && dec.trainTrackPosQ[1] == 4800u &&
		       dec.trainTrackPosQ[2] == 9600u && dec.trainTrackPosQ[3] == 0xFFFFu);
	}

	// 2. End-to-end Co-op Sandbox V3-10 sync: 8-Ball bomb, garage doors, Hidden Package & DroppedWeapon,
	//    and shared Rampage / Paramedic / Firefighter side-activities.
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x1010u });
		CoordinatorConfig cfg{};
		cfg.port = 24810;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.arena = ArenaMapId::LibertyCity;
		cfg.manifest.maxPlayers = 4;
		cfg.manifest.traffic = TrafficDensityMode::Normal;
		cfg.manifest.wanted = WantedPolicy::PerPlayer;
		cfg.deterministicCryptoSeed = 0x10102020ull;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		auto c0 = std::make_unique<NetClientSession>(cfg.manifest, "P0", std::make_unique<LoopbackSimTransport>(hub), 0xA101u);
		auto c1 = std::make_unique<NetClientSession>(cfg.manifest, "P1", std::make_unique<LoopbackSimTransport>(hub), 0xA102u);
		assert(c0->Connect("127.0.0.1", cfg.port));
		assert(c1->Connect("127.0.0.1", cfg.port));

		uint32_t t = 1000u;
		auto pump = [&](int ticks) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				c0->Step(t);
				c1->Step(t);
			}
		};
		pump(25);

		NetVrRigSnapshot r0{}, r1{};
		r0.tickSeq = 1; r0.rootPos = { 900.0f, -430.0f, 15.0f }; r0.postureFlags = VR_POSTURE_ALIVE;
		r1.tickSeq = 1; r1.rootPos = { 904.0f, -430.0f, 15.0f }; r1.postureFlags = VR_POSTURE_ALIVE;
		c0->SendVrRigSnapshot(r0);
		c1->SendVrRigSnapshot(r1);
		pump(6);

		// 2a. 8-Ball Bomb Sync: rig timed bomb (1) on vehicle -> P1 receives bomb sync, and boarding passenger gets cached bomb.
		const uint16_t vehId = coord.ServerSpawnWorldEntity(NetEntityKind::Vehicle, 110u, { 900.0f, -430.0f, 15.0f });
		pump(6);
		assert(c0->RequestVehicleSeat(vehId, 0u, 4u));
		pump(4);
		assert(c0->SendVehicleBombSync(vehId, 1u, false));
		pump(6);
		VehicleBombNotification bv{};
		bool gotBomb = false;
		while(c1->PopVehicleBombEvent(bv)){
			if(bv.vehicleId == vehId && bv.bombType == 1u && !bv.detonating) gotBomb = true;
		}
		assert(gotBomb);
		assert(c1->RequestVehicleSeat(vehId, 1u, 4u));
		pump(6);
		bool gotCachedBomb = false;
		while(c1->PopVehicleBombEvent(bv)){
			if(bv.vehicleId == vehId && bv.bombType == 1u) gotCachedBomb = true;
		}
		assert(gotCachedBomb);
		assert(c0->SendVehicleBombSync(vehId, 1u, true));
		pump(6);
		bool gotDetonate = false;
		while(c1->PopVehicleBombEvent(bv)){
			if(bv.vehicleId == vehId && bv.detonating) gotDetonate = true;
		}
		assert(gotDetonate);

		// 2b. Garage door sync relay.
		assert(c0->SendGarageDoorSync(5u, 3u, 180u));
		pump(6);
		GarageDoorNotification gv{};
		assert(c1->PopGarageDoorEvent(gv) && gv.garageIndex == 5u && gv.garageState == 3u && gv.doorRatioQ == 180u);

		// 2c. Hidden Package (+1000 squad score) & DroppedWeapon (modelIndex + quantity) sync.
		assert(c0->SendPickupTaken(SharedPickupKind::HiddenPackage, { 910.0f, -420.0f, 15.0f }, 0xFFu, 1368u, 1u));
		assert(c0->SendPickupTaken(SharedPickupKind::DroppedWeapon, { 912.0f, -420.0f, 15.0f }, 0xFFu, 175u, 45u));
		pump(6);
		PickupTakenNotification pk{};
		bool gotPkg = false, gotDrop = false;
		while(c1->PopPickupTakenEvent(pk)){
			if(pk.kind == SharedPickupKind::HiddenPackage && pk.modelIndex == 1368u) gotPkg = true;
			if(pk.kind == SharedPickupKind::DroppedWeapon && pk.modelIndex == 175u && pk.quantity == 45u) gotDrop = true;
		}
		assert(gotPkg && gotDrop);
		PlayerScoreEntry p1Score{};
		assert(coord.GetPlayerScore(c1->LocalPlayerId(), p1Score) && p1Score.score >= 1000);

		// 2d. Co-op Rampage: start + 20 ambient ped kills -> completion with $5,000 bonus!
		assert(c0->SendCoopActivityAction(1u, CoopActivityKind::Rampage, { 900.0f, -430.0f, 15.0f }));
		pump(6);
		assert(c1->CurrentCoopActivityState().active && c1->CurrentCoopActivityState().kind == CoopActivityKind::Rampage);
		for(int k = 0; k < 20; ++k){
			const uint16_t pedId = coord.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 30u, { 905.0f + k, -430.0f, 15.0f });
			c0->SendWorldEntityDamage(pedId, 1000u, 3u);
			pump(2);
		}
		pump(6);
		assert(!c1->CurrentCoopActivityState().active && c1->CurrentCoopActivityState().completed);
		assert(c1->CurrentCoopActivityState().totalRewardCash == 20u * 150u + 5000u);

		// 2e. Co-op Firefighter: start + WaterCannon WorldEffect near targetPos advances to Level 2!
		assert(c0->SendCoopActivityAction(1u, CoopActivityKind::Firefighter, { 900.0f, -430.0f, 15.0f }));
		pump(6);
		const Vec3 fireSpot = c1->CurrentCoopActivityState().targetPos;
		assert(c1->CurrentCoopActivityState().active && c1->CurrentCoopActivityState().level == 1u);
		assert(c0->SendWorldEffect(WorldEffectKind::WaterCannon, 0u, 0u,
			{ fireSpot.x - 6.0f, fireSpot.y, fireSpot.z }, { 1.0f, 0.0f, 0.0f }, 1.0f));
		pump(6);
		assert(c1->CurrentCoopActivityState().active && c1->CurrentCoopActivityState().level == 2u);

		// 2f. Co-op Paramedic: drive to patient pickup -> drive to hospital -> advances to Level 2!
		assert(c0->SendCoopActivityAction(1u, CoopActivityKind::Paramedic, { 900.0f, -430.0f, 15.0f }));
		pump(6);
		const Vec3 patPos = c1->CurrentCoopActivityState().targetPos;
		const Vec3 hospPos = c1->CurrentCoopActivityState().dropoffPos;
		r0.tickSeq = 2; r0.rootPos = patPos; r0.inVehicle = true; r0.vehicleNetId = vehId;
		c0->SendVrRigSnapshot(r0);
		pump(10);
		assert(c1->CurrentCoopActivityState().carryingTarget);
		r0.tickSeq = 3; r0.rootPos = hospPos; r0.inVehicle = true; r0.vehicleNetId = vehId;
		c0->SendVrRigSnapshot(r0);
		pump(10);
		assert(c1->CurrentCoopActivityState().level == 2u && !c1->CurrentCoopActivityState().carryingTarget);

		coord.Stop();
	}

	std::printf("  [PASS] V3-10 Shared pickups/drops, 8-Ball bombs, garage doors, trains/lift bridge, and Co-op Side-Activities\n");
}

void TestV39WanRelayOpsAndFavorites()
{
	// 1. Persistent server favorites & NetStudioSavedConfig V3-9 fields round-trip.
	{
		std::vector<SavedFavoriteServer> favs;
		UpsertFavoriteServer(favs, { "Home PCVR", "192.168.1.50", 23314, "198.51.100.10", 23316, "LC-8BAL", "8BALL" });
		UpsertFavoriteServer(favs, { "Home PCVR Updated", "192.168.1.50", 23314, "198.51.100.10", 23316, "LC-8BAL", "2001" });
		assert(favs.size() == 1u);
		const std::string wire = SerializeFavoriteServers(favs);
		const auto parsed = ParseFavoriteServers(wire);
		assert(parsed.size() == 1u);
		assert(parsed[0].name == "Home PCVR Updated" && parsed[0].hostIp == "192.168.1.50" &&
		       parsed[0].port == 23314 && parsed[0].brokerIp == "198.51.100.10" &&
		       parsed[0].roomCode == "LC-8BAL" && parsed[0].password == "2001");

		NetStudioSavedConfig cfg{};
		cfg.lobbyPassword = "8BALL";
		cfg.inviteOnly = true;
		cfg.idleTimeoutSec = 600u;
		cfg.maxPacketsPerSec = 180u;
		cfg.adminLogFile = "ops.jsonl";
		NetStudioSavedConfig dec{};
		assert(ParseNetStudioConfig(SerializeNetStudioConfig(cfg), dec));
		assert(dec.lobbyPassword == "8BALL" && dec.inviteOnly && dec.idleTimeoutSec == 600u &&
		       dec.maxPacketsPerSec == 180u && dec.adminLogFile == "ops.jsonl");
	}

	// 2. Lobby password auth, admin kick/ban/unban, hot-reload, idle timeout, and rate limiting.
	{
		auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 4, 0, 0, 0x3901u });
		CoordinatorConfig cfg{};
		cfg.port = 24910;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.arena = ArenaMapId::LibertyCity;
		cfg.manifest.maxPlayers = 4;
		cfg.lobbyPassword = "8BALL";
		cfg.inviteOnly = true;
		cfg.idleTimeoutSec = 4u;
		cfg.maxPacketsPerSec = 25u;
		cfg.deterministicCryptoSeed = 0x390101ull;

		NetCoordinator coord(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(coord.Start());
		assert(coord.IsInviteOnly() && coord.HasLobbyPassword());

		uint32_t t = 1000u;
		auto pumpAll = [&](int ticks, std::vector<NetClientSession *> clients) {
			for(int k = 0; k < ticks; ++k){
				t += 50u;
				coord.Step(t);
				for(auto *c : clients)
					if(c) c->Step(t);
			}
		};

		// 2a. Wrong password rejected with RejectReason::InvalidPassword.
		auto badCli = std::make_unique<NetClientSession>(cfg.manifest, "Intruder", std::make_unique<LoopbackSimTransport>(hub), 0x390102ull);
		badCli->SetLobbyPassword("WRONG");
		assert(badCli->Connect("127.0.0.1", cfg.port));
		pumpAll(20, { badCli.get() });
		assert(badCli->GetState() == NetClientSession::State::Rejected);
		assert(badCli->LastRejectReason() == RejectReason::InvalidPassword);

		// 2b. Correct password connects cleanly -> Admin KickPlayer works with RejectReason::Kicked.
		auto okCli = std::make_unique<NetClientSession>(cfg.manifest, "Friend", std::make_unique<LoopbackSimTransport>(hub), 0x390103ull);
		okCli->SetLobbyPassword("8BALL");
		assert(okCli->Connect("127.0.0.1", cfg.port));
		pumpAll(20, { okCli.get() });
		assert(okCli->GetState() == NetClientSession::State::Connected);
		assert(coord.GetConnectedPeerInfos(t).size() == 1u);
		assert(coord.KickPlayer(okCli->LocalPlayerId(), "test kick"));
		pumpAll(10, { okCli.get() });
		assert(okCli->GetState() == NetClientSession::State::Disconnected);
		assert(okCli->LastRejectReason() == RejectReason::Kicked);

		// 2c. IP ban/unban list & HotReloadSettings.
		coord.BanIp("203.0.113.5");
		assert(coord.IsIpBanned("203.0.113.5"));
		assert(coord.UnbanIp("203.0.113.5") && !coord.IsIpBanned("203.0.113.5"));
		coord.HotReloadSettings("Reloaded", "2001", false, 3u, 20u, true, true, 5u, 30u, 600u, t);
		assert(!coord.IsInviteOnly() && coord.HasLobbyPassword());

		// 2d. Idle timeout disconnects inactive player after 3 seconds.
		auto idleCli = std::make_unique<NetClientSession>(cfg.manifest, "IdleGuy", std::make_unique<LoopbackSimTransport>(hub), 0x390104ull);
		idleCli->SetLobbyPassword("2001");
		assert(idleCli->Connect("127.0.0.1", cfg.port));
		pumpAll(20, { idleCli.get() });
		assert(idleCli->GetState() == NetClientSession::State::Connected);
		pumpAll(90, { idleCli.get() }); // +4.5 s with no movement/actions -> idle kick!
		assert(idleCli->GetState() == NetClientSession::State::Disconnected);
		assert(idleCli->LastRejectReason() == RejectReason::IdleTimeout);

		// 2e. Packet rate-limiter disconnects packet flooder (> 2x maxPacketsPerSec = 40 pkts in 1 s).
		auto floodCli = std::make_unique<NetClientSession>(cfg.manifest, "Flooder", std::make_unique<LoopbackSimTransport>(hub), 0x390105ull);
		floodCli->SetLobbyPassword("2001");
		assert(floodCli->Connect("127.0.0.1", cfg.port));
		pumpAll(20, { floodCli.get() });
		assert(floodCli->GetState() == NetClientSession::State::Connected);
		NetVrRigSnapshot spam{};
		spam.rootPos = { 900.0f, -430.0f, 15.0f };
		spam.postureFlags = VR_POSTURE_ALIVE;
		for(int s = 0; s < 50; ++s){
			spam.tickSeq = static_cast<uint16_t>(s + 1);
			floodCli->SendVrRigSnapshot(spam);
		}
		pumpAll(6, { floodCli.get() });
		assert(floodCli->GetState() == NetClientSession::State::Disconnected);
		assert(floodCli->LastRejectReason() == RejectReason::RateLimited);
		assert(!coord.OpsLog().Entries().empty());
		coord.Stop();
	}

	// 3. End-to-end Zero-Trust Encrypted Broker Relay Transport over live localhost UDP NetRoomBroker!
	{
		NetRoomBroker broker;
		assert(broker.Start(0));
		const uint16_t bPort = broker.BoundPort();
		const std::string roomCode = "LC-RLY9";
		std::array<uint8_t, 16> hostTok{};
		hostTok.fill(0x5Au);

		CoordinatorConfig cfg{};
		cfg.port = 0;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.arena = ArenaMapId::LibertyCity;
		cfg.manifest.maxPlayers = 4;
		cfg.lobbyPassword = "RELAY";
		cfg.deterministicCryptoSeed = 0x399901ull;

		LanDiscoveryBeacon hostBeacon{};
		hostBeacon.roomCode = roomCode;
		hostBeacon.serverName = "RelayTest";
		hostBeacon.maxPlayers = 4;

		auto srvTr = CreateBrokerRelayTransport("127.0.0.1", bPort, roomCode, 0u, &hostBeacon, &hostTok);
		NetCoordinator coord(cfg, std::move(srvTr));
		assert(coord.Start());

		auto cliTr = CreateBrokerRelayTransport("127.0.0.1", bPort, roomCode, 0x1122334455667788ull);
		NetClientSession cli(cfg.manifest, "RelayClient", std::move(cliTr), 0x399902ull);
		cli.SetLobbyPassword("RELAY");
		assert(cli.Connect("127.0.0.1", bPort));

		uint32_t t = 5000u;
		for(int k = 0; k < 40; ++k){
			t += 20u;
			broker.Poll(t);
			coord.Step(t);
			broker.Poll(t);
			cli.Step(t);
			broker.Poll(t);
		}
		assert(cli.GetState() == NetClientSession::State::Connected);
		assert(coord.ConnectedPlayerCount() == 1u);
		coord.Stop();
		broker.Stop();
	}

	// 4. Singleplayer VR multi-door passenger seat policy (NPC ride-along, 2-door vs 4-door, mission car guard).
	{
		uint8_t seat = 7u;
		// Left-front door NEVER intercepts -> native driver hijack/entry.
		assert(!ResolveSinglePlayerPassengerSeat(true, false, false, false, false, false, true, 4, true, seat));
		// Front-right door on 4-door civilian/NPC car -> seat 1 (shotgun ride-along).
		assert(ResolveSinglePlayerPassengerSeat(true, false, true, false, false, false, true, 4, true, seat) && seat == 1u);
		// Rear-left & rear-right doors on 4-door car -> seats 2 and 3.
		assert(ResolveSinglePlayerPassengerSeat(true, false, false, true, false, false, true, 4, true, seat) && seat == 2u);
		assert(ResolveSinglePlayerPassengerSeat(true, false, true, true, false, false, true, 4, true, seat) && seat == 3u);
		// 2-door sports car (Banshee, maxSeats=2, supportsRear=false): rear-left does NOT intercept; front-right -> seat 1.
		assert(!ResolveSinglePlayerPassengerSeat(true, false, false, true, false, false, true, 2, false, seat));
		assert(ResolveSinglePlayerPassengerSeat(true, false, true, true, false, false, true, 2, false, seat) && seat == 1u);
		// Story mission safety: unoccupied MISSION_VEHICLE front-right falls through to driver entry; rear door still allows passenger.
		assert(!ResolveSinglePlayerPassengerSeat(true, false, true, false, true, true, false, 4, true, seat));
		assert(ResolveSinglePlayerPassengerSeat(true, false, true, true, true, true, false, 4, true, seat) && seat == 3u);
		// Wrecked or 1-seat vehicles never board as passenger.
		assert(!ResolveSinglePlayerPassengerSeat(true, true, true, false, false, false, true, 4, true, seat));
		assert(!ResolveSinglePlayerPassengerSeat(true, false, true, false, false, false, true, 1, false, seat));
	}

	std::printf("  [PASS] V3-9 Passwords, Kick/Ban, Idle Timeout, Rate-Limit, Hot-Reload, Favorites & Zero-Trust Broker Relay\n");
}

void TestSoloArcadeOfflineControllers()
{
	SoloArcadeController solo;
	const Vec3 playerPos{ 892.0f, -426.0f, 15.0f };

	// 1. Story mission guard blocks every offline Solo Arcade mode safely.
	assert(!solo.StartWaveSurvival(ArenaMapId::LibertyCity, 1000u, true));
	assert(!solo.IsActive());
	assert(!solo.StartSideActivity(CoopActivityKind::Rampage, playerPos, 1000u, true));
	assert(!solo.IsActive());
	assert(!solo.StartStreetRace(ArenaMapId::Portland, RaceVehicleClass::Sports, 1u, 1000u, true));
	assert(!solo.IsActive());

	// 2. Offline Solo Wave Survival: spawn -> despawn retry -> clear wave 1 -> intermission -> wave 2 (Triads).
	assert(solo.StartWaveSurvival(ArenaMapId::Chinatown, 2000u, false));
	assert(solo.ActiveMode() == SoloArcadeMode::WaveSurvival);
	assert(solo.Wave().waveNumber == 1u);
	assert(solo.Wave().faction == WaveFaction::LeoneMob);
	std::vector<WaveEnemySpawnSpec> spawns;
	bool waveStarted = false, waveCleared = false;
	assert(solo.StepWave(2100u, playerPos, true, HostTier::DesktopPcvr, spawns, waveStarted, waveCleared));
	assert(!spawns.empty());
	const uint8_t totalW1 = solo.Wave().totalEnemies;
	// Returning one unstreamed spawn slot must allow replacement on next tick.
	assert(solo.RecordWaveEnemyDespawned());
	assert(solo.StepWave(2200u, playerPos, true, HostTier::DesktopPcvr, spawns, waveStarted, waveCleared));
	assert(spawns.size() == 1u);
	// Kill every enemy in Wave 1 -> wave clear bonus + intermission.
	uint32_t totalWaveCash = 0u;
	bool sawClear = false;
	for(uint8_t k = 0; k < totalW1; ++k){
		uint32_t cash = 0u;
		bool cleared = false;
		assert(solo.RecordWaveEnemyKilled(3000u + k * 100u, cash, cleared));
		totalWaveCash += cash;
		if(cleared) sawClear = true;
	}
	assert(sawClear);
	assert(solo.Wave().intermission);
	assert(totalWaveCash == static_cast<uint32_t>(totalW1) * 150u + 1000u);
	assert(!solo.FormatSummary(3500u).empty());
	// Advance past 8 s intermission -> Wave 2 (Triads)!
	assert(solo.StepWave(15000u, playerPos, true, HostTier::DesktopPcvr, spawns, waveStarted, waveCleared));
	assert(waveStarted);
	assert(solo.Wave().waveNumber == 2u);
	assert(solo.Wave().faction == WaveFaction::Triads);
	assert(solo.BestWaveReached() == 2u);
	solo.Stop();
	assert(!solo.IsActive());

	// 3. Offline Solo Side-Activities: Rampage (20 kills), Paramedic (pickup -> hospital), Firefighter.
	assert(solo.StartSideActivity(CoopActivityKind::Rampage, playerPos, 20000u, false));
	assert(solo.ActiveMode() == SoloArcadeMode::SideActivity);
	uint32_t rampCash = 0u;
	for(int k = 0; k < 20; ++k){
		uint32_t c = 0u;
		assert(solo.RecordSideActivityEvent(CoopActivityKind::Rampage, playerPos, 21000u + k * 200u, c));
		rampCash += c;
	}
	assert(rampCash == 20u * 150u + 5000u);
	assert(!solo.IsActive()); // Auto-completed!

	assert(solo.StartSideActivity(CoopActivityKind::Paramedic, playerPos, 30000u, false));
	const Vec3 pickupPos = solo.Activity().targetPos;
	const Vec3 hospPos = solo.Activity().dropoffPos;
	uint32_t medCash = 0u;
	assert(solo.StepSideActivity(31000u, pickupPos, true, true, medCash));
	assert(solo.Activity().carryingTarget);
	assert(solo.StepSideActivity(32000u, hospPos, true, true, medCash));
	assert(medCash == 350u);
	assert(solo.Activity().level == 2u);

	assert(solo.StartSideActivity(CoopActivityKind::Firefighter, playerPos, 40000u, false));
	uint32_t fireCash = 0u;
	assert(solo.RecordSideActivityEvent(CoopActivityKind::Firefighter, solo.Activity().targetPos, 41000u, fireCash));
	assert(fireCash == 400u);
	assert(solo.Activity().level == 2u);

	// 4. Offline Solo Street Race (1-lap Portland circuit -> checkpoint payouts + finish payout + elapsed time).
	assert(solo.StartStreetRace(ArenaMapId::Portland, RaceVehicleClass::Super, 1u, 50000u, false));
	assert(solo.ActiveMode() == SoloArcadeMode::StreetRace);
	const auto rs = solo.Race();
	assert(rs.checkpointCount >= 6u);
	uint32_t raceCash = 0u;
	bool finished = false;
	uint32_t rt = 51000u;
	for(uint8_t step = 0u; step < rs.checkpointCount; ++step){
		const uint8_t cpIdx = static_cast<uint8_t>((1u + step) % rs.checkpointCount);
		uint32_t c = 0u;
		bool cpHit = false, done = false;
		rt += 2000u;
		solo.StepStreetRace(rt, rs.checkpoints[cpIdx], true, true, 0u, c, cpHit, done);
		assert(cpHit);
		raceCash += c;
		if(done) finished = true;
	}
	assert(finished);
	assert(!solo.IsActive());
	assert(solo.LastRaceElapsedMs() > 0u);
	assert(raceCash == static_cast<uint32_t>(rs.checkpointCount) * 250u + 2500u);

	// 5. High-Star Evasion Decay (2*-6*) Singleplayer vs Multiplayer isolation + Quick-Snapshot transition state.
	{
		WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);
		WorldSession::singlePlayerHighStarEvasionDecay = false;
		WorldSession::allowHighStarEvasionDecay = false;
		assert(!WorldSession::AllowHighStarEvasionDecay()); // Default authentic GTA III (1* only)

		WorldSession::singlePlayerHighStarEvasionDecay = true;
		assert(WorldSession::AllowHighStarEvasionDecay()); // Enabled in Singleplayer

		// In Multiplayer, server policy overrides local Singleplayer preference!
		WorldSession::SetMode(WorldSession::EngineMode::MultiplayerClient);
		assert(!WorldSession::AllowHighStarEvasionDecay());
		WorldSession::allowHighStarEvasionDecay = true;
		assert(WorldSession::AllowHighStarEvasionDecay());
		// Disconnecting clears MP hooks without wiping the user's persistent SP preference.
		WorldSession::ClearDistributedClientHooks();
		assert(!WorldSession::allowHighStarEvasionDecay);
		assert(WorldSession::singlePlayerHighStarEvasionDecay);
		WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);
		assert(WorldSession::AllowHighStarEvasionDecay());
		WorldSession::singlePlayerHighStarEvasionDecay = false;

		SessionTransitionRequest qReq{};
		qReq.kind = SessionTransitionKind::RestoreQuickSnapshot;
		assert(qReq.Pending());
		assert(!qReq.EntersMultiplayer());
		qReq.Clear();
		assert(!qReq.Pending());

		// 6. Horizon-Locked Comfort Curb Ejection & Animated Drag-Out Recovery policy + Auto-Unflip persistence flags.
		const CurbDragRecoveryPolicy comfortOn = EvaluateCurbDragRecoveryPolicy(true);
		assert(comfortOn.lockHorizonCamera);
		assert(comfortOn.useAnimatedGetUp);
		assert(comfortOn.pullerPostHoldMs == 1250u);
		assert(comfortOn.keepPedUprightDuringSlide);

		const CurbDragRecoveryPolicy comfortOff = EvaluateCurbDragRecoveryPolicy(false);
		assert(!comfortOff.lockHorizonCamera);
		assert(!comfortOff.useAnimatedGetUp);
		assert(comfortOff.pullerPostHoldMs == 0u);
		assert(!comfortOff.keepPedUprightDuringSlide);

		assert(WorldSession::comfortCurbDragRecovery); // Default ON for VR comfort
		assert(!WorldSession::singlePlayerAutoUnflipCar); // Default OFF for classic GTA III burn
		WorldSession::ClearDistributedClientHooks();
		assert(WorldSession::comfortCurbDragRecovery); // Must survive MP disconnect!
	}

	std::printf("  [PASS] Singleplayer Backports #2-#8: Solo Arcade, Evasion Decay, Quick-Snapshot, Comfort Curb/Drag Recovery & Auto-Unflip\n");
}

void TestPlayerAvatarCatalogAndMultiplayerSync()
{
	// 1. Validate PlayerAvatarCatalog uniqueness, hand profiles, and special-char resolution.
	assert(PlayerAvatar::kAvatarRosterCount >= 40);
	for(int i = 0; i < PlayerAvatar::kAvatarRosterCount; ++i){
		const auto &e = PlayerAvatar::GetAvatarEntry(i);
		assert(e.displayName != nullptr && e.displayName[0] != '\0');
		assert(PlayerAvatar::FindAvatarById(e.avatarId) == &e);
		for(int j = i + 1; j < PlayerAvatar::kAvatarRosterCount; ++j)
			assert(PlayerAvatar::GetAvatarEntry(j).avatarId != e.avatarId);
	}
	const auto claudeHand = PlayerAvatar::ResolveHandAppearance(PlayerAvatar::kMiPlayer, "player");
	assert(claudeHand.useClaudeAlbedo && !claudeHand.gloved && claudeHand.meshClass == PlayerAvatar::HandMeshClass::Male);
	const auto swatHand = PlayerAvatar::ResolveHandAppearance(PlayerAvatar::kMiSwat, nullptr);
	assert(!swatHand.useClaudeAlbedo && swatHand.gloved && swatHand.scaleX > 1.0f);
	const auto femaleHand = PlayerAvatar::ResolveHandAppearance(PlayerAvatar::kMiFemale01, nullptr);
	assert(!femaleHand.useClaudeAlbedo && femaleHand.meshClass == PlayerAvatar::HandMeshClass::Female && femaleHand.scaleZ < 0.9f);
	const auto asukaHand = PlayerAvatar::ResolveHandAppearance(PlayerAvatar::kMiSpecial01, "asuka");
	assert(asukaHand.meshClass == PlayerAvatar::HandMeshClass::Female && asukaHand.scaleZ < 0.9f);
	const auto eightHand = PlayerAvatar::ResolveHandAppearance(PlayerAvatar::kMiSpecial01, "eight");
	assert(eightHand.meshClass == PlayerAvatar::HandMeshClass::Male && eightHand.tintR < 0.6f);
	const auto ctWomHand = PlayerAvatar::ResolveHandAppearance(47, nullptr);
	assert(ctWomHand.meshClass == PlayerAvatar::HandMeshClass::Female);

	// 2. Verify WorldSession::ScopedSaveAvatarGuard & NotifyAfterLoad callbacks fire in exact order.
	static int beforeSaveCalls = 0, afterSaveCalls = 0, afterLoadCalls = 0;
	beforeSaveCalls = afterSaveCalls = afterLoadCalls = 0;
	WorldSession::onBeforeSave = [](){ ++beforeSaveCalls; };
	WorldSession::onAfterSave  = [](){ ++afterSaveCalls; };
	WorldSession::onAfterLoad  = [](){ ++afterLoadCalls; };
	{
		WorldSession::ScopedSaveAvatarGuard guard;
		assert(beforeSaveCalls == 1 && afterSaveCalls == 0);
	}
	assert(afterSaveCalls == 1);
	WorldSession::NotifyAfterLoad();
	assert(afterLoadCalls == 1);
	WorldSession::onBeforeSave = nullptr;
	WorldSession::onAfterSave = nullptr;
	WorldSession::onAfterLoad = nullptr;

	// 3. Verify live multiplayer PlayerAvatarSync broadcast AND automatic sync to late-joining peers.
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 12, 2, 0, 0xA7A7u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::LibertyCity;
	cfg.manifest.protocolVersion = kProtocolVersion;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x7171u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	SessionManifest m = cfg.manifest;
	m.hostTier = HostTier::DesktopPcvr;
	NetClientSession c0(m, "Alice", std::make_unique<LoopbackSimTransport>(hub), 0x101u);
	NetClientSession c1(m, "Bob",   std::make_unique<LoopbackSimTransport>(hub), 0x202u);
	assert(c0.Connect("127.0.0.1", server.BoundPort()));
	assert(c1.Connect("127.0.0.1", server.BoundPort()));

	uint32_t nowMs = 0;
	auto pump = [&](int ticks, NetClientSession *optC2 = nullptr) {
		for(int t = 0; t < ticks; ++t){
			nowMs += 33;
			server.Step(nowMs);
			c0.Step(nowMs);
			c1.Step(nowMs);
			if(optC2) optC2->Step(nowMs);
		}
	};
	pump(20);
	assert(c0.GetState() == NetClientSession::State::Connected);
	assert(c1.GetState() == NetClientSession::State::Connected);

	// Alice picks SWAT (id 2), Bob picks Asuka (id 28).
	assert(c0.SendPlayerAvatarSync(2u));
	assert(c1.SendPlayerAvatarSync(28u));
	pump(10);
	assert(c1.GetPlayerAvatarId(c0.LocalPlayerId()) == 2u);
	assert(c0.GetPlayerAvatarId(c1.LocalPlayerId()) == 28u);

	// Carol joins late -> must automatically receive both Alice's and Bob's avatar IDs after ServerWelcome!
	NetClientSession c2(m, "Carol", std::make_unique<LoopbackSimTransport>(hub), 0x303u);
	assert(c2.Connect("127.0.0.1", server.BoundPort()));
	pump(25, &c2);
	assert(c2.GetState() == NetClientSession::State::Connected);
	assert(c2.GetPlayerAvatarId(c0.LocalPlayerId()) == 2u);
	assert(c2.GetPlayerAvatarId(c1.LocalPlayerId()) == 28u);

	std::printf("  [PASS] PlayerAvatarCatalog, SaveAvatarGuard & Multiplayer PlayerAvatarSync (live + late join)\n");
}

} // namespace

int main()
{
	std::printf("Running test-net-v3-distributed...\n");
	TestReplicaRangeAndUnbuiltSpotGuard();
	TestAmbientCreditScheduler();
	TestAdoptionStatusAndCopHandoverPolicies();
	TestPlanWantedAndSharedDeadlockPrevention();
	TestThreeClientV3DistributedLoopback();
	TestV3Phase4CustodianCombatAndLocoSync();
	TestV3Phase5PoliceWantedResprayBribeAndHeli();
	TestV37CompetitiveAndWaveLifecycle();
	TestV37bModeIdentityAndNewArenas();
	TestV37cStagingTeamBalanceAndCrewSeats();
	TestV37dRaceLoopsIslandBoxesAndCopsCrooksCaptain();
	TestV37fP0IntegrityAndOvertime();
	TestV37gP1PolishAndReplication();
	TestV37hP1RaceAndCarrierVehicleRules();
	TestV37iP2ConfigParityAndRaceClasses();
	TestV38SpatialVoiceCoopRadioAndCarRadioSync();
	TestV310OpenWorldActivitiesAndInfra();
	TestV39WanRelayOpsAndFavorites();
	TestSoloArcadeOfflineControllers();
	TestPlayerAvatarCatalogAndMultiplayerSync();
	std::printf("test-net-v3-distributed PASS\n");
	return 0;
}
