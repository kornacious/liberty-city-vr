#include "NetCoordinator.h"
#include "NetMatchRules.h"
#include "NetObjectiveModes.h"
#include "NetRoomBroker.h"
#include "NetScriptHash.h"
#include "NetVoiceChat.h"
#include "NetVoiceSpatializer.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

using namespace lcvr::net;

namespace {

void TestObjectiveModesAllSix()
{
	// 1. FEN_TY4: Stash the Cash
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::FenTy4_StashTheCash, ArenaMapId::RedLight);
		std::vector<ObjectiveScoreAward> awards;
		const Vec3 cash0 = ctrl.State().cashPositions[0];
		const Vec3 cash1 = ctrl.State().cashPositions[1];
		const Vec3 stash = ctrl.State().stashZonePos;

		// Player 0 picks up briefcase 0 ($500)
		assert(ctrl.Step(100, { { 0, 0, cash0, true, false } }, awards));
		assert(ctrl.State().playerCarriedCash[0] == 500u);
		assert((ctrl.State().activeCashMask & 1u) == 0u);

		// Player 0 killed -> drops briefcase near death pos, loses carried cash
		assert(ctrl.OnPlayerKilled(0, 1, { cash0.x + 10.0f, cash0.y, 15.0f }, 200, awards));
		assert(ctrl.State().playerCarriedCash[0] == 0u);
		assert((ctrl.State().activeCashMask & 1u) != 0u);

		// Player 1 grabs briefcase 1 and banks at stash zone
		assert(ctrl.Step(300, { { 1, 1, cash1, true, false } }, awards));
		assert(ctrl.State().playerCarriedCash[1] == 500u);
		assert(ctrl.Step(400, { { 1, 1, stash, true, false } }, awards));
		assert(ctrl.State().playerCarriedCash[1] == 0u);
		assert(ctrl.State().playerBankedCash[1] == 500u);
		assert(awards.size() == 1 && awards[0].playerId == 1 && awards[0].points == 500u);

		// Wire round-trip check
		ByteWriter w;
		ctrl.State().Encode(w);
		ObjectiveStateSnapshot decoded{};
		ByteReader r(w.Buffer().data(), w.Size());
		assert(decoded.Decode(r));
		assert(decoded.mode == GameModeId::FenTy4_StashTheCash);
		assert(decoded.playerBankedCash[1] == 500u);
	}

	// 2. FEN_TY5: Capture the Flag
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::FenTy5_CaptureTheFlag, ArenaMapId::Chinatown);
		std::vector<ObjectiveScoreAward> awards;
		const Vec3 redBase = ctrl.State().basePos[0];
		const Vec3 bluBase = ctrl.State().basePos[1];

		// Team 0 (Red, player 0) steals Blue flag
		assert(ctrl.Step(100, { { 0, 0, bluBase, true, false }, { 1, 1, { bluBase.x + 30.0f, bluBase.y, 15.0f }, true, false } }, awards));
		assert(ctrl.State().flagStatus[1] == CtfFlagStatus::Carried);
		assert(ctrl.State().carrierPlayerId[1] == 0);

		// Blue kills carrier -> flag drops, Blue touch-returns it
		const Vec3 dropSpot{ redBase.x + 25.0f, redBase.y, 15.0f };
		assert(ctrl.OnPlayerKilled(0, 1, dropSpot, 200, awards));
		assert(ctrl.State().flagStatus[1] == CtfFlagStatus::Dropped);
		const Vec3 droppedFlagPos = ctrl.State().flagPos[1];
		assert(ctrl.Step(300, { { 1, 1, droppedFlagPos, true, false } }, awards));
		assert(ctrl.State().flagStatus[1] == CtfFlagStatus::AtBase);
		assert(awards.size() == 1 && awards[0].points == 50u);

		// Red steals Blue flag again and captures at Red base (3 captures -> win)
		for(int cap = 1; cap <= 3; ++cap){
			const uint32_t t = static_cast<uint32_t>(cap * 1000);
			assert(ctrl.Step(t, { { 0, 0, bluBase, true, false } }, awards));
			assert(ctrl.State().flagStatus[1] == CtfFlagStatus::Carried);
			assert(ctrl.Step(t + 200u, { { 0, 0, redBase, true, false } }, awards));
			assert(ctrl.State().teamCaptures[0] == static_cast<uint8_t>(cap));
		}
		assert(ctrl.State().roundEnded);
		assert(ctrl.State().winnerIdOrTeam == 0u);
	}

	// 3. FEN_TY6: Rat Race (60-second keepaway + hunter bounty)
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::FenTy6_RatRace, ArenaMapId::TheTower);
		std::vector<ObjectiveScoreAward> awards;
		const Vec3 ratStart = ctrl.State().ratPos;

		assert(ctrl.Step(1000, { { 2, 2, ratStart, true, false } }, awards));
		assert(ctrl.State().ratCarrierPlayerId == 2);

		// Hold for 60 seconds -> 60/60 -> win
		for(int sec = 1; sec <= 60; ++sec){
			assert(ctrl.Step(static_cast<uint32_t>(1000 + sec * 1000), { { 2, 2, { ratStart.x + float(sec), ratStart.y, 15.0f }, true, false } }, awards));
		}
		assert(ctrl.State().roundEnded);
		assert(ctrl.State().winnerIdOrTeam == 2u);
	}

	// 4. FEN_TY7: Domination (5 zones A-E, Battlefront 30s neutral->owned / 60s enemy->neutral->friendly, 30s 5-cap lockdown)
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::FenTy7_Domination, ArenaMapId::IndustrialPark);
		std::vector<ObjectiveScoreAward> awards;
		assert(ObjectiveStateSnapshot::kDomZoneCount == 5u);
		const Vec3 zoneA = ctrl.State().domZonePos[0];

		// Contested by both teams -> stays neutral
		ctrl.Step(100, { { 0, 0, zoneA, true, false }, { 1, 1, zoneA, true, false } }, awards);
		assert(ctrl.State().domProgress[0] == 0);
		assert(ctrl.State().domOwnerTeam[0] == 0xFFu);

		// Uncontested Team 0 captures neutral Zone A over 30 s (NOT captured at 15 s!)
		uint32_t t = 100;
		for(int s = 0; s < 30; ++s){ // 15 s
			t += 500;
			ctrl.Step(t, { { 0, 0, zoneA, true, false } }, awards);
		}
		assert(ctrl.State().domOwnerTeam[0] == 0xFFu);
		assert(ctrl.State().domProgress[0] <= -45 && ctrl.State().domProgress[0] >= -55);
		for(int s = 0; s < 32; ++s){ // +16 s -> >= 30 s total -> Red captures!
			t += 500;
			ctrl.Step(t, { { 0, 0, zoneA, true, false } }, awards);
		}
		assert(ctrl.State().domOwnerTeam[0] == 0u);
		assert(ctrl.State().domProgress[0] == -100);

		// Periodic 1-second tick awards points to Team 0
		t += 1100;
		ctrl.Step(t, { { 0, 0, zoneA, true, false } }, awards);
		assert(ctrl.State().domTeamScore[0] >= 5u);

		// Blue (Team 1) drains Red-owned Zone A: 30 s to neutralize (-100 -> 0 White), then 30 s to capture (0 -> +100 Blue) = 60 s!
		for(int s = 0; s < 62; ++s){
			t += 500;
			ctrl.Step(t, { { 1, 1, zoneA, true, false } }, awards);
		}
		assert(ctrl.State().domOwnerTeam[0] == 0xFFu); // Neutralized after 30 s!
		for(int s = 0; s < 62; ++s){
			t += 500;
			ctrl.Step(t, { { 1, 1, zoneA, true, false } }, awards);
		}
		assert(ctrl.State().domOwnerTeam[0] == 1u); // Captured by Blue after 60 s total!

		// 5-Zone Total Domination Lockdown: Blue captures remaining 4 zones B..E -> 30 s lockdown starts!
		std::vector<ObjectivePlayerInput> all5Blue;
		for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z)
			all5Blue.push_back({ static_cast<uint8_t>(1 + z), 1u, ctrl.State().domZonePos[z], true, false });
		for(int s = 0; s < 64; ++s){
			t += 500;
			ctrl.Step(t, all5Blue, awards);
		}
		assert(ctrl.State().domLockdownTeam == 1u);
		assert(ctrl.State().domLockdownRemainingSec > 0u && ctrl.State().domLockdownRemainingSec <= 30u);
		assert(!ctrl.State().roundEnded);

		// Hold all 5 zones for 30 s -> Blue wins by total domination!
		for(int s = 0; s < 65 && !ctrl.State().roundEnded; ++s){
			t += 500;
			ctrl.Step(t, {}, awards);
		}
		assert(ctrl.State().roundEnded);
		assert(ctrl.State().winnerIdOrTeam == 1u);
	}

	// 5. GtaRace
	{
		// 5. GtaRace (authentic 10-gate Staunton Grand Avenue road circuit)
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::GtaRace, ArenaMapId::Staunton);
		std::vector<ObjectiveScoreAward> awards;
		const auto cps = ctrl.State().checkpoints;
		const uint8_t n = ctrl.State().checkpointCount;
		assert(n == 10);

		// Trying to skip straight to CP 2 does NOT advance CP 1 (racers start at CP 1 and finish lap on CP 0)
		ctrl.Step(100, { { 0, 0, cps[2], true, true } }, awards);
		assert(awards.empty());

		// Drive cleanly through 2 full laps (1..n-1 then 0 = Start/Finish line) -> wins race
		uint32_t t = 200;
		for(int lap = 0; lap < 2; ++lap){
			for(uint8_t step = 0; step < n; ++step){
				const uint8_t i = static_cast<uint8_t>((step + 1u) % n);
				t += 200;
				assert(ctrl.Step(t, { { 0, 0, cps[i], true, true } }, awards));
				assert(!awards.empty());
			}
		}
		assert(ctrl.State().roundEnded);
		assert(ctrl.State().winnerIdOrTeam == 0u);
	}

	// 6. Cops 'n' Crooks
	{
		ObjectiveModeController ctrl;
		ctrl.Reset(GameModeId::CopsAndCrooks, ArenaMapId::TheDocks);
		std::vector<ObjectiveScoreAward> awards;
		const Vec3 getaway = ctrl.State().getawayPos;

		// Assigns lowest Team 0 player as Boss
		assert(ctrl.Step(100, { { 0, 0, { 0.0f, 0.0f, 15.0f }, true, true }, { 1, 1, { 50.0f, 0.0f, 15.0f }, true, true } }, awards));
		assert(ctrl.State().bossPlayerId == 0u);

		// Boss reaches getaway -> Crooks win
		assert(ctrl.Step(200, { { 0, 0, getaway, true, true }, { 1, 1, { 50.0f, 0.0f, 15.0f }, true, true } }, awards));
		assert(ctrl.State().roundEnded && ctrl.State().winnerIdOrTeam == 0u);

		// Post-round intermission (8 s) advances to Round 2
		assert(ctrl.Step(8300, { { 0, 0, { 0.0f, 0.0f, 15.0f }, true, true } }, awards));
		assert(!ctrl.State().roundEnded && ctrl.State().roundNumber == 2u);

		// Round 2: Cop kills Boss -> Cops win
		ctrl.Step(8400, { { 0, 0, { 0.0f, 0.0f, 15.0f }, true, true }, { 1, 1, { 20.0f, 0.0f, 15.0f }, true, true } }, awards);
		assert(ctrl.OnPlayerKilled(0, 1, { 0.0f, 0.0f, 15.0f }, 8500, awards));
		assert(ctrl.State().roundEnded && ctrl.State().winnerIdOrTeam == 1u);
		assert(awards.size() == 1 && awards[0].playerId == 1u && awards[0].points == 300u);
	}

	std::printf("  [PASS] All 6 Phase 3 objective modes (FEN_TY4..7, GtaRace, CopsAndCrooks)\n");
}

