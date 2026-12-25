#include "NetCoordinator.h"
#include "NetDistributedWorld.h"
#include "NetMatchRules.h"
#include "NetSpawnResolver.h"
#include "NetWantedEscalation.h"
#include "client/FlatVrRigInput.h"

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

	// Immediate follow-up shot during 3 s spawn protection must be rejected!
	const Vec3 respawnPos = c1.ReceivedDamageEvents().back().respawnPos;
	r1.rootPos = respawnPos;
	for(int i = 0; i < 4; ++i){
		r1.tickSeq = static_cast<uint16_t>(20 + i);
		c1.SendVrRigSnapshot(r1);
		pump(1);
	}
	DamageClaim spawnCamp = headShot;
	spawnCamp.clientShotServerTimeMs = t;
	spawnCamp.rayOrigin = { respawnPos.x - 5.0f, respawnPos.y, r1.WorldHeadCenter().z };
	assert(c0.SendDamageClaim(spawnCamp));
	pump(4);
	assert(c1.ReceivedDamageEvents().size() == evCountAfterKill1); // Blocked by spawn protection!

	// Fighter1 fires a weapon -> clears spawn protection immediately -> second headshot reaches killLimit=2 -> PostMatch!
	assert(c1.SendWeaponFire(2u, 1u, respawnPos, { -1.0f, 0.0f, 0.0f }, respawnPos, false, t));
	pump(3);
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
	assert(objCtrl.State().checkpointCount == 6u);
	assert(std::fabs(objCtrl.State().checkpoints[0].x - 892.75f) < 1.0f);
	objCtrl.Reset(GameModeId::FenTy7_Domination, ArenaMapId::Staunton);
	assert(std::fabs(objCtrl.State().domZonePos[1].x - 96.8f) < 1.0f);
	objCtrl.Reset(GameModeId::CopsAndCrooks, ArenaMapId::Shoreside);
	assert(std::fabs(objCtrl.State().getawayPos.x - (-1255.0f)) < 1.0f);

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
	std::printf("test-net-v3-distributed PASS\n");
	return 0;
}
