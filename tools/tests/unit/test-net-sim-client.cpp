#include "NetCoordinator.h"
#include "NetMultiAnchor.h"
#include "NetSimClient.h"
#include "client/FlatVrRigInput.h"
#include "client/NetClientTransition.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

using namespace lcvr::net;

namespace {

void TestHeadsetPovCameraAndHandProjection()
{
	NetVrRigSnapshot rig{};
	rig.rootPos = { 1025.0f, -690.0f, 15.9f };
	rig.bodyYawRad = 0.0f; // Facing +Y
	rig.crouchFraction = 0.5f;
	rig.headLocalOffset = { 0.05f, 0.10f, 0.0f };
	rig.headRot = sim_math::YawPitchQuat(0.0f, 0.0f);
	rig.rightHand.localPos = { 0.20f, 0.45f, 1.35f };
	rig.rightHand.localRot = sim_math::YawPitchQuat(0.0f, 0.0f);
	rig.rightHand.propKind = VrHandPropKind::Weapon;
	rig.rightHand.weaponType = 2;

	const SimulatedHmdCamera hmd = ComputeSimulatedHeadsetCamera(rig, 96.0f);
	// Expected eye Z (pelvis-relative): 15.9 + (0.64 - 0.42 * 0.5) = 16.33
	assert(std::fabs(hmd.eyePos.x - 1025.05f) < 1e-3f);
	assert(std::fabs(hmd.eyePos.y - (-689.90f)) < 1e-3f);
	assert(std::fabs(hmd.eyePos.z - 16.33f) < 1e-3f);
	assert(hmd.forward.y > 0.999f);

	const WorldHandVisual gun = ComputeWorldHandVisual(rig, 1);
	assert(gun.propKind == VrHandPropKind::Weapon);
	assert(gun.aimDir.y > 0.999f);

	// Project a point straight ahead 10 m into a single 1280x720 viewport AND right half of side-by-side.
	const Vec3 ahead{ hmd.eyePos.x, hmd.eyePos.y + 10.0f, hmd.eyePos.z };
	float sx = 0, sy = 0, depth = 0;
	assert(ProjectWorldToViewport(hmd, ahead, 0.0f, 0.0f, 1280.0f, 720.0f, sx, sy, depth));
	assert(std::fabs(sx - 640.0f) < 1.0f && std::fabs(sy - 360.0f) < 1.0f && std::fabs(depth - 10.0f) < 0.05f);

	assert(ProjectWorldToViewport(hmd, ahead, 640.0f, 0.0f, 640.0f, 720.0f, sx, sy, depth));
	assert(std::fabs(sx - 960.0f) < 1.0f && std::fabs(sy - 360.0f) < 1.0f);

	// Point behind the headset MUST NOT project.
	const Vec3 behind{ hmd.eyePos.x, hmd.eyePos.y - 5.0f, hmd.eyePos.z };
	assert(!ProjectWorldToViewport(hmd, behind, 0.0f, 0.0f, 1280.0f, 720.0f, sx, sy, depth));

	std::printf("  [PASS] Simulated Headset 6DoF POV camera, world hand pose, and single/dual viewport projection\n");
}

void TestVrPuppetControllerMovementAimAndClaims()
{
	VrPuppetController puppet;
	puppet.Reset({ 1025.0f, -690.0f, 15.92f }, 0.0f);

	// Walk forward + aim down sights + fire
	VrPuppetInputs in{};
	in.moveForward = 1.0f;
	in.sprint = true;
	in.aimHeld = true;
	in.firePressed = true;
	in.fireHeld = true;
	const NetVrRigSnapshot snap = puppet.Step(in, 0.1f, ArenaMapId::Portland, nullptr);
	assert(snap.rootPos.y > -689.5f);
	assert((snap.postureFlags & VR_POSTURE_SPRINTING) != 0);
	assert((snap.postureFlags & VR_POSTURE_LASER_ON) != 0);
	assert((snap.postureFlags & VR_POSTURE_SCOPE_AIM) != 0);
	assert(snap.rightHand.propKind == VrHandPropKind::Weapon);
	assert(snap.rightHand.trigger > 0.9f);

	// Place a remote target directly along right-hand barrel ray and verify DamageClaim generation.
	const WorldHandVisual gun = ComputeWorldHandVisual(snap, 1);
	NetVrRigSnapshot targetRig{};
	targetRig.rootPos = {
		gun.worldPos.x + gun.aimDir.x * 18.0f,
		gun.worldPos.y + gun.aimDir.y * 18.0f,
		gun.worldPos.z + gun.aimDir.z * 18.0f - kStandingPelvisToEyeZ
	};
	DamageClaim claim{};
	assert(puppet.BuildShotClaim(1000u, { { 2u, targetRig } }, claim));
	assert(claim.targetPlayerId == 2u);

	// Driving mode swaps hands to SteeringWheel props.
	puppet.SetVehicleState(true, 42u, 0u);
	VrPuppetInputs driveIn{};
	driveIn.moveForward = 1.0f;
	const NetVrRigSnapshot driveSnap = puppet.Step(driveIn, 0.05f, ArenaMapId::Portland, nullptr);
	assert(driveSnap.inVehicle && driveSnap.vehicleNetId == 42u && driveSnap.vehicleSeat == 0u);
	assert(driveSnap.leftHand.propKind == VrHandPropKind::SteeringWheel);
	assert(driveSnap.rightHand.propKind == VrHandPropKind::SteeringWheel);

	// WrapAngle O(1) and NaN/Inf safety.
	assert(std::isfinite(sim_math::WrapAngle(1e9f)) && std::fabs(sim_math::WrapAngle(1e9f)) <= kPi + 1e-4f);
	assert(sim_math::WrapAngle(NAN) == 0.0f);
	assert(sim_math::WrapAngle(INFINITY) == 0.0f);

	// Open-world LibertyCity high-speed Puppet movement stays safely inside GTA III's [-1950, +1950] sector grid.
	puppet.Reset({ 1945.0f, 1945.0f, 15.0f }, -kPi * 0.25f);
	puppet.SetVehicleState(true, 42u, 0u);
	VrPuppetInputs edgeIn{};
	edgeIn.moveForward = 1.0f;
	edgeIn.sprint = true;
	for(int i = 0; i < 40; ++i)
		puppet.Step(edgeIn, 0.1f, ArenaMapId::LibertyCity, nullptr);
	assert(puppet.Position().x <= 1950.001f && puppet.Position().x >= -1950.001f);
	assert(puppet.Position().y <= 1950.001f && puppet.Position().y >= -1950.001f);

	// Horizontal wall-sliding via PuppetGroundQuery::canMoveTo (block X >= 100.5, allow Y motion).
	puppet.Reset({ 100.0f, 0.0f, 15.0f }, -kPi * 0.25f); // forward = (+0.707, +0.707)
	PuppetGroundQuery wallQ{};
	wallQ.canMoveTo = [](const Vec3 &, const Vec3 &to, bool, void *) -> bool { return to.x < 100.5f; };
	VrPuppetInputs diagIn{};
	diagIn.moveForward = 1.0f;
	for(int i = 0; i < 10; ++i)
		puppet.Step(diagIn, 0.1f, ArenaMapId::LibertyCity, &wallQ);
	assert(puppet.Position().x < 100.5f);
	assert(puppet.Position().y > 1.5f); // Slid smoothly along +Y wall!

	std::printf("  [PASS] Virtual VR Puppet WASD/Mouse 6DoF rig synthesis, sector clamping, wall-slide, and raycast claims\n");
}

void TestDedicatedCoordinatorZeroSlotObserverAndVirtualBots()
{
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 12, 0, 0, 0x7777u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::Portland;
	cfg.manifest.traffic = TrafficDensityMode::Low;
	cfg.manifest.wanted = WantedPolicy::SharedCoop;
	cfg.manifest.maxWantedStars = 4;
	cfg.manifest.allowCheats = false;
	cfg.manifest.maxPlayers = 16;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x5100u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());
	// Dedicated server occupies ZERO player slots until real or virtual clients connect!
	assert(server.ConnectedPlayerCount() == 0u);

