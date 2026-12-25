#include "NetDiscovery.h"
#include "NetMatchRules.h"
#include "NetVrRigCodec.h"
#include "QuestAmbientCamera.h"
#include "QuestTrafficVisibility.h"
#include "VrRemoteBodyIK.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>

using namespace lcvr::net;

namespace {

void TestLanDiscoveryLoopback()
{
	LanDiscoveryResponder responder;
	assert(responder.Start(/*discoveryPort=*/0)); // Ephemeral port for parallel CTest safety
	const uint16_t port = responder.BoundPort();
	assert(port != 0);

	LanDiscoveryBeacon beacon{};
	beacon.gamePort = 23314;
	beacon.activePlayers = 2;
	beacon.maxPlayers = 4;
	beacon.hostTier = HostTier::StandaloneHeadset;
	beacon.mode = GameModeId::FenTy1_DeathmatchStealth;
	beacon.arena = ArenaMapId::Chinatown;
	beacon.roomCode = "LC-7K4M";
	beacon.serverName = "Quest Chinatown Stealth";

	LanDiscoveryScanner scanner;
	assert(scanner.Start());
	assert(scanner.SendQuery(port, "127.0.0.1"));

	uint32_t nowMs = 1000;
	for(int i = 0; i < 40; ++i){
		responder.PollAndRespond(beacon);
		scanner.Poll(nowMs, 2000);
		if(!scanner.Servers().empty())
			break;
		nowMs += 10;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	assert(scanner.Servers().size() == 1);
	const auto &found = scanner.Servers().front();
	assert(found.hostIp == "127.0.0.1");
	assert(found.beacon.gamePort == 23314);
	assert(found.beacon.roomCode == "LC-7K4M");
	assert(found.beacon.mode == GameModeId::FenTy1_DeathmatchStealth);
	assert(found.beacon.arena == ArenaMapId::Chinatown);
	assert(found.beacon.activePlayers == 2 && found.beacon.maxPlayers == 4);

	// Verify TTL expiration prunes silent servers cleanly.
	scanner.Poll(nowMs + 5000, 2000);
	assert(scanner.Servers().empty());
	std::printf("  LAN UDP discovery (127.0.0.1:%u) beacon & TTL pruning PASS\n",
		static_cast<unsigned>(port));
}

void TestArenaBoundsStealthRadarAndPickups()
{
	// 1. All arenas (Open World, full-island boxes & compact circular districts) have valid soft/hard clamping.
	for(uint8_t a = 0; a <= static_cast<uint8_t>(kMaxArenaMapId); ++a){
		const auto arena = static_cast<ArenaMapId>(a);
		const ArenaBounds b = GetArenaBounds(arena);
		assert(b.radiusMeters >= 120.0f);

		const auto centerRes = EvaluateArenaBoundary(arena, { b.centerX, b.centerY, b.streetZ });
		assert(centerRes.inside && !centerRes.warningActive);

		if(!b.openWorld){
			if(b.useBox){
				const auto warnRes = EvaluateArenaBoundary(arena, { b.maxX - 15.0f, b.centerY, b.streetZ });
				assert(warnRes.inside && warnRes.warningActive);

				const auto outRes = EvaluateArenaBoundary(arena, { b.maxX + 120.0f, b.centerY, b.streetZ });
				assert(!outRes.inside && outRes.warningActive);
				assert(std::fabs(outRes.clampedPos.x - b.maxX) < 0.05f);
			}else{
				const auto warnRes = EvaluateArenaBoundary(arena, { b.centerX + b.radiusMeters * 0.94f, b.centerY, b.streetZ });
				assert(warnRes.inside && warnRes.warningActive);

				const auto outRes = EvaluateArenaBoundary(arena, { b.centerX + b.radiusMeters * 1.40f, b.centerY, b.streetZ });
				assert(!outRes.inside && outRes.warningActive);
				const float clampedDist = std::hypot(outRes.clampedPos.x - b.centerX, outRes.clampedPos.y - b.centerY);
				assert(std::fabs(clampedDist - b.radiusMeters) < 0.05f);
			}
		}
	}

	// 2. FEN_TY1 Deathmatch Stealth & FEN_TY3 Team DM Stealth radar blip rules.
	const Vec3 viewerPos{ 0.0f, 0.0f, 15.0f };
	RadarTargetState enemy{};
	enemy.playerId = 2;
	enemy.teamId = 1;
	enemy.position = { 60.0f, 0.0f, 15.0f };
	enemy.alive = true;
	enemy.sprinting = false;
	enemy.hasFiredLoud = false;

	// Standard DM shows enemy; Stealth DM hides quiet distant enemy.
	assert(IsPlayerBlipVisible(GameModeId::FenTy0_Deathmatch, 0, viewerPos, enemy, 5000));
	assert(!IsPlayerBlipVisible(GameModeId::FenTy1_DeathmatchStealth, 0, viewerPos, enemy, 5000));

	// Loud gunfire reveals enemy for 2500 ms, then re-hides.
	enemy.hasFiredLoud = true;
	enemy.lastLoudFireMs = 4000;
	assert(IsPlayerBlipVisible(GameModeId::FenTy1_DeathmatchStealth, 0, viewerPos, enemy, 5000));
	assert(!IsPlayerBlipVisible(GameModeId::FenTy1_DeathmatchStealth, 0, viewerPos, enemy, 7000));

	// Sprinting within 35 m reveals; close proximity <= 10 m reveals.
	enemy.position = { 25.0f, 0.0f, 15.0f };
	enemy.sprinting = true;
	assert(IsPlayerBlipVisible(GameModeId::FenTy3_TeamDeathmatchStealth, 0, viewerPos, enemy, 8000));
	enemy.sprinting = false;
	assert(!IsPlayerBlipVisible(GameModeId::FenTy3_TeamDeathmatchStealth, 0, viewerPos, enemy, 8000));
	enemy.position = { 8.0f, 0.0f, 15.0f };
	assert(IsPlayerBlipVisible(GameModeId::FenTy3_TeamDeathmatchStealth, 0, viewerPos, enemy, 8000));

	// Ally always visible in Team DM Stealth even when quiet and far away.
	RadarTargetState ally = enemy;
	ally.teamId = 0;
	ally.position = { 180.0f, 0.0f, 15.0f };
	assert(IsPlayerBlipVisible(GameModeId::FenTy3_TeamDeathmatchStealth, 0, viewerPos, ally, 8000));

	// 3. ArenaPickupManager claim & 15s respawn.
	ArenaPickupManager pickups;
	pickups.LoadArena(ArenaMapId::TheDocks);
	assert(pickups.Slots().size() == 8);
	const Vec3 slot0Pos = pickups.Slots()[0].position;
	ArenaPickupKind claimed{};
	assert(!pickups.TryClaimPickup(0, { slot0Pos.x + 10.0f, slot0Pos.y, slot0Pos.z }, 1000)); // Too far
	assert(pickups.TryClaimPickup(0, slot0Pos, 1000, &claimed));
	assert(!pickups.TryClaimPickup(0, slot0Pos, 2000)); // Already taken
	assert(pickups.UpdateRespawns(15000) == 0);
	assert(pickups.UpdateRespawns(16000) == 1);
	assert(pickups.TryClaimPickup(0, slot0Pos, 16500));

	// 4. Match end evaluation (FFA & Team).
	std::vector<PlayerScoreEntry> board = {
		{ 0, 0, "Alice", 20, 4, 2400, 100, true },
		{ 1, 1, "Bob",   12, 8, 1300, 100, true }
	};
	auto ffaEnd = EvaluateMatchEnd(GameModeId::FenTy0_Deathmatch, board, 180, 20, 600);
	assert(ffaEnd.ended && !ffaEnd.timeExpired && ffaEnd.winnerIdOrTeam == 0);

	// 5. Missionless & No-Traffic world hooks toggle cleanly and restore single-player defaults!
	assert(!QuestIsMultiplayerMissionless());
	assert(!QuestTrafficVisibility::IsMultiplayerNoTraffic());
	QuestSetMultiplayerMissionless(true);
	QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
	assert(QuestSkipAmbientCameraScript("main", true, true));
	assert(QuestTrafficVisibility::MaxCarsFromPercent(100) == 0);
	assert(QuestTrafficVisibility::MaxPedsFromPercent(100) == 0);
	assert(!QuestTrafficVisibility::CanSpawn(162.0f, 162.0f, 2.0f));
	QuestSetMultiplayerMissionless(false);
	QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
	assert(!QuestIsMultiplayerMissionless());
	assert(QuestTrafficVisibility::MaxCarsFromPercent(100) > 0);
}

void TestRemoteVrBodyIkSolver()
{
	NetVrRigSnapshot snap{};
	snap.rootPos = { 100.0f, 200.0f, 15.0f };
	snap.bodyYawRad = kPi * 0.5f; // Facing -X
	snap.crouchFraction = 0.0f;
	snap.postureFlags = VR_POSTURE_ALIVE | VR_POSTURE_GROUNDED;
	snap.headLocalOffset = { 0.10f, 0.20f, 0.0f };
	snap.leftHand.localPos = { -0.30f, 0.45f, 1.30f };
	snap.rightHand.localPos = { 0.30f, 0.55f, 1.32f };

	const auto input = VrRemoteBodyIK::BuildRemoteVrRigInput(snap);
	assert(input.active && input.leftHand.valid && input.rightHand.valid);
	// +90 deg Z rotation maps local (+0.10, +0.20) -> world (-0.20, +0.10).
	assert(std::fabs(input.headWorldPos.x - 99.80f) < 0.02f);
	assert(std::fabs(input.headWorldPos.y - 200.10f) < 0.02f);

	// Analytical 2-bone arm solver within natural reach converges exactly onto target wrist.
	const Vec3 shoulder{ 0.0f, 0.0f, 1.40f };
	const Vec3 target{ 0.15f, 0.40f, 1.35f };
	const auto sol = VrRemoteBodyIK::SolveRemoteTwoBoneArm(shoulder, target, { 0.4f, -0.8f, -0.4f }, 0.30f, 0.28f);
	assert(sol.valid);
	const float wristErr = VrRemoteBodyIK::LenV(VrRemoteBodyIK::SubV(sol.wrist, target));
	assert(wristErr < 0.005f);
	const float solvedUpper = VrRemoteBodyIK::LenV(VrRemoteBodyIK::SubV(sol.elbow, sol.shoulder));
	const float solvedLower = VrRemoteBodyIK::LenV(VrRemoteBodyIK::SubV(sol.wrist, sol.elbow));
	assert(std::fabs(solvedUpper - 0.30f) < 0.005f);
	assert(std::fabs(solvedLower - 0.28f) < 0.005f);

	// Out-of-reach target clamps cleanly to maxForearmStretch without NaN.
	const auto stretched = VrRemoteBodyIK::SolveRemoteTwoBoneArm(shoulder, { 0.0f, 4.0f, 1.40f }, { 0.0f, 0.0f, -1.0f }, 0.30f, 0.28f, 1.35f);
	assert(stretched.valid && stretched.forearmStretch <= 1.351f);
	assert(VrRemoteBodyIK::LenV(VrRemoteBodyIK::SubV(stretched.wrist, shoulder)) <= (0.30f + 0.28f * 1.35f + 0.01f));

	// NaN target rejected safely.
	const float nanV = std::numeric_limits<float>::quiet_NaN();
	const auto bad = VrRemoteBodyIK::SolveRemoteTwoBoneArm(shoulder, { nanV, 0.0f, 0.0f }, { 0.0f, 0.0f, -1.0f }, 0.30f, 0.28f);
	assert(!bad.valid);
	std::printf("  VrRemoteBodyIK 2-bone solver & clamping PASS\n");
}

} // namespace

int main()
{
	std::printf("Running test-net-phase1b...\n");
	TestLanDiscoveryLoopback();
	TestArenaBoundsStealthRadarAndPickups();
	TestRemoteVrBodyIkSolver();
	std::printf("test-net-phase1b PASS\n");
	return 0;
}
