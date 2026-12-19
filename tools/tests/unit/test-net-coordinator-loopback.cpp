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
	std::printf("  live ENet UDP 127.0.0.1:%u handshake, rejection & rig sync PASS\n",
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