	std::vector<std::unique_ptr<VirtualVrPeerInstance>> peers;
	peers.push_back(std::make_unique<VirtualVrPeerInstance>(
		"DesktopPuppetVR", true, SimVrBotBehavior::PatrolAndCombat, 0, cfg.manifest,
		std::make_unique<LoopbackSimTransport>(hub), 0x5201u));
	peers.push_back(std::make_unique<VirtualVrPeerInstance>(
		"SimBot_Driver", false, SimVrBotBehavior::StreetDriverAndTraffic, 1, cfg.manifest,
		std::make_unique<LoopbackSimTransport>(hub), 0x5202u));
	peers.push_back(std::make_unique<VirtualVrPeerInstance>(
		"SimBot_Patrol", false, SimVrBotBehavior::PatrolAndCombat, 2, cfg.manifest,
		std::make_unique<LoopbackSimTransport>(hub), 0x5203u));

	for(auto &p : peers)
		assert(p->Connect("127.0.0.1", server.BoundPort()));

	uint32_t nowMs = 0;
	VrPuppetInputs puppetIn{};
	puppetIn.moveForward = 0.5f;
	for(int tick = 0; tick < 95; ++tick){
		nowMs += 33;
		server.Step(nowMs);
		for(auto &p : peers)
			p->Step(nowMs, 0.033f, p->IsPuppet() ? &puppetIn : nullptr, nullptr);
	}