void TestVoiceCodecVadJitterAndHrtfSpatializer()
{
	// 1. IMA ADPCM 20 ms round-trip fidelity (440 Hz tone, SNR > 24 dB)
	int16_t pcmIn[kVoiceFrameSamples]{};
	int16_t silence[kVoiceFrameSamples]{};
	for(size_t i = 0; i < kVoiceFrameSamples; ++i){
		pcmIn[i] = static_cast<int16_t>(12000.0 * std::sin(2.0 * 3.14159265 * 440.0 * double(i) / double(kVoiceSampleRateHz)));
	}
	std::vector<uint8_t> encoded;
	ImaAdpcmCodec::Encode20ms(pcmIn, encoded);
	assert(encoded.size() == kVoiceAdpcmPayloadBytes);

	int16_t pcmOut[kVoiceFrameSamples]{};
	assert(ImaAdpcmCodec::Decode20ms(encoded.data(), encoded.size(), pcmOut));

	double sigEnergy = 0.0, errEnergy = 0.0;
	for(size_t i = 0; i < kVoiceFrameSamples; ++i){
		const double s = double(pcmIn[i]);
		const double e = double(pcmIn[i] - pcmOut[i]);
		sigEnergy += s * s;
		errEnergy += e * e;
	}
	const double snrDb = 10.0 * std::log10(sigEnergy / std::max(1.0, errEnergy));
	assert(snrDb > 24.0);

	// 2. VAD detects speech and suppresses pure silence after hangover
	VoiceActivityDetector vad(220.0f, 2);
	assert(!vad.ProcessFrame(silence));
	assert(vad.ProcessFrame(pcmIn));
	assert(vad.ProcessFrame(silence)); // hangover 1
	assert(vad.ProcessFrame(silence)); // hangover 2
	assert(!vad.ProcessFrame(silence)); // muted again

	// 3. QuestHrtf binaural 3D spatialization: speaker on LEFT yields stronger LEFT ear energy,
	//    speaker on RIGHT yields stronger RIGHT ear energy, and speaker >38 m away is silent.
	auto measureEarRatio = [&](const Vec3 &speakerPos) -> std::pair<double, double> {
		SpeakerSpatialStream stream;
		for(uint16_t seq = 0; seq < 4; ++seq){
			VoiceWirePacket pkt{};
			pkt.speakerPlayerId = 1;
			pkt.mode = VoiceChannelMode::Proximity3D;
			pkt.codec = VoiceCodecId::ImaAdpcm16k;
			pkt.seq = seq;
			pkt.encoded = encoded;
			assert(stream.PushPacket(pkt));
		}
		std::vector<float> stereo(SpeakerSpatialStream::kFrame48kSamples * 2u, 0.0f);
		double leftE = 0.0, rightE = 0.0;
		const Vec3 headPos{ 0.0f, 0.0f, 1.7f };
		const Vec3 right{ 1.0f, 0.0f, 0.0f };
		const Vec3 fwd{ 0.0f, 1.0f, 0.0f };
		const Vec3 up{ 0.0f, 0.0f, 1.0f };
		for(int f = 0; f < 3; ++f){
			std::fill(stereo.begin(), stereo.end(), 0.0f);
			stream.Mix20ms48kStereo(headPos, right, fwd, up, speakerPos, VoiceChannelMode::Proximity3D, stereo.data());
			for(size_t i = 0; i < SpeakerSpatialStream::kFrame48kSamples; ++i){
				leftE  += double(stereo[i * 2u]) * double(stereo[i * 2u]);
				rightE += double(stereo[i * 2u + 1u]) * double(stereo[i * 2u + 1u]);
			}
		}
		return { leftE, rightE };
	};

	const auto leftSide = measureEarRatio({ -3.0f, 0.5f, 1.7f });  // 3 m to listener's left
	const auto rightSide = measureEarRatio({ 3.0f, 0.5f, 1.7f });  // 3 m to listener's right
	const auto farAway = measureEarRatio({ 50.0f, 0.0f, 1.7f });   // > 38 m culled
	assert(leftSide.first > leftSide.second * 1.15);
	assert(rightSide.second > rightSide.first * 1.15);
	assert(farAway.first == 0.0 && farAway.second == 0.0);

	std::printf("  [PASS] Voice ADPCM (SNR=%.1f dB), VAD, JitterBuffer & QuestHrtf 3D binaural spatialization\n", snrDb);
}

