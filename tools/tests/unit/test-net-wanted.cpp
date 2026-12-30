#include "NetCoordinator.h"
#include "NetWantedEscalation.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>
#include <vector>

using namespace lcvr::net;

namespace {

void TestForceProfilesAndModels()
{
	// Verify classification & service health helpers
	assert(IsPoliceVehicleModelId(kModelPolice));
	assert(IsPoliceVehicleModelId(kModelEnforcer));
	assert(IsPoliceVehicleModelId(kModelFbiCar));
	assert(IsPoliceVehicleModelId(kModelBarracks));
	assert(IsPoliceVehicleModelId(kModelRhino));
	assert(!IsPoliceVehicleModelId(kModelAmbulance));

	assert(IsEmergencyServiceVehicleModelId(kModelAmbulance));
	assert(IsEmergencyServiceVehicleModelId(kModelFiretruck));
	assert(!IsEmergencyServiceVehicleModelId(kModelPolice));

	assert(IsPolicePedModelId(kModelCop));
	assert(IsPolicePedModelId(kModelSwat));
	assert(IsPolicePedModelId(kModelFbi));
	assert(IsPolicePedModelId(kModelArmy));
	assert(IsEmergencyServicePedModelId(kModelMedic));
	assert(IsEmergencyServicePedModelId(kModelFireman));

	assert(DriverModelForServiceVehicle(kModelPolice) == kModelCop);
	assert(DriverModelForServiceVehicle(kModelEnforcer) == kModelSwat);
	assert(DriverModelForServiceVehicle(kModelFbiCar) == kModelFbi);
	assert(DriverModelForServiceVehicle(kModelRhino) == kModelArmy);
	assert(DriverModelForServiceVehicle(kModelAmbulance) == kModelMedic);
	assert(DriverModelForServiceVehicle(kModelFiretruck) == kModelFireman);

	assert(InitialHealthForServiceVehicle(kModelRhino) == 2500u);
	assert(InitialHealthForServiceVehicle(kModelEnforcer) == 1400u);
	assert(InitialHealthForServiceVehicle(kModelFiretruck) == 1400u);
	assert(InitialHealthForServiceVehicle(kModelPolice) == 1000u);

	// 0 stars -> no police
	const WantedForceProfile p0 = ComputeWantedForceProfile(0, HostTier::DesktopPcvr);
	assert(p0.pursuitVehicles == 0 && p0.onFootOfficers == 0 && !p0.roadblockEnabled && !p0.helicopterEnabled);

	// 1 star -> Cop + Bat, no roadblock, no heli
	const WantedForceProfile p1 = ComputeWantedForceProfile(1, HostTier::DesktopPcvr);
	assert(p1.primaryVehicleModel == kModelPolice && p1.officerModel == kModelCop && p1.officerWeaponType == kWeaponBat);
	assert(!p1.roadblockEnabled && !p1.helicopterEnabled);

	// 2 stars -> Cop + Colt45
	const WantedForceProfile p2 = ComputeWantedForceProfile(2, HostTier::DesktopPcvr);
	assert(p2.officerWeaponType == kWeaponColt45 && !p2.roadblockEnabled && !p2.helicopterEnabled);

	// 3 stars -> Roadblock + Police Helicopter activate
	const WantedForceProfile p3 = ComputeWantedForceProfile(3, HostTier::DesktopPcvr);
	assert(p3.roadblockEnabled && p3.helicopterEnabled && p3.roadblockVehicleModel == kModelPolice);

	// 4 stars -> SWAT Enforcer + Uzi
	const WantedForceProfile p4 = ComputeWantedForceProfile(4, HostTier::DesktopPcvr);
	assert(p4.heavyVehicleModel == kModelEnforcer && p4.officerModel == kModelSwat && p4.officerWeaponType == kWeaponUzi);
	assert(p4.heavyVehicles == 1 && p4.roadblockVehicleModel == kModelEnforcer);

	// 5 stars -> FBI Kuruma + AK47
	const WantedForceProfile p5 = ComputeWantedForceProfile(5, HostTier::DesktopPcvr);
	assert(p5.primaryVehicleModel == kModelFbiCar && p5.officerModel == kModelFbi && p5.officerWeaponType == kWeaponAk47);

	// 6 stars -> Army Rhino + Barracks + M16; Standalone tier uses compact caps
	const WantedForceProfile p6Pc = ComputeWantedForceProfile(6, HostTier::DesktopPcvr);
	const WantedForceProfile p6Quest = ComputeWantedForceProfile(6, HostTier::StandaloneHeadset);
	assert(p6Pc.primaryVehicleModel == kModelBarracks && p6Pc.heavyVehicleModel == kModelRhino);
	assert(p6Pc.officerModel == kModelArmy && p6Pc.officerWeaponType == kWeaponM16);
	assert(p6Pc.heavyVehicles == 2 && p6Quest.heavyVehicles == 1);
	assert(p6Quest.onFootOfficers < p6Pc.onFootOfficers);

	std::printf("  [PASS] 1-6 star wanted force escalation profiles & device-tier budgets\n");
}

void TestRoadblockLayoutGeometry()
{
	const Vec3 center{ 100.0f, 200.0f, 15.0f };
	// Road heading north (+Y): yaw = 0 -> forward=(0,1), right=(1,0)
	const RoadblockLayout rb = ComputeRoadblockLayout(center, 0.0f);

	// Vehicles parked symmetrically left/right of road center and perpendicular (+pi/2, -pi/2)
	assert(std::fabs(rb.vehicles[0].position.x - 96.9f) < 0.05f);
	assert(std::fabs(rb.vehicles[1].position.x - 103.1f) < 0.05f);
	assert(std::fabs(rb.vehicles[0].position.y - 200.0f) < 0.05f);
	assert(std::fabs(rb.vehicles[1].position.y - 200.0f) < 0.05f);
	assert(std::fabs(rb.vehicles[0].yawRad - 1.5707963f) < 0.01f);
	assert(std::fabs(rb.vehicles[1].yawRad + 1.5707963f) < 0.01f);

	// Officers stand behind the roadblock (+Y) facing oncoming player (yaw = pi)
	assert(rb.officers[0].position.y > center.y + 2.0f);
	assert(rb.officers[1].position.y > center.y + 2.0f);
	assert(std::fabs(rb.officers[0].yawRad - 3.14159265f) < 0.01f);
	assert(std::fabs(rb.officers[1].yawRad - 3.14159265f) < 0.01f);

	std::printf("  [PASS] Perpendicular roadblock geometry & officer cover positioning\n");
}

void TestCrimeHeatAndEvasionDecay()
{
	WantedCrimeTracker tracker;
	uint8_t stars = 0;

	// Killing a civilian crosses 1 star (45 >= 40)
	assert(tracker.RecordCrime(0, CrimeKind::CivilianKilled, 6, 1000, stars));
	assert(stars == 1u);

	// Killing a police officer escalates further (45 + 120 = 165 -> 2 stars)
	assert(tracker.RecordCrime(0, CrimeKind::PoliceKilled, 6, 2000, stars));
	assert(stars == 2u);

	// Max wanted cap honored (cap=3)
	for(int i = 0; i < 10; ++i)
		tracker.RecordCrime(0, CrimeKind::PoliceKilled, 3, 3000 + i * 100, stars);
	assert(stars == 3u);

	// Police sight resets evasion timer -> no decay yet
	tracker.MarkPoliceSight(0, 20000);
	assert(!tracker.StepEvasionDecay(0, 45000, stars));
	assert(stars == 3u);

	// After 36 s out of sight -> decays from 3 -> 2
	assert(tracker.StepEvasionDecay(0, 56500, stars));
	assert(stars == 2u);

	// Clear on death -> 0 stars
	tracker.ClearPlayer(0);
	assert(tracker.GetStars(0) == 0u);

	std::printf("  [PASS] Crime heat escalation, max-star cap, police sight & evasion decay\n");
}

void TestPoliceHeliCodecAndLifecycle()
{
	// 1. Wire Encode/Decode round-trip + NaN rejection (including 2-slot CHeli, spotlight intensity & rotorAngle)
	NetPoliceHeliState hs{};
	hs.heliSlot = 1;
	hs.phase = HELI_PHASE_ACTIVE;
	hs.targetPlayerId = 2;
	hs.flags = HELI_FLAG_SPOTLIGHT | HELI_FLAG_FIRING;
	hs.heliId = 7;
	hs.health = 550;
	hs.maxHealth = 700;
	hs.position = { 892.5f, -425.25f, 44.0f };
	hs.velocity = { 6.5f, -4.2f, 0.5f };
	hs.yawRad = 1.25f;
	hs.pitchRad = -0.15f;
	hs.rollRad = 0.22f;
	hs.spotlightTarget = { 900.0f, -420.0f, 15.0f };
	hs.searchLightIntensity = 0.85f;
	hs.rotorAngle = 2.4f;

	ByteWriter w;
	hs.Encode(w);
	NetPoliceHeliState dec{};
	ByteReader r(w.Buffer().data(), w.Size());
	assert(dec.Decode(r));
	assert(dec.heliSlot == 1u && dec.phase == HELI_PHASE_ACTIVE && dec.heliId == 7 && dec.health == 550);
	assert(dec.SpotlightOn() && dec.FiringGuns());
	assert(std::fabs(dec.position.x - 892.5f) < 0.001f);
	assert(std::fabs(dec.spotlightTarget.y - (-420.0f)) < 0.001f);
	assert(std::fabs(dec.searchLightIntensity - 0.85f) < 0.001f);
	assert(std::fabs(dec.rotorAngle - 2.4f) < 0.001f);

	// NaN rejection
	NetPoliceHeliState bad = hs;
	bad.position.x = std::numeric_limits<float>::quiet_NaN();
	ByteWriter bw;
	bad.Encode(bw);
	ByteReader br(bw.Buffer().data(), bw.Size());
	assert(!dec.Decode(br));

	// 2. Controller lifecycle: spawn at 3*, orbit & fire burst, smoking <= 40%, crash spiral -> explosion -> respawn cooldown
	PoliceHeliController ctrl;
	const Vec3 target{ 900.0f, -420.0f, 15.0f };
	// Below 3 stars: stays inactive
	ctrl.Step(false, 2, 0, target, 15.0f, 0.033f, 1000);
	assert(!ctrl.IsActive());

	// 3 stars: spawns active helicopter
	ctrl.Step(true, 3, 0, target, 15.0f, 0.033f, 1000);
	assert(ctrl.IsActive());
	assert(ctrl.State().phase == HELI_PHASE_ACTIVE);
	const uint16_t hid = ctrl.State().heliId;
	assert(hid >= 1u);

	// Step for 6 seconds -> moves closer and fires at least one burst
	bool sawBurst = false;
	uint32_t nowMs = 1000;
	for(int i = 0; i < 200; ++i){
		nowMs += 33;
		const auto ev = ctrl.Step(true, 4, 0, target, 15.0f, 0.033f, nowMs);
		if(ev.fireBurst){
			sawBurst = true;
			assert(ev.burstTargetPlayerId == 0);
		}
	}
	assert(sawBurst);

	// Apply damage below 40% -> HELI_PHASE_SMOKING
	assert(ctrl.ApplyDamage(hid, 600, nowMs));
	assert(ctrl.State().phase == HELI_PHASE_SMOKING);
	// Wrong heliId ignored
	assert(!ctrl.ApplyDamage(hid + 99, 500, nowMs));

	// Lethal damage -> HELI_PHASE_CRASHING
	assert(ctrl.ApplyDamage(hid, 400, nowMs));
	assert(ctrl.State().phase == HELI_PHASE_CRASHING);

	// Spiral descent hits ground -> explosion & despawn
	bool sawExplosion = false;
	for(int i = 0; i < 140; ++i){
		nowMs += 33;
		const auto ev = ctrl.Step(true, 4, 0, target, 15.0f, 0.033f, nowMs);
		if(ev.crashedExplosion){
			sawExplosion = true;
			break;
		}
	}
	assert(sawExplosion);
	assert(!ctrl.IsActive());

	// During 18 s cooldown -> does not respawn immediately
	ctrl.Step(true, 4, 0, target, 15.0f, 0.033f, nowMs + 5000);
	assert(!ctrl.IsActive());
	// After cooldown -> respawns with incremented heliId
	ctrl.Step(true, 4, 0, target, 15.0f, 0.033f, nowMs + PoliceHeliController::kRespawnCooldownMs + 500);
	assert(ctrl.IsActive() && ctrl.State().heliId == hid + 1u);

	std::printf("  [PASS] Police helicopter codec, orbit, gunfire bursts, damage smoking, crash explosion & cooldown\n");
}

void TestEmergencyDispatchScheduler()
{
	EmergencyDispatchScheduler sched;

	// Ambulance queued on ped death
	assert(sched.QueueAmbulance({ 900.0f, -420.0f, 15.0f }, 42, 1000, 0, HostTier::DesktopPcvr));
	assert(sched.PendingCount() == 1u);
	// Blocked by 20 s cooldown
	assert(!sched.QueueAmbulance({ 960.0f, -420.0f, 15.0f }, 43, 5000, 0, HostTier::DesktopPcvr));
	// Blocked by Standalone cap (1) when 1 is active
	assert(!sched.QueueAmbulance({ 960.0f, -420.0f, 15.0f }, 44, 30000, 1, HostTier::StandaloneHeadset));
	// Allowed on PCVR when 1 active and cooldown elapsed
	assert(sched.QueueAmbulance({ 960.0f, -420.0f, 15.0f }, 44, 30000, 1, HostTier::DesktopPcvr));

	// Firetruck queued on fire/explosion
	assert(sched.QueueFiretruck({ 880.0f, -430.0f, 15.0f }, 2000, 0, HostTier::DesktopPcvr));
	// Blocked by 22 s cooldown
	assert(!sched.QueueFiretruck({ 990.0f, -430.0f, 15.0f }, 10000, 0, HostTier::DesktopPcvr));

	EmergencyDispatchRequest req{};
	assert(sched.PopNext(req) && req.kind == EmergencyServiceKind::Ambulance && req.targetPedNetId == 42);
	assert(sched.PopNext(req) && req.kind == EmergencyServiceKind::Ambulance && req.targetPedNetId == 44);
	assert(sched.PopNext(req) && req.kind == EmergencyServiceKind::Firetruck);
	assert(!sched.PopNext(req));

	std::printf("  [PASS] Emergency dispatch scheduler (Ambulance & Firetruck cooldowns, caps & dedup)\n");
}

void TestLiveEnetWantedHeliAndEmergencyLoopback()
{
	CoordinatorConfig cfg{};
	cfg.port = 0;
	cfg.serverName = "WantedEscalationTest";
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::RedLight;
	cfg.manifest.traffic = TrafficDensityMode::Normal;
	cfg.manifest.wanted = WantedPolicy::SharedCoop;
	cfg.manifest.maxWantedStars = 6;
	cfg.deterministicCryptoSeed = 0x5511u;

	NetCoordinator server(cfg, CreateEnetUdpTransport());
	assert(server.Start());
	const uint16_t port = server.BoundPort();

	SessionManifest m0 = cfg.manifest;
	NetClientSession c0(m0, "PlayerZero", CreateEnetUdpTransport(), 0x6611u);
	assert(c0.Connect("127.0.0.1", port));

	uint32_t nowMs = 0;
	auto pump = [&](int ticks) {
		for(int i = 0; i < ticks; ++i){
			nowMs += 33;
			server.Step(nowMs);
			c0.Step(nowMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
	};
	pump(25);
	assert(c0.GetState() == NetClientSession::State::Connected);
	const uint8_t p0 = c0.LocalPlayerId();

	// Place player in Red Light District so AOI includes nearby spawned entities
	NetVrRigSnapshot r0{};
	r0.rootPos = { 895.0f, -425.0f, 15.0f };
	c0.SendVrRigSnapshot(r0);
	pump(10);

	// 1. Server spawns a Rhino tank -> verify 2500 HP seeded automatically
	const uint16_t rhinoId = server.ServerSpawnWorldEntity(NetEntityKind::Vehicle, kModelRhino, { 905.0f, -425.0f, 15.0f });
	assert(rhinoId != kInvalidEntityId);
	const ManagedNetEntity *rhinoEnt = server.Ownership().Find(rhinoId);
	assert(rhinoEnt != nullptr && rhinoEnt->health == 2500u);

	// 2. Crime recording -> SharedCoop wanted escalation replicated to client
	server.ServerRecordCrime(p0, CrimeKind::PoliceKilled, nowMs);
	server.ServerRecordCrime(p0, CrimeKind::PoliceKilled, nowMs); // 240 heat -> 3 stars
	pump(12);
	assert(server.SharedWantedStars() == 3u);
	assert(c0.EffectiveWantedStars() == 3u);

	// 3. Dual-slot Police Helicopter state broadcast (slot 0 & slot 1) + shoot-down damage event
	NetPoliceHeliState hs{};
	hs.heliSlot = 0;
	hs.phase = HELI_PHASE_ACTIVE;
	hs.heliId = 3;
	hs.targetPlayerId = p0;
	hs.flags = HELI_FLAG_SPOTLIGHT;
	hs.health = 700;
	hs.maxHealth = 700;
	hs.position = { 910.0f, -410.0f, 45.0f };
	hs.spotlightTarget = r0.rootPos;
	hs.searchLightIntensity = 0.92f;
	server.ServerBroadcastPoliceHeli(hs, true);

	NetPoliceHeliState hs2 = hs;
	hs2.heliSlot = 1;
	hs2.heliId = 4;
	hs2.position = { 870.0f, -440.0f, 52.0f };
	server.ServerBroadcastPoliceHeli(hs2, true);
	pump(10);
	assert(c0.HasPoliceHeliState(0) && c0.HasPoliceHeliState(1));
	assert(c0.CurrentPoliceHeliState(0).heliId == 3 && c0.CurrentPoliceHeliState(1).heliId == 4);
	assert(c0.CurrentPoliceHeliState(0).SpotlightOn());

	assert(c0.SendPoliceHeliDamage(4, 180, kWeaponM16));
	pump(10);
	PoliceHeliDamageEvent hd{};
	assert(server.PopServerPoliceHeliDamageEvent(hd));
	assert(hd.attackerPlayerId == p0 && hd.heliId == 4 && hd.damageAmount == 180 && hd.weaponType == kWeaponM16);

	// 3b. Native NPC weapon fire broadcast carries exact shooterEntityId & aligned wire flags for 3D gunfire audio!
	server.ServerBroadcastNpcWeaponFire(
		kWeaponAk47, { 902.0f, -422.0f, 15.5f }, { -1.0f, 0.0f, 0.0f },
		{ 895.0f, -425.0f, 15.5f }, true, nowMs, 123u, WEAPON_HIT_PLAYER);
	pump(10);
	WeaponFireNotification rxNpcFire{};
	bool sawNpcFire = false;
	while(c0.PopWeaponFireEvent(rxNpcFire)){
		if(rxNpcFire.shooterPlayerId == kServerWorldOwnerId && rxNpcFire.shooterEntityId == 123u){
			assert(rxNpcFire.weaponType == kWeaponAk47);
			assert(rxNpcFire.hasImpact && rxNpcFire.hitKind == WEAPON_HIT_PLAYER);
			assert(std::fabs(rxNpcFire.muzzlePos.x - 902.0f) < 0.01f);
			sawNpcFire = true;
		}
	}
	assert(sawNpcFire);

	// 4. WaterCannon & HeliTracer WorldEffects replicated cleanly
	WorldEffectNotification water{};
	water.kind = WorldEffectKind::WaterCannon;
	water.modelId = kModelFiretruck;
	water.position = { 900.0f, -420.0f, 17.5f };
	water.direction = { 12.0f, 0.0f, -1.5f };
	water.magnitude = 1.0f;
	server.ServerBroadcastWorldEffect(water);

	WorldEffectNotification tracer{};
	tracer.kind = WorldEffectKind::HeliTracer;
	tracer.position = { 910.0f, -410.0f, 44.0f };
	tracer.direction = { 895.0f, -425.0f, 15.0f };
	tracer.magnitude = 1.0f;
	server.ServerBroadcastWorldEffect(tracer);
	pump(10);

	bool sawWater = false;
	bool sawTracer = false;
	WorldEffectNotification rxFx{};
	while(c0.PopWorldEffectEvent(rxFx)){
		if(rxFx.kind == WorldEffectKind::WaterCannon) sawWater = true;
		if(rxFx.kind == WorldEffectKind::HeliTracer) sawTracer = true;
	}
	assert(sawWater && sawTracer);

	// 5. Paramedic CPR ped revive -> dead ped restored to 100 HP & broadcast to client
	const uint16_t pedId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 31, { 898.0f, -425.0f, 15.0f });
	assert(pedId != kInvalidEntityId);
	pump(10);
	assert(server.ServerApplyWorldEntityDamage(pedId, 200, kWeaponColt45, p0, nowMs));
	pump(10);
	const ManagedNetEntity *deadPed = server.Ownership().Find(pedId);
	assert(deadPed != nullptr && deadPed->destroyed);

	// Drain kill event on client
	WorldEntityDamageEvent dEv{};
	while(c0.PopWorldEntityDamageEvent(dEv)) {}

	server.ServerExtendEntityDespawn(pedId, nowMs + 40000);
	assert(server.ServerRevivePedEntity(pedId, 100));
	pump(10);
	const ManagedNetEntity *revivedPed = server.Ownership().Find(pedId);
	assert(revivedPed != nullptr && !revivedPed->destroyed && revivedPed->health == 100u);

	bool sawRevive = false;
	while(c0.PopWorldEntityDamageEvent(dEv)){
		if(dEv.entityId == pedId && !dEv.destroyed && dEv.remainingHealth == 100u)
			sawRevive = true;
	}
	assert(sawRevive);

	// 6. Remote teammate shoots P0's Police Helicopter -> server relays PoliceHeliDamage back to P0!
	NetClientSession c1(m0, "PlayerOne", CreateEnetUdpTransport(), 0x7711u);
	assert(c1.Connect("127.0.0.1", port));
	for(int i = 0; i < 25; ++i){
		nowMs += 33;
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	assert(c1.GetState() == NetClientSession::State::Connected);
	const uint8_t p1 = c1.LocalPlayerId();
	assert(c1.SendPoliceHeliDamage(3, 140, kWeaponM16));
	for(int i = 0; i < 12; ++i){
		nowMs += 33;
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(4));
	}
	PoliceHeliDamageEvent rxHeliDmg{};
	assert(c0.PopPoliceHeliDamageEvent(rxHeliDmg));
	assert(rxHeliDmg.attackerPlayerId == p1 && rxHeliDmg.heliId == 3 &&
	       rxHeliDmg.damageAmount == 140 && rxHeliDmg.weaponType == kWeaponM16);
	c1.Disconnect();

	std::printf("  [PASS] Live ENet Milestone #8 loopback (wanted heat, Rhino HP, Police Heli + remote damage relay, WaterCannon/HeliTracer, CPR revive)\n");
}

} // namespace

int main()
{
	std::printf("Running Milestone #8 wanted escalation & emergency services tests...\n");
	TestForceProfilesAndModels();
	TestRoadblockLayoutGeometry();
	TestCrimeHeatAndEvasionDecay();
	TestPoliceHeliCodecAndLifecycle();
	TestEmergencyDispatchScheduler();
	TestLiveEnetWantedHeliAndEmergencyLoopback();
	std::printf("All Milestone #8 wanted escalation tests PASSED.\n");
	return 0;
}