	assert(server.ConnectedPlayerCount() == 3u);
	// Verify server read-only inspector accessors return live 6DoF rigs for all 3 connected virtual peers.
	for(const auto &row : server.GetScoreboard()){
		NetVrRigSnapshot rig{};
		assert(server.GetLatestPlayerRig(row.playerId, rig));
		assert(EvaluateArenaBoundary(ArenaMapId::Portland, rig.rootPos).inside);
	}

	// Verify StreetDriver bot spawned & streamed both a synced vehicle and an ambient ped, and shared wanted stars!
	const EntitySyncReport rpt = EvaluateEntitySyncSummary(server, peers, nowMs);
	assert(rpt.connectedPlayers == 3u);
	assert(rpt.totalVehicles >= 1u);
	assert(rpt.totalAmbientPeds >= 1u);
	assert(server.SharedWantedStars() == 2u);
	assert(server.GetPlayerWantedStars(peers[0]->Client()->LocalPlayerId()) == 2u);

	// Verify server cached snapshots for the driven vehicle, ambient ped, AND synchronized pursuit police units.
	bool foundDriverVehSnap = false, foundPursuitCarSnap = false;
	bool foundCivPedSnap = false, foundPursuitCopSnap = false;
	uint16_t pursuitCarId = kInvalidEntityId, pursuitCopId = kInvalidEntityId;
	for(const auto &kv : server.Ownership().Entities()){
		if(kv.second.kind == NetEntityKind::Vehicle){
			NetVehicleSnapshot vs{};
			if(server.GetLatestVehicleSnapshot(kv.first, vs)){
				if(kv.second.modelId == 112) foundDriverVehSnap = true;
				if(kv.second.modelId == VirtualVrPeerInstance::kPursuitPoliceCarModelId){
					foundPursuitCarSnap = true;
					pursuitCarId = kv.first;
				}
			}
		}else if(kv.second.kind == NetEntityKind::AmbientPed){
			NetAmbientPedSnapshot ps{};
			if(server.GetLatestAmbientPedSnapshot(kv.first, ps)){
				if(kv.second.modelId == 7) foundCivPedSnap = true;
				if(kv.second.modelId == VirtualVrPeerInstance::kPursuitCopPedModelId){
					foundPursuitCopSnap = true;
					pursuitCopId = kv.first;
				}
			}
		}
	}
	assert(foundDriverVehSnap && foundPursuitCarSnap);
	assert(foundCivPedSnap && foundPursuitCopSnap);
	assert(pursuitCarId != kInvalidEntityId && pursuitCopId != kInvalidEntityId);
	// All connected peers should observe the synchronized pursuit units with minimal sync drift.
	for(const auto &p : peers){
		assert(p->Client()->KnownEntities().count(pursuitCarId) == 1u);
		assert(p->Client()->KnownEntities().count(pursuitCopId) == 1u);
	}
	assert(rpt.maxEntityDriftCm < 150.0f);