void TestLiveUdpRoomBroker()
{
	NetRoomBroker broker;
	assert(broker.Start(0));
	const uint16_t brokerPort = broker.BoundPort();
	assert(brokerPort != 0);

	NetRoomBrokerClient hostCli, joinCli, rogueCli;
	assert(hostCli.Start(0));
	assert(joinCli.Start(0));
	assert(rogueCli.Start(0));

	// 1. STUN binding probe
	assert(joinCli.SendStunProbe("127.0.0.1", brokerPort, 0xCAFEBABE12345678ull));
	uint32_t nowMs = 100;
	for(int i = 0; i < 20 && !joinCli.LastStunEndpoint().valid; ++i){
		nowMs += 10;
		broker.Poll(nowMs);
		joinCli.Poll(nowMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(joinCli.LastStunEndpoint().valid);
	assert(joinCli.LastStunEndpoint().txnId == 0xCAFEBABE12345678ull);
	assert(joinCli.LastStunEndpoint().publicIp == "127.0.0.1");
	assert(joinCli.LastStunEndpoint().publicPort == joinCli.BoundPort());

	// 2. Host registers LC-7K2P; rogue host with different token cannot hijack it
	LanDiscoveryBeacon beacon{};
	beacon.gamePort = 23314;
	beacon.activePlayers = 1;
	beacon.maxPlayers = 4;
	beacon.hostTier = HostTier::StandaloneHeadset;
	beacon.mode = GameModeId::FenTy5_CaptureTheFlag;
	beacon.arena = ArenaMapId::RedLight;
	beacon.roomCode = "lc-7k2p"; // lowercase verifies case-insensitive normalization
	beacon.serverName = "Quest CTF Lobby";

	std::array<uint8_t, 16> hostToken{};
	std::array<uint8_t, 16> rogueToken{};
	hostToken.fill(0xAA);
	rogueToken.fill(0x55);

	assert(hostCli.SendRegister("127.0.0.1", brokerPort, beacon, hostToken));
	for(int i = 0; i < 20 && !hostCli.LastRegisterAccepted(); ++i){
		nowMs += 10;
		broker.Poll(nowMs);
		hostCli.Poll(nowMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(hostCli.LastRegisterAccepted());
	assert(broker.ActiveRoomCount() == 1);

	assert(rogueCli.SendRegister("127.0.0.1", brokerPort, beacon, rogueToken));
	for(int i = 0; i < 10; ++i){
		nowMs += 10;
		broker.Poll(nowMs);
		rogueCli.Poll(nowMs);
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(!rogueCli.LastRegisterAccepted());

	// 3. Joining client looks up LC-7K2P -> gets host endpoint & host gets NAT punch hint
	assert(joinCli.SendLookup("127.0.0.1", brokerPort, "LC-7K2P", joinCli.BoundPort()));
	RoomPunchHintInfo punch{};
	bool gotPunch = false;
	for(int i = 0; i < 20 && (!joinCli.LastLookupResult().received || !gotPunch); ++i){
		nowMs += 10;
		broker.Poll(nowMs);
		joinCli.Poll(nowMs);
		hostCli.Poll(nowMs);
		if(hostCli.PopPunchHint(punch)) gotPunch = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(joinCli.LastLookupResult().found);
	assert(joinCli.LastLookupResult().roomCode == "LC-7K2P");
	assert(joinCli.LastLookupResult().hostLocalGamePort == 23314);
	assert(gotPunch && punch.clientPublicPort == joinCli.BoundPort());

	// 4. Bidirectional zero-trust encrypted relay forwarding
	const uint8_t opaqueC2H[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02 };
	const uint8_t opaqueH2C[] = { 0xCA, 0xFE, 0xBA, 0xBE, 0x03, 0x04 };
	const uint64_t slotToken = 0x1122334455667788ull;

	assert(joinCli.SendRelayToHost("127.0.0.1", brokerPort, "LC-7K2P", slotToken, opaqueC2H, sizeof(opaqueC2H)));
	RelayedDatagram rxHost{};
	bool hostGotRelay = false;
	for(int i = 0; i < 20 && !hostGotRelay; ++i){
		nowMs += 10;
		broker.Poll(nowMs);
		hostCli.Poll(nowMs);
		if(hostCli.PopRelayedFrame(rxHost)) hostGotRelay = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(hostGotRelay && !rxHost.fromHost && rxHost.clientSlotToken == slotToken);
	assert(rxHost.payload.size() == sizeof(opaqueC2H) && rxHost.payload[0] == 0xDE);

	assert(hostCli.SendRelayToClient("127.0.0.1", brokerPort, "LC-7K2P", slotToken, opaqueH2C, sizeof(opaqueH2C)));
	RelayedDatagram rxCli{};
	bool cliGotRelay = false;
	for(int i = 0; i < 20 && !cliGotRelay; ++i){
		nowMs += 10;
		broker.Poll(nowMs);
		joinCli.Poll(nowMs);
		if(joinCli.PopRelayedFrame(rxCli)) cliGotRelay = true;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	assert(cliGotRelay && rxCli.fromHost && rxCli.clientSlotToken == slotToken);
	assert(rxCli.payload.size() == sizeof(opaqueH2C) && rxCli.payload[0] == 0xCA);

	std::printf("  [PASS] Live UDP NetRoomBroker (STUN, LC-XXXX registry, hijack block, punch hint, zero-trust relay)\n");
}

void TestLiveEnetPhase3CtfPingAndVoice()
{
	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DesktopPcvr;
	cfg.manifest.mode = GameModeId::FenTy5_CaptureTheFlag;
	cfg.manifest.arena = ArenaMapId::RedLight;
	cfg.manifest.maxPlayers = 8;
	cfg.port = 0; // ephemeral UDP port
	cfg.deterministicCryptoSeed = 0x7711u;

	NetCoordinator server(cfg, CreateEnetUdpTransport());
	assert(server.Start());
	const uint16_t port = server.BoundPort();

	SessionManifest m0 = cfg.manifest;
	SessionManifest m1 = cfg.manifest;
	m1.hostTier = HostTier::StandaloneHeadset;
	NetClientSession c0(m0, "RedRunner", CreateEnetUdpTransport(), 0x8811u);
	NetClientSession c1(m1, "BlueDefender", CreateEnetUdpTransport(), 0x9911u);
	assert(c0.Connect("127.0.0.1", port));
	assert(c1.Connect("127.0.0.1", port));

	uint32_t nowMs = 0;
	auto pump = [&](int ticks) {
		for(int i = 0; i < ticks; ++i){
			nowMs += 33;
			server.Step(nowMs);
			c0.Step(nowMs);
			c1.Step(nowMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
	};
	pump(25);
	assert(c0.GetState() == NetClientSession::State::Connected);
	assert(c1.GetState() == NetClientSession::State::Connected);
	assert(c0.LocalTeamId() != c1.LocalTeamId());

	// 1. Live CTF flag grab + capture replicated via ObjectiveStateUpdate
	const Vec3 redBase = server.CurrentObjectiveState().basePos[0];
	const Vec3 bluBase = server.CurrentObjectiveState().basePos[1];
	NetVrRigSnapshot r0{}, r1{};
	r0.rootPos = bluBase; // Red player stands on Blue flag
	r1.rootPos = { bluBase.x + 10.0f, bluBase.y, 15.0f }; // Blue player 10 m away (within 38 m voice proximity)
	c0.SendVrRigSnapshot(r0);
	c1.SendVrRigSnapshot(r1);
	pump(12);
	assert(c0.CurrentObjectiveState().flagStatus[1] == CtfFlagStatus::Carried);

	// 2. Live 3D tactical ping (team-routed: Red player receives own team ping, Blue enemy does not)
	assert(c0.SendPing3d({ redBase.x, redBase.y, 16.0f }, 1));
	// Immediate second ping within 750 ms is rate-limited
	assert(c0.SendPing3d({ redBase.x + 5.0f, redBase.y, 16.0f }, 2));
	pump(10);
	Ping3dNotification pn0{}, pn1{};
	assert(c0.PopPingEvent(pn0) && pn0.senderPlayerId == c0.LocalPlayerId() && pn0.pingKind == 1);
	assert(!c0.PopPingEvent(pn0)); // second rapid ping was dropped by 750 ms cooldown
	assert(!c1.PopPingEvent(pn1)); // enemy team does not receive team ping

	// 3. Live Proximity3D VoiceFrame delivered across ENet Channel::AmbientVoice (within 38 m)
	int16_t tone[kVoiceFrameSamples]{};
	for(size_t i = 0; i < kVoiceFrameSamples; ++i) tone[i] = 6000;
	std::vector<uint8_t> voiceBuf;
	ImaAdpcmCodec::Encode20ms(tone, voiceBuf);
	assert(c0.SendVoiceFrame(VoiceChannelMode::Proximity3D, VoiceCodecId::ImaAdpcm16k, 7, voiceBuf.data(), voiceBuf.size()));
	pump(10);
	VoiceWirePacket rxVoice{};
	assert(c1.PopVoicePacket(rxVoice));
	assert(rxVoice.speakerPlayerId == c0.LocalPlayerId() && rxVoice.seq == 7);
	assert(!c0.PopVoicePacket(rxVoice)); // never echoes back to sender

	std::printf("  [PASS] Live ENet Phase 3 CTF replication, 3D tactical ping routing, and proximity voice\n");
}

void TestScriptManifestHashing()
{
	assert(ComputeScriptManifestHash({}) == 0u);
	const uint32_t h1 = ComputeScriptManifestHash({
		{ "mode_ctf.lua", "print('ctf')" },
		{ "ArenaHud.lua", "print('hud')" }
	});
	const uint32_t h2 = ComputeScriptManifestHash({
		{ "arenahud.lua", "print('hud')" },
		{ "MODE_CTF.LUA", "print('ctf')" }
	});
	const uint32_t hTampered = ComputeScriptManifestHash({
		{ "mode_ctf.lua", "print('cheat')" },
		{ "arenahud.lua", "print('hud')" }
	});
	assert(h1 != 0u);
	assert(h1 == h2);
	assert(h1 != hTampered);

	SessionManifest srv{}, cli{};
	srv.allowedScriptManifestHash = h1;
	cli.allowedScriptManifestHash = h1;
	assert(ValidateClientCompatibility(srv, cli).compatible);
	cli.allowedScriptManifestHash = hTampered;
	const auto bad = ValidateClientCompatibility(srv, cli);
	assert(!bad.compatible && bad.reason == RejectReason::UnauthorizedScripts);

	std::printf("  [PASS] Script manifest hashing (order-independent BLAKE2b + UnauthorizedScripts enforcement)\n");
}

void TestTier3SingleSocketWanPunchObjectivesAndSecurity()
{
	// 1. Single-socket ENet WAN NAT hole-punching + DNS ("localhost") resolution
	{
		NetRoomBroker broker;
		assert(broker.Start(0));
		const uint16_t brokerPort = broker.BoundPort();

		CoordinatorConfig cfg{};
		cfg.manifest.hostTier = HostTier::DesktopPcvr;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.arena = ArenaMapId::LibertyCity;
		cfg.manifest.maxPlayers = 4;
		cfg.port = 0;
		cfg.deterministicCryptoSeed = 0xAB11u;

		NetCoordinator server(cfg, CreateEnetUdpTransport());
		assert(server.Start());
		const uint16_t srvPort = server.BoundPort();

		NetRoomBrokerClient hostBroker;
		hostBroker.SetRawSender([&server](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
			return server.SendRawDatagram(ip, p, data, len);
		});
		std::array<uint8_t, 16> hostTok{};
		hostTok.fill(0x3Cu);
		assert(hostBroker.SendRegister("localhost", brokerPort, server.BuildDiscoveryBeacon(), hostTok));

		uint32_t nowMs = 100;
		for(int i = 0; i < 30 && !hostBroker.LastRegisterAccepted(); ++i){
			nowMs += 10;
			broker.Poll(nowMs);
			server.Step(nowMs);
			RawDatagram raw{};
			while(server.PopInterceptedRawDatagram(raw))
				hostBroker.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
		assert(hostBroker.LastRegisterAccepted());
		assert(hostBroker.LastStunEndpoint().publicPort == srvPort);

		auto cliTransport = CreateEnetUdpTransport();
		assert(cliTransport->BindClientEphemeral());
		NetRoomBrokerClient cliBroker;
		cliBroker.SetRawSender([&cliTransport](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
			return cliTransport->SendRawDatagram(ip, p, data, len);
		});
		assert(cliBroker.SendLookup("localhost", brokerPort, server.RoomCode(), cliTransport->LocalBoundPort()));

		RoomPunchHintInfo hint{};
		bool gotHint = false;
		for(int i = 0; i < 30 && (!cliBroker.LastLookupResult().received || !gotHint); ++i){
			nowMs += 10;
			broker.Poll(nowMs);
			server.Step(nowMs);
			std::vector<TransportEvent> evs;
			cliTransport->Poll(nowMs, evs);
			RawDatagram raw{};
			while(server.PopInterceptedRawDatagram(raw))
				hostBroker.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			while(cliTransport->PopInterceptedRawDatagram(raw))
				cliBroker.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			if(hostBroker.PopPunchHint(hint))
				gotHint = true;
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
		assert(cliBroker.LastLookupResult().found);
		assert(cliBroker.LastLookupResult().hostPublicPort == srvPort);
		assert(gotHint && hint.clientPublicPort != 0u);

		// Exchange raw NAT punch packets on both ENet sockets, then connect reusing the SAME client socket!
		assert(server.SendNatPunchTo(hint.clientPublicIp, hint.clientPublicPort));
		assert(cliTransport->SendRawPunchDatagram(cliBroker.LastLookupResult().hostPublicIp,
		                                          cliBroker.LastLookupResult().hostPublicPort));

		NetClientSession cli(cfg.manifest, "WanJoiner", std::move(cliTransport), 0xAB22u);
		assert(cli.Connect(cliBroker.LastLookupResult().hostPublicIp,
		                   cliBroker.LastLookupResult().hostPublicPort));
		for(int i = 0; i < 40 && cli.GetState() != NetClientSession::State::Connected; ++i){
			nowMs += 16;
			server.Step(nowMs);
			cli.Step(nowMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
		assert(cli.GetState() == NetClientSession::State::Connected);
		cli.Disconnect();
		server.Stop();
		broker.Stop();
	}

	// 2. 3D Z-check prevents capturing objectives from stacked bridges/tunnels
	{
		ObjectiveModeController ctf;
		ctf.Reset(GameModeId::FenTy5_CaptureTheFlag, ArenaMapId::RedLight);
		const Vec3 blueFlag = ctf.State().flagPos[1];
		std::vector<ObjectiveScoreAward> awards;
		// 12 m vertically above Blue flag -> MUST NOT grab!
		ctf.Step(1000u, { { 0, 0, { blueFlag.x, blueFlag.y, blueFlag.z + 12.0f }, true, false, 0 } }, awards);
		assert(ctf.State().flagStatus[1] == CtfFlagStatus::AtBase);
		// Within 1.5 m vertically -> grabs cleanly!
		ctf.Step(1100u, { { 0, 0, { blueFlag.x, blueFlag.y, blueFlag.z + 1.5f }, true, false, 0 } }, awards);
		assert(ctf.State().flagStatus[1] == CtfFlagStatus::Carried);
	}

	// 3. Server-side anti-cheat sanity bounds (rayOrigin spoof, baseDamage spoof, remote id=0 detonate, EntityTempClaim cap)
	//    + Objective mode PostMatch PvP damage block.
	{
		auto hub = std::make_shared<LoopbackNetworkHub>();
		CoordinatorConfig cfg{};
		cfg.manifest.hostTier = HostTier::DedicatedServer;
		cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
		cfg.manifest.arena = ArenaMapId::RedLight;
		cfg.manifest.maxPlayers = 4;
		cfg.manifest.minPlayersToStart = 2;
		cfg.matchKillLimit = 10;
		cfg.deterministicCryptoSeed = 0xCD11u;

		NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(server.Start());
		NetClientSession c0(cfg.manifest, "Shooter", std::make_unique<LoopbackSimTransport>(hub), 0xCD22u);
		NetClientSession c1(cfg.manifest, "Target", std::make_unique<LoopbackSimTransport>(hub), 0xCD33u);
		assert(c0.Connect("127.0.0.1", server.BoundPort()));
		assert(c1.Connect("127.0.0.1", server.BoundPort()));

		uint32_t t = 0;
		auto pump = [&](int n) {
			for(int i = 0; i < n; ++i){
				t += 33;
				server.Step(t);
				c0.Step(t);
				c1.Step(t);
			}
		};
		pump(20);
		assert(c0.GetState() == NetClientSession::State::Connected);
		assert(c1.GetState() == NetClientSession::State::Connected);
		// Clear 3 s countdown + 7 s spawn protection
		for(int s = 0; s < 12; ++s){ t += 1000u; pump(2); }
		assert(server.CurrentMatchState().phase == MatchPhase::Active);

		NetVrRigSnapshot r0{}, r1{};
		r0.rootPos = { 900.0f, -420.0f, 15.0f };
		r1.rootPos = { 910.0f, -420.0f, 15.0f };
		for(int i = 0; i < 4; ++i){
			r0.tickSeq = static_cast<uint16_t>(i + 1);
			r1.tickSeq = static_cast<uint16_t>(i + 1);
			c0.SendVrRigSnapshot(r0);
			c1.SendVrRigSnapshot(r1);
			pump(1);
		}

		// 3a. Spoofed rayOrigin 80 m away from shooter's rootPos MUST be rejected!
		DamageClaim spoofOrigin{};
		spoofOrigin.targetPlayerId = c1.LocalPlayerId();
		spoofOrigin.clientShotServerTimeMs = t;
		spoofOrigin.rayOrigin = { 990.0f, -420.0f, 15.14f };
		spoofOrigin.rayDir = { -1.0f, 0.0f, 0.0f };
		spoofOrigin.maxRangeMeters = 100.0f;
		spoofOrigin.weaponType = 2u;
		spoofOrigin.baseDamage = 100u;
		assert(c0.SendDamageClaim(spoofOrigin));
		pump(6);
		assert(c1.ReceivedDamageEvents().empty());

		// 3b. Valid rayOrigin but spoofed baseDamage=100 on Colt 45 body shot -> clamped to authoritative 25 dmg!
		DamageClaim spoofDmg{};
		spoofDmg.targetPlayerId = c1.LocalPlayerId();
		spoofDmg.clientShotServerTimeMs = t;
		spoofDmg.rayOrigin = { 900.5f, -420.0f, 15.14f };
		spoofDmg.rayDir = { 1.0f, 0.0f, 0.0f };
		spoofDmg.maxRangeMeters = 40.0f;
		spoofDmg.weaponType = 2u; // Colt 45 = 25 body dmg
		spoofDmg.baseDamage = 100u;
		assert(c0.SendDamageClaim(spoofDmg));
		pump(6);
		assert(c1.ReceivedDamageEvents().size() == 1u);
		assert(c1.ReceivedDamageEvents().back().damageApplied == 25u);
		assert(c1.ReceivedDamageEvents().back().remainingHealth == 75u);

		// 3c. Remote untracked ProjectileEvent(Detonate, id=0) 80 m away -> rejected!
		NetProjectileEvent spoofBlast{};
		spoofBlast.op = NetProjectileOp::Detonate;
		spoofBlast.type = NetProjectileType::Rocket;
		spoofBlast.projectileId = 0u;
		spoofBlast.position = { 980.0f, -420.0f, 15.0f };
		assert(c0.SendProjectileEvent(spoofBlast));
		pump(6);
		NetProjectileEvent rxBlast{};
		assert(!c1.PopProjectileEvent(rxBlast));

		// 3d. EntityTempClaim out-of-bounds rejected & global entity cap enforced (<= 192).
		assert(c0.ClaimLocalAmbientEntity(9999u, NetEntityKind::Vehicle, 100u, { 99999.0f, 0.0f, 15.0f }));
		pump(3);
		assert(server.Ownership().ActiveCount() == 0u);
		for(uint32_t k = 1; k <= 210u; ++k){
			c0.ClaimLocalAmbientEntity(k, NetEntityKind::Vehicle, 100u, { 900.0f + float(k % 10), -420.0f, 15.0f });
			if((k % 20u) == 0u) pump(1);
		}
		pump(6);
		assert(server.Ownership().ActiveCount() <= 192u);
		server.Stop();
	}

	// 4. Objective mode enters PostMatch during 8 s intermission (blocking PvP farming) and resets scoreboard on rollover.
	{
		auto hub = std::make_shared<LoopbackNetworkHub>();
		CoordinatorConfig cfg{};
		cfg.manifest.hostTier = HostTier::DedicatedServer;
		cfg.manifest.mode = GameModeId::FenTy5_CaptureTheFlag;
		cfg.manifest.arena = ArenaMapId::RedLight;
		cfg.manifest.maxPlayers = 4;
		cfg.manifest.minPlayersToStart = 2;
		cfg.manifest.objectiveTargetValue = 1; // 1 capture wins round
		cfg.deterministicCryptoSeed = 0xCE11u;

		NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(server.Start());
		NetClientSession c0(cfg.manifest, "RedCap", std::make_unique<LoopbackSimTransport>(hub), 0xCE22u);
		NetClientSession c1(cfg.manifest, "BlueDef", std::make_unique<LoopbackSimTransport>(hub), 0xCE33u);
		assert(c0.Connect("127.0.0.1", server.BoundPort()));
		assert(c1.Connect("127.0.0.1", server.BoundPort()));

		uint32_t t = 0;
		auto pump = [&](int n) {
			for(int i = 0; i < n; ++i){
				t += 33;
				server.Step(t);
				c0.Step(t);
				c1.Step(t);
			}
		};
		pump(20);
		for(int s = 0; s < 12; ++s){ t += 1000u; pump(2); }
		assert(server.CurrentMatchState().phase == MatchPhase::Active);

		const Vec3 redBase = server.CurrentObjectiveState().basePos[0];
		const Vec3 bluBase = server.CurrentObjectiveState().basePos[1];
		NetVrRigSnapshot r0{}, r1{};
		r0.rootPos = bluBase;
		r1.rootPos = { redBase.x + 8.0f, redBase.y, redBase.z };
		c0.SendVrRigSnapshot(r0);
		c1.SendVrRigSnapshot(r1);
		pump(10);
		assert(server.CurrentObjectiveState().flagStatus[1] == CtfFlagStatus::Carried);

		// Score the winning capture -> server enters MatchPhase::PostMatch!
		r0.tickSeq = 2;
		r0.rootPos = redBase;
		c0.SendVrRigSnapshot(r0);
		pump(10);
		assert(server.CurrentObjectiveState().roundEnded);
		assert(server.CurrentMatchState().phase == MatchPhase::PostMatch);

		// PvP damage claim during PostMatch intermission MUST be rejected!
		DamageClaim postShot{};
		postShot.targetPlayerId = c1.LocalPlayerId();
		postShot.clientShotServerTimeMs = t;
		postShot.rayOrigin = { redBase.x, redBase.y, redBase.z + 0.14f };
		postShot.rayDir = { 1.0f, 0.0f, 0.0f };
		postShot.maxRangeMeters = 20.0f;
		postShot.weaponType = 2u;
		postShot.baseDamage = 25u;
		assert(c0.SendDamageClaim(postShot));
		pump(6);
		assert(c1.ReceivedDamageEvents().empty());

		// After 8 s intermission, round auto-rolls to Countdown -> scoreboard resets to 0!
		for(int s = 0; s < 9; ++s){ t += 1000u; pump(4); }
		assert(!server.CurrentObjectiveState().roundEnded);
		assert(server.CurrentMatchState().phase == MatchPhase::Countdown);
		PlayerScoreEntry sc0{};
		assert(server.GetPlayerScore(c0.LocalPlayerId(), sc0));
		assert(sc0.score == 0u && sc0.kills == 0u && sc0.deaths == 0u);
		server.Stop();
	}

	std::printf("  [PASS] Tier 3 single-socket WAN NAT punch, 3D objective Z-check & server anti-cheat bounds\n");
}

void TestTier4HybridRelayVoiceDspAndModePolish()
{
	// 1. Hybrid ENet + Reliable BrokerRelayTransport: direct ENet peer AND relayed symmetric-NAT
	//    peer connect simultaneously to the SAME NetCoordinator over the single ENet UDP socket!
	{
		NetRoomBroker broker;
		assert(broker.Start(0));
		const uint16_t brokerPort = broker.BoundPort();

		CoordinatorConfig cfg{};
		cfg.manifest.hostTier = HostTier::DedicatedServer;
		cfg.manifest.mode = GameModeId::FreeRoamCoop;
		cfg.manifest.arena = ArenaMapId::LibertyCity;
		cfg.manifest.maxPlayers = 4;
		cfg.port = 0;
		cfg.deterministicCryptoSeed = 0xE411u;

		std::array<uint8_t, 16> hostTok{};
		hostTok.fill(0x7Au);
		LanDiscoveryBeacon preBeacon{};
		preBeacon.maxPlayers = 4;
		preBeacon.hostTier = cfg.manifest.hostTier;
		preBeacon.mode = cfg.manifest.mode;
		preBeacon.arena = cfg.manifest.arena;
		auto hybridTx = CreateHybridEnetRelayTransport(
			CreateEnetUdpTransport(), "127.0.0.1", brokerPort, "", preBeacon, hostTok);

		NetCoordinator server(cfg, std::move(hybridTx));
		assert(server.Start());

		NetRoomBrokerClient hostBroker;
		hostBroker.SetRawSender([&server](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
			return server.SendRawDatagram(ip, p, data, len);
		});
		assert(hostBroker.SendRegister("127.0.0.1", brokerPort, server.BuildDiscoveryBeacon(), hostTok));

		uint32_t nowMs = 100;
		for(int i = 0; i < 30 && !hostBroker.LastRegisterAccepted(); ++i){
			nowMs += 10;
			broker.Poll(nowMs);
			server.Step(nowMs);
			RawDatagram raw{};
			while(server.PopInterceptedRawDatagram(raw))
				hostBroker.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
		assert(hostBroker.LastRegisterAccepted());

		// Client A connects directly via ENet UDP; Client B connects via reliable BrokerRelayTransport!
		NetClientSession cDirect(cfg.manifest, "DirectPeer", CreateEnetUdpTransport(), 0xE422u);
		NetClientSession cRelayed(cfg.manifest, "RelayedPeer",
			CreateBrokerRelayTransport("127.0.0.1", brokerPort, server.RoomCode(), 0x9988776655443322ull), 0xE433u);
		assert(cDirect.Connect("127.0.0.1", server.BoundPort()));
		assert(cRelayed.Connect("127.0.0.1", brokerPort));

		for(int i = 0; i < 60 && (cDirect.GetState() != NetClientSession::State::Connected ||
		                          cRelayed.GetState() != NetClientSession::State::Connected); ++i){
			nowMs += 16;
			broker.Poll(nowMs);
			server.Step(nowMs);
			cDirect.Step(nowMs);
			cRelayed.Step(nowMs);
			std::this_thread::sleep_for(std::chrono::milliseconds(4));
		}
		assert(cDirect.GetState() == NetClientSession::State::Connected);
		assert(cRelayed.GetState() == NetClientSession::State::Connected);
		assert(server.ConnectedPlayerCount() == 2u);
		cDirect.Disconnect();
		cRelayed.Disconnect();
		server.Stop();
		broker.Stop();
	}

	// 2. Voice narrowband 8 kHz ADPCM (84 B/frame), VoiceCaptureDsp (HPF/gate/AGC/echo ducking)
	//    & lock-free VoiceSpscFrameQueue<16>
	{
		int16_t tone[kVoiceFrameSamples]{};
		for(size_t i = 0; i < kVoiceFrameSamples; ++i)
			tone[i] = static_cast<int16_t>(9000.0 * std::sin(2.0 * 3.14159265 * 600.0 * double(i) / double(kVoiceSampleRateHz)));
		std::vector<uint8_t> enc8k;
		ImaAdpcmCodec::Encode20ms8k(tone, enc8k);
		assert(enc8k.size() == kVoiceAdpcm8kPayloadBytes && enc8k.size() == 84u);
		int16_t dec8k[kVoiceFrameSamples]{};
		assert(ImaAdpcmCodec::DecodeAny(VoiceCodecId::ImaAdpcm8k, enc8k.data(), enc8k.size(), dec8k));

		VoiceCaptureDsp dsp;
		int16_t rumble[kVoiceFrameSamples]{};
		for(size_t i = 0; i < kVoiceFrameSamples; ++i) rumble[i] = 120; // pure DC hum
		for(int k = 0; k < 4; ++k) dsp.Process20ms(rumble, 4000.0f); // loud far-end speaker
		int maxAbs = 0;
		for(size_t i = 0; i < kVoiceFrameSamples; ++i)
			maxAbs = std::max(maxAbs, std::abs(int(rumble[i])));
		assert(maxAbs < 60); // HPF + echo-ducking crushed DC/bleed

		VoiceSpscFrameQueue<16u> q;
		assert(q.Push(1u, VoiceChannelMode::TeamRadio, dec8k));
		assert(q.Push(2u, VoiceChannelMode::Proximity3D, tone));
		VoiceSpscFrameQueue<16u>::Frame f{};
		assert(q.Pop(f) && f.seq == 1u && f.mode == VoiceChannelMode::TeamRadio);
		assert(q.Pop(f) && f.seq == 2u && f.mode == VoiceChannelMode::Proximity3D);
		assert(!q.Pop(f));
	}

	// 3. Tier 4.3 Mode Polish: Server-authoritative ArenaPickupManager (RedLight/TheSewer + double-claim lock),
	//    StashTheCash 4-slot merge, CoopActivity speed/Z guard, and Explosion armour absorption!
	{
		ArenaPickupManager pm;
		pm.LoadArena(ArenaMapId::RedLight);
		assert(pm.Slots().size() == 8u);
		assert(pm.TryClaimSlot(0u, 1000u));
		assert(!pm.TryClaimSlot(0u, 2000u));  // blocked during 15 s cooldown
		assert(pm.TryClaimSlot(0u, 16500u));  // respawns after 15 s

		ObjectiveModeController stash;
		stash.Reset(GameModeId::FenTy4_StashTheCash, ArenaMapId::RedLight);
		// Pick up slot 0, then respawn all 4 slots manually by simulating full-mask drop -> must merge instead of overwrite!
		std::vector<ObjectiveScoreAward> aw;
		const Vec3 c0Pos = stash.State().cashPositions[0];
		stash.Step(1000u, { { 0u, 0u, c0Pos, true, false, 0u } }, aw);
		assert(stash.State().playerCarriedCash[0] == 500u);
		stash.OnPlayerKilled(0u, 1u, c0Pos, 1500u, aw);
		assert(stash.State().activeCashMask == 0x0Fu);

		CoopActivityController act;
		assert(act.Start(CoopActivityKind::Taxi, 0u, { 900.0f, -425.0f, 15.0f }, 1000u));
		const Vec3 tgt = act.State().targetPos;
		uint32_t cashOut = 0u;
		// Blasting past at 25 m/s -> rejected!
		act.Step(1200u, { { 0u, tgt, true, true, 25.0f } }, cashOut);
		assert(!act.State().carryingTarget);
		// Slowing down to 3 m/s at matching Z -> picked up!
		act.Step(1400u, { { 0u, tgt, true, true, 3.0f } }, cashOut);
		assert(act.State().carryingTarget);

		// Explosion PvP blast absorbs into armour first!
		auto hub = std::make_shared<LoopbackNetworkHub>();
		CoordinatorConfig eCfg{};
		eCfg.manifest.hostTier = HostTier::DedicatedServer;
		eCfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
		eCfg.manifest.arena = ArenaMapId::RedLight;
		eCfg.manifest.maxPlayers = 4;
		eCfg.manifest.minPlayersToStart = 2;
		eCfg.deterministicCryptoSeed = 0xE511u;
		NetCoordinator srv(eCfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(srv.Start());
		NetClientSession p0(eCfg.manifest, "Boomer", std::make_unique<LoopbackSimTransport>(hub), 0xE522u);
		NetClientSession p1(eCfg.manifest, "Armoured", std::make_unique<LoopbackSimTransport>(hub), 0xE533u);
		assert(p0.Connect("127.0.0.1", srv.BoundPort()));
		assert(p1.Connect("127.0.0.1", srv.BoundPort()));
		uint32_t t = 0;
		auto pump = [&](int n) {
			for(int i = 0; i < n; ++i){ t += 33; srv.Step(t); p0.Step(t); p1.Step(t); }
		};
		pump(20);
		for(int s = 0; s < 12; ++s){ t += 1000u; pump(2); }
		NetVrRigSnapshot r0{}, r1{};
		r0.rootPos = { 900.0f, -420.0f, 15.0f };
		r1.rootPos = { 905.0f, -420.0f, 15.0f };
		p0.SendVrRigSnapshot(r0);
		p1.SendVrRigSnapshot(r1);
		p1.SendPlayerHealthSync(100u, 80u, true, false);
		pump(6);
		NetProjectileEvent blast{};
		blast.op = NetProjectileOp::Detonate;
		blast.type = NetProjectileType::Grenade;
		blast.position = { 905.0f, -420.0f, 15.0f };
		assert(p0.SendProjectileEvent(blast));
		pump(6);
		assert(!p1.ReceivedDamageEvents().empty());
		// With 100 HP + 80 Armour, a ~85-100 dmg grenade blast MUST drain armour first so target survives!
		assert(!p1.ReceivedDamageEvents().back().killed);
		assert(p1.ReceivedDamageEvents().back().remainingArmour < 80u);
		srv.Stop();
	}

	std::printf("  [PASS] Tier 4 hybrid ENet+relay, voice DSP/8k/SPSC, authoritative pickups & explosion armour\n");
}

void TestTier5SecurityTofuPinningAndAntiCheat()
{
	// 1. TOFU server public-key fingerprint pinning (accept matching, reject MITM before auth)
	{
		auto hub = std::make_shared<LoopbackNetworkHub>();
		CoordinatorConfig cfg{};
		cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
		cfg.manifest.arena = ArenaMapId::Portland;
		cfg.manifest.minPlayersToStart = 1;
		cfg.lobbyPassword = "TOPSECRET";
		cfg.port = 24710;
		cfg.deterministicCryptoSeed = 0x5011u;

		NetCoordinator srv(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(srv.Start());
		const uint64_t fp = srv.ServerKeyFingerprint();
		assert(fp != 0u);
		assert(ParseKeyFingerprintHex(FormatKeyFingerprintHex(fp)) == fp);

		// Matching pinned fingerprint connects cleanly and records the server fingerprint
		NetClientSession cGood(cfg.manifest, "PinnedGood", std::make_unique<LoopbackSimTransport>(hub), 0x5022u);
		cGood.SetLobbyPassword("TOPSECRET");
		cGood.SetExpectedServerKeyFingerprint(fp);
		assert(cGood.Connect("127.0.0.1", srv.BoundPort()));

		// Mismatched fingerprint (MITM/impersonator) MUST reject before sending ClientAuth/password!
		NetClientSession cMitm(cfg.manifest, "PinnedMitm", std::make_unique<LoopbackSimTransport>(hub), 0x5033u);
		cMitm.SetLobbyPassword("TOPSECRET");
		cMitm.SetExpectedServerKeyFingerprint(fp ^ 0x12345678ull);
		assert(cMitm.Connect("127.0.0.1", srv.BoundPort()));

		uint32_t t = 0;
		for(int i = 0; i < 20; ++i){
			t += 33;
			srv.Step(t);
			cGood.Step(t);
			cMitm.Step(t);
		}
		assert(cGood.GetState() == NetClientSession::State::Connected);
		assert(cGood.ConnectedServerKeyFingerprint() == fp);
		assert(cMitm.GetState() == NetClientSession::State::Rejected);
		assert(cMitm.LastRejectReason() == RejectReason::CryptoAuthFailed);
		assert(srv.ConnectedPlayerCount() == 1u);

		// 2. PvP PlayerHealthSync self-heal clamping + WorldEntityDamage/Respray/Bomb/PoliceHeli anti-cheat
		NetClientSession cAttacker(cfg.manifest, "Attacker", std::make_unique<LoopbackSimTransport>(hub), 0x5044u);
		cAttacker.SetLobbyPassword("TOPSECRET");
		assert(cAttacker.Connect("127.0.0.1", srv.BoundPort()));
		auto pump = [&](int n) {
			for(int i = 0; i < n; ++i){
				t += 33;
				srv.Step(t);
				cGood.Step(t);
				cAttacker.Step(t);
			}
		};
		pump(20);
		assert(cAttacker.GetState() == NetClientSession::State::Connected);
		// Let 7 s spawn shield expire
		for(int s = 0; s < 9; ++s){ t += 1000u; pump(2); }

		NetVrRigSnapshot rGood{}, rAtk{};
		rGood.rootPos = { 1000.0f, -690.0f, 15.0f }; rGood.postureFlags = VR_POSTURE_ALIVE;
		rAtk.rootPos = { 1006.0f, -690.0f, 15.0f }; rAtk.postureFlags = VR_POSTURE_ALIVE;
		cGood.SendVrRigSnapshot(rGood);
		cAttacker.SendVrRigSnapshot(rAtk);
		cGood.SendPlayerHealthSync(100u, 0u, true, false);
		pump(6);

		// Shoot cGood once for 25 dmg (HP 100 -> 75)
		DamageClaim shot{};
		shot.targetPlayerId = cGood.LocalPlayerId();
		shot.clientShotServerTimeMs = t;
		shot.rayOrigin = { 1006.0f, -690.0f, 15.14f };
		shot.rayDir = { -1.0f, 0.0f, 0.0f };
		shot.maxRangeMeters = 30.0f;
		shot.weaponType = 2u;
		shot.baseDamage = 25u;
		assert(cAttacker.SendDamageClaim(shot));
		pump(6);
		assert(!cGood.ReceivedDamageEvents().empty());
		assert(cGood.ReceivedDamageEvents().back().remainingHealth == 75u);

		// Wait > 2 s past recentPvpHit, then attempt unauthorized self-heal back to 100 HP / 100 Armour
		t += 2200u;
		pump(2);
		cGood.SendPlayerHealthSync(100u, 100u, true, false);
		pump(4);
		// Shoot again for 25 dmg -> must drop from 75 -> 50 (self-heal was clamped!)
		shot.clientShotServerTimeMs = t;
		assert(cAttacker.SendDamageClaim(shot));
		pump(6);
		assert(cGood.ReceivedDamageEvents().back().remainingHealth == 50u);

		// Now take an authoritative Health pickup, wait past 1.5 s hit window, then sync 100 HP -> allowed!
		t += 1600u;
		pump(2);
		cGood.SendPickupTaken(SharedPickupKind::Health, rGood.rootPos, 0u);
		pump(3);
		cGood.SendPlayerHealthSync(100u, 0u, true, false);
		pump(4);
		shot.clientShotServerTimeMs = t;
		assert(cAttacker.SendDamageClaim(shot));
		pump(6);
		assert(cGood.ReceivedDamageEvents().back().remainingHealth == 75u);

		// Far-away vehicle respray, bomb, and excessive WorldEntityDamage MUST be rejected
		const uint16_t farVehId = srv.ServerSpawnWorldEntity(NetEntityKind::Vehicle, 110u, { 1400.0f, -690.0f, 15.0f });
		assert(farVehId != kInvalidEntityId);
		cAttacker.SendWorldEntityDamage(farVehId, 5000u, 2u); // > 1000 dmg
		cAttacker.SendWorldEntityDamage(farVehId, 200u, 2u);  // > 165 m range
		cAttacker.SendRespray(farVehId, 3u, 4u);              // > 18 m, not owner
		cAttacker.SendVehicleBombSync(farVehId, 1u, false);   // > 18 m, not owner
		pump(6);
		const ManagedNetEntity *farVeh = srv.Ownership().Find(farVehId);
		assert(farVeh != nullptr && farVeh->health == 1000u && farVeh->colour1 == 0xFFu && farVeh->bombType == 0u);

		// PoliceHeliUpdate: non-finite rejected, and active slot cannot be hijacked by another peer
		NetPoliceHeliState badHeli{};
		badHeli.heliSlot = 0u;
		badHeli.phase = HELI_PHASE_ACTIVE;
		badHeli.position = { std::numeric_limits<float>::quiet_NaN(), 0.0f, 50.0f };
		cGood.SendPoliceHeliUpdate(badHeli, true);
		pump(4);
		assert(!srv.CurrentPoliceHeliState(0u).IsActive());

		NetPoliceHeliState validHeli{};
		validHeli.heliSlot = 0u;
		validHeli.phase = HELI_PHASE_ACTIVE;
		validHeli.heliId = 77u;
		validHeli.position = { 1010.0f, -690.0f, 45.0f };
		cGood.SendPoliceHeliUpdate(validHeli, true);
		pump(4);
		assert(srv.CurrentPoliceHeliState(0u).heliId == 77u);

		NetPoliceHeliState hijackHeli = validHeli;
		hijackHeli.heliId = 88u;
		cAttacker.SendPoliceHeliUpdate(hijackHeli, true);
		pump(4);
		assert(srv.CurrentPoliceHeliState(0u).heliId == 77u); // Hijack blocked!

		srv.Stop();
	}

	// 3. StoryCoop GarageDoorSync restricted to Script Lead only
	{
		auto hub = std::make_shared<LoopbackNetworkHub>();
		CoordinatorConfig scfg{};
		scfg.manifest.mode = GameModeId::StoryCoop;
		scfg.manifest.arena = ArenaMapId::LibertyCity;
		scfg.port = 24715;
		scfg.deterministicCryptoSeed = 0x5099u;
		NetCoordinator srv(scfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(srv.Start());
		NetClientSession lead(scfg.manifest, "Lead", std::make_unique<LoopbackSimTransport>(hub), 0x50AAu);
		NetClientSession crew(scfg.manifest, "Crew", std::make_unique<LoopbackSimTransport>(hub), 0x50BBu);
		assert(lead.Connect("127.0.0.1", srv.BoundPort()));
		assert(crew.Connect("127.0.0.1", srv.BoundPort()));
		uint32_t t = 0;
		for(int i = 0; i < 20; ++i){ t += 33; srv.Step(t); lead.Step(t); crew.Step(t); }
		assert(lead.IsLocalScriptLead() && !crew.IsLocalScriptLead());
		crew.SendGarageDoorSync(5u, 1u, 128u);
		for(int i = 0; i < 6; ++i){ t += 33; srv.Step(t); lead.Step(t); crew.Step(t); }
		GarageDoorNotification gn{};
		assert(!lead.PopGarageDoorEvent(gn)); // Non-lead blocked!
		lead.SendGarageDoorSync(5u, 1u, 200u);
		for(int i = 0; i < 6; ++i){ t += 33; srv.Step(t); lead.Step(t); crew.Step(t); }
		assert(crew.PopGarageDoorEvent(gn) && gn.garageIndex == 5u && gn.doorRatioQ == 200u);
		srv.Stop();
	}

	std::printf("  [PASS] Tier 5 TOFU server key pinning & anti-cheat validation\n");
}

void TestPostTier5WanBrowserAndPostMatchVoting()
{
	// 1. Opt-in Public WAN Server Browser (private/invite-only rooms stay hidden)
	{
		NetRoomBroker broker;
		assert(broker.Start(0));
		const uint16_t bPort = broker.BoundPort();

		NetRoomBrokerClient hostPub, hostPriv, browserCli;
		assert(hostPub.Start(0));
		assert(hostPriv.Start(0));
		assert(browserCli.Start(0));

		LanDiscoveryBeacon pubB{};
		pubB.roomCode = "LC-PUB7";
		pubB.gamePort = 23314;
		pubB.hostTier = HostTier::DedicatedServer;
		pubB.engine = EngineVariant::Classic;
		pubB.weapons = WeaponTableVariant::StockGta3;
		pubB.mode = GameModeId::FenTy2_TeamDeathmatch;
		pubB.arena = ArenaMapId::Chinatown;
		pubB.activePlayers = 5;
		pubB.maxPlayers = 16;
		pubB.serverName = "Public TDM";
		std::array<uint8_t, 16> tok1{}; tok1.fill(0x11u);
		assert(hostPub.SendRegister("127.0.0.1", bPort, pubB, tok1, /*publicListed=*/true, /*hasPassword=*/false));

		LanDiscoveryBeacon privB = pubB;
		privB.roomCode = "LC-PRV9";
		privB.serverName = "Invite Only Crew";
		std::array<uint8_t, 16> tok2{}; tok2.fill(0x22u);
		assert(hostPriv.SendRegister("127.0.0.1", bPort, privB, tok2, /*publicListed=*/false, /*hasPassword=*/true));

		for(int i = 0; i < 10; ++i){
			broker.Poll(100u + static_cast<uint32_t>(i * 10));
			hostPub.Poll(100u);
			hostPriv.Poll(100u);
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		assert(hostPub.LastRegisterAccepted() && hostPriv.LastRegisterAccepted());

		assert(browserCli.SendPublicRoomListRequest("127.0.0.1", bPort));
		for(int i = 0; i < 15 && !browserCli.HasPublicRoomList(); ++i){
			broker.Poll(300u + static_cast<uint32_t>(i * 10));
			browserCli.Poll(300u);
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		assert(browserCli.HasPublicRoomList());
		assert(browserCli.PublicRooms().size() == 1u);
		const auto &listed = browserCli.PublicRooms()[0];
		assert(listed.roomCode == "LC-PUB7");
		assert(listed.serverName == "Public TDM");
		assert(listed.activePlayers == 5u && listed.maxPlayers == 16u);
		assert(listed.mode == GameModeId::FenTy2_TeamDeathmatch && listed.arena == ArenaMapId::Chinatown);
		assert(!listed.hasPassword);

		browserCli.Stop();
		hostPub.Stop();
		hostPriv.Stop();
		broker.Stop();
	}

	// 2. Post-Match Map / Mode Voting & Automatic Rotation on Rematch
	{
		auto hub = std::make_shared<LoopbackNetworkHub>();
		CoordinatorConfig cfg{};
		cfg.manifest.mode = GameModeId::FenTy0_Deathmatch;
		cfg.manifest.arena = ArenaMapId::Portland;
		cfg.manifest.minPlayersToStart = 1;
		cfg.manifest.matchKillLimit = 5;
		cfg.matchKillLimit = 5;
		cfg.port = 24722;
		cfg.deterministicCryptoSeed = 0x6011u;

		NetCoordinator srv(cfg, std::make_unique<LoopbackSimTransport>(hub));
		assert(srv.Start());
		NetClientSession c0(cfg.manifest, "VoterA", std::make_unique<LoopbackSimTransport>(hub), 0x6022u);
		NetClientSession c1(cfg.manifest, "VoterB", std::make_unique<LoopbackSimTransport>(hub), 0x6033u);
		assert(c0.Connect("127.0.0.1", srv.BoundPort()));
		assert(c1.Connect("127.0.0.1", srv.BoundPort()));
		uint32_t t = 0;
		auto pump = [&](int n) {
			for(int i = 0; i < n; ++i){ t += 33; srv.Step(t); c0.Step(t); c1.Step(t); }
		};
		pump(20);
		// Let 7 s spawn shield expire
		for(int s = 0; s < 9; ++s){ t += 1000u; pump(2); }

		// Position both players and score 5 quick headshot kills to trigger PostMatch
		NetVrRigSnapshot r0{}, r1{};
		r0.rootPos = { 1000.0f, -690.0f, 15.0f }; r0.postureFlags = VR_POSTURE_ALIVE;
		r1.rootPos = { 1006.0f, -690.0f, 15.0f }; r1.postureFlags = VR_POSTURE_ALIVE;
		for(int k = 0; k < 5; ++k){
			c1.SendPlayerHealthSync(100u, 0u, true, false);
			for(int f = 0; f < 4; ++f){
				c0.SendVrRigSnapshot(r0);
				c1.SendVrRigSnapshot(r1);
				pump(2);
			}
			// Wait past 7 s respawn shield for subsequent kills
			if(k > 0){
				for(int s = 0; s < 8; ++s){ t += 1000u; pump(2); }
				c0.SendVrRigSnapshot(r0);
				c1.SendVrRigSnapshot(r1);
				pump(2);
			}
			DamageClaim hs{};
			hs.targetPlayerId = c1.LocalPlayerId();
			hs.clientShotServerTimeMs = t;
			hs.rayOrigin = { 1000.0f, -690.0f, r1.WorldHeadCenter().z };
			hs.rayDir = { 1.0f, 0.0f, 0.0f };
			hs.maxRangeMeters = 30.0f;
			hs.weaponType = 2u;
			hs.baseDamage = 100u;
			assert(c0.SendDamageClaim(hs));
			pump(5);
			// Mark c1 alive again for next kill
			if(k < 4){
				c1.SendPlayerHealthSync(0u, 0u, false, false);
				pump(2);
				c1.SendPlayerHealthSync(100u, 0u, true, false);
				pump(2);
			}
		}
		assert(srv.CurrentMatchState().phase == MatchPhase::PostMatch);
		assert(c0.CurrentMapVoteState().active && c0.CurrentMapVoteState().optionCount == 3u);

		const MapVoteCandidate chosen = c0.CurrentMapVoteState().options[1];
		assert(c0.SendMapVote(1u));
		assert(c1.SendMapVote(1u));
		pump(6);
		assert(c0.CurrentMapVoteState().options[1].votes == 2u);
		assert(c0.CurrentMapVoteState().winningIndex == 1u);

		// Advance past 8 s PostMatch podium -> server rotates mode & arena to option 1!
		for(int s = 0; s < 10; ++s){ t += 1000u; pump(2); }
		assert(srv.Manifest().mode == chosen.mode);
		assert(srv.Manifest().arena == chosen.arena);
		assert(c0.MapVoteRotationSeq() >= 1u);
		assert(c0.ServerManifest().mode == chosen.mode && c0.ServerManifest().arena == chosen.arena);
		assert(c1.ServerManifest().mode == chosen.mode && c1.ServerManifest().arena == chosen.arena);
		srv.Stop();
	}

	std::printf("  [PASS] Post-Tier 5 opt-in public WAN server browser & post-match map/mode voting\n");
}

} // namespace

int main()
{
	std::printf("Running Phase 3 multiplayer tests...\n");
	TestObjectiveModesAllSix();
	TestVoiceCodecVadJitterAndHrtfSpatializer();
	TestLiveUdpRoomBroker();
	TestLiveEnetPhase3CtfPingAndVoice();
	TestScriptManifestHashing();
	TestTier3SingleSocketWanPunchObjectivesAndSecurity();
	TestTier4HybridRelayVoiceDspAndModePolish();
	TestTier5SecurityTofuPinningAndAntiCheat();
	TestPostTier5WanBrowserAndPostMatchVoting();
	std::printf("All Phase 3 multiplayer tests PASSED.\n");
	return 0;
}