	// Verify Virtual VR Puppet RequestSpawnDriverVehicle -> seat claim -> leave -> re-enter reuses vehicle without duplicates.
	VirtualVrPeerInstance *pup = peers[0].get();
	assert(pup->IsPuppet());
	const size_t vehCountBefore = server.Ownership().CountByKind(NetEntityKind::Vehicle, OwnershipTier::PromotedActive);
	pup->RequestSpawnDriverVehicle(112);
	for(int tick = 0; tick < 12; ++tick){
		nowMs += 33;
		server.Step(nowMs);
		for(auto &p : peers)
			p->Step(nowMs, 0.033f, p->IsPuppet() ? &puppetIn : nullptr, nullptr);
	}
	const uint16_t pupCarId = pup->Client()->LocalVehicleId();
	assert(pupCarId != kInvalidEntityId);
	const size_t vehCountAfterSpawn = server.Ownership().CountByKind(NetEntityKind::Vehicle, OwnershipTier::PromotedActive);
	assert(vehCountAfterSpawn == vehCountBefore + 1u);

	// Leave car and request again -> must reuse pupCarId without spawning a duplicate vehicle!
	assert(pup->Client()->RequestLeaveVehicleSeat(pupCarId));
	for(int tick = 0; tick < 8; ++tick){
		nowMs += 33;
		server.Step(nowMs);
		for(auto &p : peers)
			p->Step(nowMs, 0.033f, p->IsPuppet() ? &puppetIn : nullptr, nullptr);
	}
	assert(pup->Client()->LocalVehicleId() == kInvalidEntityId);
	pup->RequestSpawnDriverVehicle(112);
	for(int tick = 0; tick < 8; ++tick){
		nowMs += 33;
		server.Step(nowMs);
		for(auto &p : peers)
			p->Step(nowMs, 0.033f, p->IsPuppet() ? &puppetIn : nullptr, nullptr);
	}
	assert(pup->Client()->LocalVehicleId() == pupCarId);
	assert(server.Ownership().CountByKind(NetEntityKind::Vehicle, OwnershipTier::PromotedActive) == vehCountAfterSpawn);

	for(auto &p : peers) p->Disconnect();
	server.Stop();
	std::printf("  [PASS] Dedicated server zero-slot observer, virtual Puppet + Sim-VR Bots, and entity sync snapshots\n");
}

void TestLateJoinSyncServerWorldBridgeAndEntityDamage()
{
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 8, 0, 0, 0x9999u });
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::RedLight;
	cfg.manifest.traffic = TrafficDensityMode::Normal;
	cfg.manifest.wanted = WantedPolicy::SharedCoop;
	cfg.manifest.maxWantedStars = 4;
	cfg.manifest.serverOwnsAmbientWorld = true;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x6100u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());

	// 1. Server bridges live GTA III street car and ped BEFORE any client connects.
	const uint16_t carId = server.ServerSpawnWorldEntity(NetEntityKind::Vehicle, 110, { 895.0f, -420.0f, 15.0f });
	const uint16_t pedId = server.ServerSpawnWorldEntity(NetEntityKind::AmbientPed, 15, { 890.0f, -422.0f, 15.8f });
	assert(carId != kInvalidEntityId && pedId != kInvalidEntityId);

	// 2. Late-joining clients connect (manifest.serverOwnsAmbientWorld = false on client must be accepted!).
	SessionManifest cliManifest = cfg.manifest;
	cliManifest.hostTier = HostTier::DesktopPcvr;
	cliManifest.serverOwnsAmbientWorld = false;

	NetClientSession c1(cliManifest, "PCVR_Player", std::make_unique<LoopbackSimTransport>(hub), 0x6201u);
	NetClientSession c2(cliManifest, "Quest_Player", std::make_unique<LoopbackSimTransport>(hub), 0x6202u);
	assert(c1.Connect("127.0.0.1", server.BoundPort()));
	assert(c2.Connect("127.0.0.1", server.BoundPort()));

	uint32_t nowMs = 0;
	for(int i = 0; i < 15; ++i){
		nowMs += 33;
		server.Step(nowMs);
		c1.Step(nowMs);
		c2.Step(nowMs);
	}
	assert(c1.GetState() == NetClientSession::State::Connected);
	assert(c2.GetState() == NetClientSession::State::Connected);
	assert(c1.ServerManifest().serverOwnsAmbientWorld == true);
	// Late-joining clients MUST immediately know both pre-existing server-bridged entities!
	assert(c1.KnownEntities().count(carId) == 1u && c1.KnownEntities().count(pedId) == 1u);
	assert(c2.KnownEntities().count(carId) == 1u && c2.KnownEntities().count(pedId) == 1u);

	// 3. Server streams live positions; c1 kills the ped & wrecks the car; both c2 and server receive the damage!
	NetAmbientPedSnapshot ps{};
	ps.entityId = pedId; ps.modelId = 15; ps.position = { 891.0f, -421.0f, 15.8f }; ps.health = 100;
	NetVehicleSnapshot vs{};
	vs.entityId = carId; vs.modelId = 110; vs.position = { 896.0f, -419.0f, 15.0f }; vs.health = 1000;
	server.ServerStreamWorldEntities(nowMs, { ps }, { vs });

	assert(c1.SendWorldEntityDamage(pedId, 100, 2));
	assert(c1.SendWorldEntityDamage(carId, 1000, 6));
	for(int i = 0; i < 15; ++i){
		nowMs += 33;
		server.Step(nowMs);
		c1.Step(nowMs);
		c2.Step(nowMs);
	}

	bool srvPedKilled = false, srvCarWrecked = false;
	WorldEntityDamageEvent sev{};
	while(server.PopServerEntityDamageEvent(sev)){
		if(sev.entityId == pedId && sev.destroyed && sev.remainingHealth == 0) srvPedKilled = true;
		if(sev.entityId == carId && sev.destroyed && sev.remainingHealth == 0) srvCarWrecked = true;
	}
	assert(srvPedKilled && srvCarWrecked);

	bool c2PedKilled = false, c2CarWrecked = false;
	WorldEntityDamageEvent cev{};
	while(c2.PopWorldEntityDamageEvent(cev)){
		if(cev.entityId == pedId && cev.destroyed) c2PedKilled = true;
		if(cev.entityId == carId && cev.destroyed) c2CarWrecked = true;
	}
	assert(c2PedKilled && c2CarWrecked);

	// Advance past 3.5 s ped corpse despawn grace window -> ped despawns automatically across all peers.
	for(int i = 0; i < 120; ++i){
		nowMs += 33;
		server.Step(nowMs);
		c1.Step(nowMs);
		c2.Step(nowMs);
	}
	assert(server.Ownership().Find(pedId) == nullptr);
	assert(c1.KnownEntities().count(pedId) == 0u && c2.KnownEntities().count(pedId) == 0u);

	c1.Disconnect();
	c2.Disconnect();
	server.Stop();
	std::printf("  [PASS] Late-join entity sync, server world bridge, and bidirectional ped/car damage replication\n");
}

void TestServerFullDensityMultiClusterAndDormantEmpty()
{
	// 1. 0 connected players with nullptr fallback -> 0 clusters (dormant server; observer cannot spawn traffic).
	std::vector<Vec3> emptyPlayers;
	auto emptyClusters = BuildStreamingClusters(emptyPlayers, nullptr, 180.0f);
	assert(emptyClusters.empty());

	// 2. 3 players split across Portland, Staunton, and Shoreside Vale -> 3 independent full SP density clusters!
	std::vector<Vec3> threeIslands{
		{ 900.0f, -420.0f, 15.0f },  // Portland
		{ 120.0f, -650.0f, 25.0f },  // Staunton
		{ -950.0f, -200.0f, 30.0f }, // Shoreside Vale
	};
	auto clusters = BuildStreamingClusters(threeIslands, nullptr, 180.0f);
	assert(clusters.size() == 3u);
	assert(clusters[0].island == LibertyIsland::Portland);
	assert(clusters[1].island == LibertyIsland::Staunton);
	assert(clusters[2].island == LibertyIsland::Shoreside);

	AllocateServerFullDensityClusterBudgets(clusters, TrafficDensityMode::Normal);
	for(const auto &c : clusters){
		assert(c.vehicleBudget == 20u);
		assert(c.pedBudget == 26u);
	}
	AllocateServerFullDensityClusterBudgets(clusters, TrafficDensityMode::Low);
	for(const auto &c : clusters){
		assert(c.vehicleBudget == 12u);
		assert(c.pedBudget == 14u);
	}
	AllocateServerFullDensityClusterBudgets(clusters, TrafficDensityMode::Off);
	for(const auto &c : clusters){
		assert(c.vehicleBudget == 0u && c.pedBudget == 0u);
	}
	std::printf("  [PASS] ServerWorldRuntime dormant-when-empty & N-cluster full SP density budgets\n");
}

void TestSessionTransitionRequests()
{
	SessionTransitionRequest req{};
	assert(!req.Pending());
	assert(!req.EntersMultiplayer());

	req.kind = SessionTransitionKind::HostListenServer;
	req.mode = GameModeId::FreeRoamCoop;
	req.arena = ArenaMapId::LibertyCity;
	req.port = 23314;
	assert(req.Pending());
	assert(req.EntersMultiplayer());

	req.kind = SessionTransitionKind::JoinDirect;
	assert(req.Pending() && req.EntersMultiplayer());

	req.kind = SessionTransitionKind::JoinRoomCode;
	req.roomCode = "LC-ABCD";
	assert(req.Pending() && req.EntersMultiplayer());

	req.kind = SessionTransitionKind::ReturnToSinglePlayer;
	assert(req.Pending());
	assert(!req.EntersMultiplayer());

	req.Clear();
	assert(!req.Pending());
	assert(!req.EntersMultiplayer());
	std::printf("  [PASS] SessionTransitionRequest hard SP <-> MP reload state machine\n");
}

void TestFlatVrRigInputSimulation()
{
	FlatVrInputState in{};
	in.bodyYawRad = 0.0f;
	in.lookYawRad = 0.0f;
	in.lookPitchRad = 0.15f;
	in.crouchFraction = 0.0f;
	in.aiming = true;
	in.firing = true;
	in.activeWeaponType = 2; // Colt45
	in.handMode = FlatHandMode::RightHand;

	const auto rightPose = BuildFlatSimulatedRigPose(in);
	assert(rightPose.active);
	assert(rightPose.rightHand.propKind == VrHandPropKind::Weapon);
	assert(rightPose.rightHand.weaponType == 2);
	assert(rightPose.rightHand.trigger > 0.9f);
	assert(rightPose.leftHand.propKind == VrHandPropKind::Unarmed);
	assert(rightPose.laserOn);

	in.handMode = FlatHandMode::LeftHand;
	const auto leftPose = BuildFlatSimulatedRigPose(in);
	assert(leftPose.leftHand.propKind == VrHandPropKind::Weapon);
	assert(leftPose.leftHand.weaponType == 2);
	assert(leftPose.rightHand.propKind == VrHandPropKind::Unarmed);

	in.handMode = FlatHandMode::DualWield;
	const auto dualPose = BuildFlatSimulatedRigPose(in);
	assert(dualPose.leftHand.propKind == VrHandPropKind::Weapon);
	assert(dualPose.rightHand.propKind == VrHandPropKind::Weapon);

	// Driving without aiming/firing grips steering wheel with both hands.
	in.inVehicle = true;
	in.vehicleSeat = 0;
	in.aiming = false;
	in.firing = false;
	const auto drivePose = BuildFlatSimulatedRigPose(in);
	assert(drivePose.leftHand.propKind == VrHandPropKind::SteeringWheel);
	assert(drivePose.rightHand.propKind == VrHandPropKind::SteeringWheel);

	// Passenger seat aiming enables free drive-by weapon pose.
	in.vehicleSeat = 1;
	in.aiming = true;
	in.firing = true;
	in.handMode = FlatHandMode::RightHand;
	const auto paxPose = BuildFlatSimulatedRigPose(in);
	assert(paxPose.rightHand.propKind == VrHandPropKind::Weapon);
	assert(paxPose.laserOn);

	// Aim ray faces +Y when yaw=0, pitch=0.
	Vec3 origin{}, dir{};
	ComputeFlatAimRay({ 100.0f, 200.0f, 15.0f }, 0.0f, 0.0f, origin, dir);
	assert(std::fabs(dir.x) < 1e-4f && std::fabs(dir.y - 1.0f) < 1e-4f && std::fabs(dir.z) < 1e-4f);
	assert(std::fabs(origin.y - 200.45f) < 1e-3f);
	std::printf("  [PASS] FlatVrRigInput 6DoF head/hand/dual-wield/steering/passenger simulation\n");
}

} // namespace

int main()
{
	std::printf("Running NetSimClient headset POV & virtual client simulator tests...\n");
	TestHeadsetPovCameraAndHandProjection();
	TestVrPuppetControllerMovementAimAndClaims();
	TestDedicatedCoordinatorZeroSlotObserverAndVirtualBots();
	TestLateJoinSyncServerWorldBridgeAndEntityDamage();
	TestServerFullDensityMultiClusterAndDormantEmpty();
	TestSessionTransitionRequests();
	TestFlatVrRigInputSimulation();
	std::printf("All NetSimClient tests PASSED.\n");
	return 0;
}
