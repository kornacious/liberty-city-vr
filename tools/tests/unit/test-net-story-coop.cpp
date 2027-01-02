#include "NetCoordinator.h"
#include "NetMpConfigStore.h"
#include "QuestPagerInbox.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <thread>
#include <vector>

int main()
{
	using namespace lcvr::net;

	// Use DedicatedServer tier to verify StoryCoop enforces hard 4-player cap AND
	// supports Designated Script Lead election, manual transfer, and failover!
	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 10, 0, 0, 0xC00B28u });

	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.mode = GameModeId::StoryCoop;
	cfg.manifest.arena = ArenaMapId::Portland; // Should force LibertyCity
	cfg.manifest.maxPlayers = 16;              // Should clamp to 4
	cfg.manifest.coopDifficulty = CoopDifficultyPreset::Hard;
	cfg.manifest.coopSharedLives = 2;
	cfg.manifest.coopCampaignId = 0x1122334455667788ull;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x5100u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	assert(server.Start());
	assert(server.Manifest().maxPlayers == 4u);
	assert(server.Manifest().arena == ArenaMapId::LibertyCity);

	SessionManifest clientMan{};
	clientMan.hostTier = HostTier::DesktopPcvr;
	clientMan.mode = GameModeId::StoryCoop;

	std::vector<std::unique_ptr<NetClientSession>> clients;
	for(int i = 0; i < 5; ++i){
		clients.push_back(std::make_unique<NetClientSession>(
			clientMan, "Crew" + std::to_string(i),
			std::make_unique<LoopbackSimTransport>(hub), 0x7000u + static_cast<uint64_t>(i) * 17u));
	}

	uint32_t t = 100u;
	auto pump = [&](int steps, uint32_t dt = 20u) {
		for(int s = 0; s < steps; ++s){
			t += dt;
			server.Step(t);
			for(auto &c : clients){
				if(c) c->Step(t);
			}
		}
	};

	// Connect 4 clients -> all succeed; 5th client must be rejected as ServerFull!
	for(int i = 0; i < 4; ++i)
		assert(clients[i]->Connect("127.0.0.1", kDefaultGamePort));
	pump(15);
	for(int i = 0; i < 4; ++i)
		assert(clients[i]->GetState() == NetClientSession::State::Connected);

	// 5th client must be blocked by the 4-player hard cap (either at transport bind slot limit or ServerFull reject).
	if(clients[4]->Connect("127.0.0.1", kDefaultGamePort)){
		pump(15);
		assert(clients[4]->GetState() == NetClientSession::State::Rejected);
		assert(clients[4]->LastRejectReason() == RejectReason::ServerFull);
	}
	assert(server.ConnectedPlayerCount() == 4u);

	// 1. Dedicated server auto-elected Client 0 as Script Lead.
	assert(server.ScriptLeadPlayerId() == clients[0]->LocalPlayerId());
	assert(clients[0]->IsLocalScriptLead());
	assert(!clients[1]->IsLocalScriptLead());

	// 2. Lead claims a MISSION_VEHICLE -> MissionAuthoritative, never reaped, non-lead can drive it
	//    and custody cleanly returns to Lead on exit!
	assert(clients[0]->ClaimLocalAmbientEntity(1001u, NetEntityKind::Vehicle, 110u,
	                                           { 892.0f, -426.0f, 15.0f }, 0u, 1u, 1u, -2, -2,
	                                           /*isMissionEntity=*/true));
	pump(10);
	EntityAssignNetIdEvent assigned{};
	assert(clients[0]->PopAssignedEntityNetId(assigned));
	const uint16_t missionVehId = assigned.entityId;
	const ManagedNetEntity *mv = server.Ownership().Find(missionVehId);
	assert(mv != nullptr && mv->isMissionEntity && mv->tier == OwnershipTier::MissionAuthoritative);

	// Non-lead client 1 takes driver seat 0 of mission vehicle.
	assert(clients[1]->RequestVehicleSeat(missionVehId, 0u, 4u));
	pump(10);
	mv = server.Ownership().Find(missionVehId);
	assert(mv != nullptr && mv->ownerPlayerId == clients[1]->LocalPlayerId() && mv->isMissionEntity);

	// Non-lead exits -> ownership automatically returns to Script Lead (client 0)!
	assert(clients[1]->RequestLeaveVehicleSeat(missionVehId));
	pump(10);
	mv = server.Ownership().Find(missionVehId);
	assert(mv != nullptr && mv->ownerPlayerId == clients[0]->LocalPlayerId());

	// 3. Lead starts a mission & broadcasts blips, cutscene, money payout, and hideout garages.
	CoopMissionStateSnapshot ms{};
	ms.phase = CoopMissionPhase::MissionActive;
	ms.missionSeq = 1u;
	ms.missionTitle = "DRIVE MISTY FOR ME";
	ms.objectiveText = "PICK UP MISTY AT THE CLINIC";
	ms.islandUnlockMask = 0x01u;
	assert(clients[0]->SendCoopMissionState(ms));

	CoopMissionBlipBatch bb{};
	bb.missionSeq = 1u;
	bb.blips.push_back({ 0u, CoopBlipKind::Entity, missionVehId, { 892.0f, -426.0f, 15.0f }, 2u, 0u, 3u, true, 1.5f });
	assert(clients[0]->SendCoopMissionBlips(bb));

	CoopCutsceneSyncEvent cut{};
	cut.action = CoopCutsceneAction::Start;
	cut.cutsceneName = "L1_LG";
	cut.regroupPos = { 895.0f, -420.0f, 15.0f };
	assert(clients[0]->SendCoopCutsceneSync(cut));

	CoopMoneyNotification money{};
	money.deltaOrAmount = 5000;
	money.reason = CoopMoneyReason::MissionPayout;
	money.label = "DRIVE MISTY FOR ME";
	assert(clients[0]->SendCoopMoneyEvent(money));

	CoopHideoutGarageSnapshot gar{};
	gar.importExportBitmask0 = 0x00000005u;
	gar.storedCars.push_back({ 0u, 0u, 110u, 3u, 3u, -2, -2, 0u, 0x01u });
	assert(clients[0]->SendCoopHideoutGarageSync(gar));

	pump(10);
	assert(clients[1]->CurrentStoryCoopMissionState().missionTitle == "DRIVE MISTY FOR ME");
	assert(clients[1]->CurrentStoryCoopBlips().blips.size() == 1u);
	assert(clients[1]->CurrentStoryCoopGarages().storedCars.size() == 1u);
	CoopCutsceneSyncEvent rxCut{};
	assert(clients[1]->PopCoopCutsceneEvent(rxCut) && rxCut.cutsceneName == "L1_LG");
	CoopMoneyNotification rxMoney{};
	assert(clients[1]->PopCoopMoneyEvent(rxMoney) && rxMoney.deltaOrAmount == 5000);

	// 4. Non-lead client 2 reports objective pickup -> routed to Script Lead!
	CoopObjectiveTriggerEvent trig{};
	trig.kind = CoopObjectiveTriggerKind::MissionPickupCollected;
	trig.modelIndex = 1365u;
	trig.pos = { 910.0f, -440.0f, 15.0f };
	assert(clients[2]->SendCoopObjectiveTrigger(trig));
	pump(10);
	CoopObjectiveTriggerEvent leadRxTrig{};
	assert(clients[0]->PopCoopObjectiveTriggerEvent(leadRxTrig));
	assert(leadRxTrig.senderPlayerId == clients[2]->LocalPlayerId());
	assert(leadRxTrig.kind == CoopObjectiveTriggerKind::MissionPickupCollected);

	// 5. Downed & Revive through coordinator!
	CoopObjectiveTriggerEvent downEv{};
	downEv.kind = CoopObjectiveTriggerKind::DownedReported;
	downEv.pos = { 900.0f, -420.0f, 15.0f };
	assert(clients[1]->SendCoopObjectiveTrigger(downEv));
	pump(5);
	const auto &downedMap = clients[0]->CurrentStoryCoopDownedStates();
	auto dIt = downedMap.find(clients[1]->LocalPlayerId());
	assert(dIt != downedMap.end() && dIt->second.lifeState == CoopPlayerLifeState::Downed);

	// 6. End-to-end chunked Co-op save mirror transfer from Lead -> Clients + Ack back to Lead!
	std::vector<uint8_t> fakeSave(10240u, 0x5Au);
	for(size_t i = 0; i < fakeSave.size(); ++i)
		fakeSave[i] = static_cast<uint8_t>((i * 31u + 7u) & 0xFFu);

	CoopSaveChunkMetaPacket smeta{};
	smeta.transferId = 9u;
	smeta.campaignId = cfg.manifest.coopCampaignId;
	smeta.upstateVariant = false;
	smeta.totalBytes = static_cast<uint32_t>(fakeSave.size());
	smeta.totalChunks = static_cast<uint16_t>((fakeSave.size() + kCoopSaveChunkBytes - 1u) / kCoopSaveChunkBytes);
	smeta.blake2bHash = ComputeCoopSaveDigest(fakeSave.data(), fakeSave.size());
	smeta.missionLabel = "DRIVE MISTY FOR ME";
	assert(clients[0]->SendCoopSaveChunkMeta(smeta));
	for(uint16_t ci = 0; ci < smeta.totalChunks; ++ci){
		const size_t off = static_cast<size_t>(ci) * kCoopSaveChunkBytes;
		const size_t len = std::min(kCoopSaveChunkBytes, fakeSave.size() - off);
		CoopSaveChunkDataPacket ch{};
		ch.transferId = smeta.transferId;
		ch.chunkIndex = ci;
		ch.bytes.assign(fakeSave.begin() + off, fakeSave.begin() + off + len);
		assert(clients[0]->SendCoopSaveChunkData(ch));
	}
	pump(15);

	CoopSaveChunkMetaPacket rxMeta{};
	assert(clients[1]->PopCoopSaveChunkMetaEvent(rxMeta));
	CoopSaveMirrorAssembler asm1;
	assert(asm1.Begin(rxMeta));
	CoopSaveChunkDataPacket rxCh{};
	bool done = false, hashOk = false;
	while(clients[1]->PopCoopSaveChunkDataEvent(rxCh)){
		assert(asm1.AcceptChunk(rxCh, done, hashOk));
	}
	assert(done && hashOk);
	assert(asm1.Buffer() == fakeSave);
	assert(clients[1]->SendCoopSaveChunkAck({ smeta.transferId, clients[1]->LocalPlayerId(), true }));
	pump(10);
	CoopSaveChunkAckPacket rxAck{};
	assert(clients[0]->PopCoopSaveChunkAckEvent(rxAck) && rxAck.verifiedOk);

	// 7. Manual Lead Transfer (client 0 -> client 2) and Failover (client 2 disconnects -> client 0)!
	assert(clients[0]->SendCoopLeadTransferRequest(clients[2]->LocalPlayerId()));
	pump(10);
	assert(server.ScriptLeadPlayerId() == clients[2]->LocalPlayerId());
	assert(clients[2]->IsLocalScriptLead());
	assert(!clients[0]->IsLocalScriptLead());

	clients[2]->Disconnect();
	pump(15);
	assert(server.ScriptLeadPlayerId() == clients[0]->LocalPlayerId());
	assert(clients[0]->IsLocalScriptLead());

	// 8. Real ENet UDP Story Co-op Listen-Host (HostVR on 127.0.0.1) + FlatClient join smoke!
	{
		CoordinatorConfig enetCfg{};
		enetCfg.manifest.hostTier = HostTier::DesktopPcvr;
		enetCfg.manifest.mode = GameModeId::StoryCoop;
		enetCfg.manifest.arena = ArenaMapId::LibertyCity;
		enetCfg.manifest.maxPlayers = 4;
		enetCfg.manifest.coopDifficulty = CoopDifficultyPreset::CoopBalanced;
		enetCfg.manifest.coopSharedLives = 3;
		enetCfg.manifest.coopCampaignId = 0xAABBCCDDEEFF0011ull;
		enetCfg.port = 0; // Ephemeral free UDP port

		NetCoordinator enetSrv(enetCfg, CreateEnetUdpTransport());
		assert(enetSrv.Start());
		const uint16_t boundPort = enetSrv.BoundPort();
		assert(boundPort != 0u);

		NetClientSession hostCli(enetCfg.manifest, "HostVR", CreateEnetUdpTransport(), 0);
		assert(hostCli.Connect("127.0.0.1", boundPort));

		// Let host connect & publish a Staunton Island rig pose BEFORE FlatClient joins,
		// so we verify the server immediately pushes Lead's pose on welcome for near-host spawn!
		uint32_t et = 0;
		for(int i = 0; i < 40 && hostCli.GetState() != NetClientSession::State::Connected; ++i){
			et += 5u;
			enetSrv.Step(et);
			hostCli.Step(et);
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		assert(hostCli.GetState() == NetClientSession::State::Connected);
		NetVrRigSnapshot hostPose{};
		hostPose.playerId = hostCli.LocalPlayerId();
		hostPose.rootPos = { 105.0f, -640.0f, 26.0f }; // Staunton Island
		hostPose.bodyYawRad = 1.25f;
		hostPose.postureFlags = VR_POSTURE_ALIVE | VR_POSTURE_GROUNDED;
		assert(hostCli.SendVrRigSnapshot(hostPose));
		for(int i = 0; i < 6; ++i){
			et += 5u;
			enetSrv.Step(et);
			hostCli.Step(et);
			std::this_thread::sleep_for(std::chrono::milliseconds(3));
		}

		SessionManifest flatMan{};
		flatMan.hostTier = HostTier::DesktopPcvr;
		flatMan.mode = GameModeId::FreeRoamCoop; // Client may have a different default mode selected pre-join!
		flatMan.coopCampaignId = 0;
		NetClientSession flatCli(flatMan, "FlatClient", CreateEnetUdpTransport(), 0);
		assert(flatCli.Connect("127.0.0.1", boundPort));

		for(int i = 0; i < 60; ++i){
			et += 5u;
			enetSrv.Step(et);
			hostCli.Step(et);
			flatCli.Step(et);
			if(flatCli.GetState() == NetClientSession::State::Connected)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		assert(hostCli.GetState() == NetClientSession::State::Connected);
		assert(flatCli.GetState() == NetClientSession::State::Connected);
		assert(enetSrv.ConnectedPlayerCount() == 2u);
		assert(hostCli.IsLocalScriptLead());
		assert(!flatCli.IsLocalScriptLead());
		assert(flatCli.ServerManifest().mode == GameModeId::StoryCoop);
		assert(flatCli.ServerManifest().maxPlayers == 4u);
		// Verify Lead's Staunton Island pose arrived immediately with welcome burst!
		NetVrRigSnapshot rxLeadPose{};
		assert(flatCli.SampleRemoteRig(hostCli.LocalPlayerId(), flatCli.EstimatedServerTimeMs(et), rxLeadPose));
		assert(std::fabs(rxLeadPose.rootPos.x - 105.0f) < 1.5f);
		assert(std::fabs(rxLeadPose.rootPos.y - (-640.0f)) < 1.5f);

		// Verify Story Co-op Listen-Host in-session reload (New Game & Load Save) keeps all
		// peers connected, despawns stale world entities, and bumps worldReloadSeq cleanly!
		const uint16_t oldVehId = enetSrv.ServerSpawnWorldEntity(
			NetEntityKind::Vehicle, 111u, { 108.0f, -642.0f, 26.0f }, OwnershipTier::CruiseOwned);
		assert(oldVehId != kInvalidEntityId);
		for(int i = 0; i < 12; ++i){
			et += 5u;
			enetSrv.Step(et);
			hostCli.Step(et);
			flatCli.Step(et);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(!enetSrv.Ownership().Entities().empty());

		assert(enetSrv.ResetWorldForCoopReload(0x1122334455667788ull, /*isNewGame=*/true));
		for(int i = 0; i < 15; ++i){
			et += 5u;
			enetSrv.Step(et);
			hostCli.Step(et);
			flatCli.Step(et);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(hostCli.GetState() == NetClientSession::State::Connected);
		assert(flatCli.GetState() == NetClientSession::State::Connected);
		assert(enetSrv.ConnectedPlayerCount() == 2u);
		assert(enetSrv.Ownership().Entities().empty());
		assert(flatCli.KnownEntities().empty());
		assert(flatCli.HasReceivedCoopMissionState());
		assert(flatCli.CurrentStoryCoopMissionState().worldReloadSeq == 1u);
		assert(flatCli.CurrentStoryCoopMissionState().worldReloadIsNewGame);

		// Second reload (Load Save) increments worldReloadSeq to 2 and preserves it across normal Lead syncs!
		assert(enetSrv.ResetWorldForCoopReload(0x9988776655443322ull, /*isNewGame=*/false));
		for(int i = 0; i < 12; ++i){
			et += 5u;
			enetSrv.Step(et);
			hostCli.Step(et);
			flatCli.Step(et);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(flatCli.CurrentStoryCoopMissionState().worldReloadSeq == 2u);
		assert(!flatCli.CurrentStoryCoopMissionState().worldReloadIsNewGame);

		CoopMissionStateSnapshot regularLeadSnap{};
		regularLeadSnap.phase = CoopMissionPhase::FreeRoamBetweenMissions;
		regularLeadSnap.worldReloadSeq = 0u; // Lead sends 0; coordinator must preserve authoritative seq=2!
		assert(hostCli.SendCoopMissionState(regularLeadSnap));
		for(int i = 0; i < 12; ++i){
			et += 5u;
			enetSrv.Step(et);
			hostCli.Step(et);
			flatCli.Step(et);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		assert(flatCli.CurrentStoryCoopMissionState().worldReloadSeq == 2u);
		assert(!flatCli.CurrentStoryCoopMissionState().worldReloadIsNewGame);

		flatCli.Disconnect();
		hostCli.Disconnect();
		enetSrv.Stop();
	}

	// 9. Multiplayer auto-saved configuration round-trip persistence test
	{
		SavedMultiplayerConfig cfg{};
		cfg.mode = GameModeId::StoryCoop;
		cfg.arena = ArenaMapId::Staunton;
		cfg.maxPlayers = 4;
		cfg.coopDifficulty = CoopDifficultyPreset::Hard;
		cfg.coopSharedLives = 2;
		cfg.coopSavePath = "/tmp/coop/coop_slot2.b";
		cfg.traffic = TrafficDensityMode::Low;
		cfg.wanted = WantedPolicy::SharedCoop;
		cfg.maxWantedStars = 4;
		cfg.cheatsAllowed = true;
		cfg.unlockAllIslands = false;
		cfg.friendlyFire = true;
		cfg.inviteOnly = true;
		cfg.lobbyPassword = "2001";
		cfg.voiceMode = VoiceChannelMode::TeamRadio;
		cfg.voiceInputMode = VoiceInputMode::PushToTalk;
		cfg.masterVoiceVolumePct = 80;
		cfg.showPlayerNameplates = false;
		cfg.directHostIp = "192.168.1.206";
		cfg.directPort = 23319;

		const std::string tmpPath = (std::filesystem::temp_directory_path() / "lcvr_test_mp_cfg.ini").string();
		assert(SaveMultiplayerConfigToFile(tmpPath, cfg));
		SavedMultiplayerConfig loaded{};
		assert(LoadMultiplayerConfigFromFile(tmpPath, loaded));
		std::error_code ec;
		std::filesystem::remove(tmpPath, ec);

		assert(loaded.mode == GameModeId::StoryCoop);
		assert(loaded.arena == ArenaMapId::Staunton);
		assert(loaded.maxPlayers == 4u);
		assert(loaded.coopDifficulty == CoopDifficultyPreset::Hard);
		assert(loaded.coopSharedLives == 2u);
		assert(loaded.coopSavePath == "/tmp/coop/coop_slot2.b");
		assert(loaded.traffic == TrafficDensityMode::Low);
		assert(loaded.wanted == WantedPolicy::SharedCoop);
		assert(loaded.maxWantedStars == 4u);
		assert(loaded.cheatsAllowed == true);
		assert(loaded.unlockAllIslands == false);
		assert(loaded.friendlyFire == true);
		assert(loaded.inviteOnly == true);
		assert(loaded.lobbyPassword == "2001");
		assert(loaded.voiceMode == VoiceChannelMode::TeamRadio);
		assert(loaded.voiceInputMode == VoiceInputMode::PushToTalk);
		assert(loaded.masterVoiceVolumePct == 80u);
		assert(loaded.showPlayerNameplates == false);
		assert(loaded.directHostIp == "192.168.1.206");
		assert(loaded.directPort == 23319u);
	}

	// 8. Extended Story Co-op codec round-trips (special models, 3D markers, full cutscene actors, NPC passengers)
	{
		CoopMissionStateSnapshot ms{};
		ms.phase = CoopMissionPhase::MissionActive;
		ms.specialCharNames = { "misty", "eight", "", "luigi" };
		ms.leadWearingPrisonOutfit = true;
		ms.leadPlayingIntro = true;
		ms.buildingSwapHash = 0x12345678u;
		ms.buildingSwaps.push_back({ { 890.9f, -416.9f, 15.0f }, 1200u, 1201u });
		ms.hiddenEntities.push_back({ { 892.9f, -425.9f, 14.5f }, 1368u });
		ms.missionObjectsHash = 0xCAFEBABEu;
		ms.missionObjects.push_back({ 1370u, { 720.0f, -938.0f, 36.0f }, { 0.0f, 0.0f, 0.0f, 1.0f }, 1u });
		ByteWriter w(512);
		ms.Encode(w);
		ByteReader r(w.Buffer().data(), w.Buffer().size());
		CoopMissionStateSnapshot out{};
		assert(out.Decode(r));
		assert(out.specialCharNames[0] == "misty");
		assert(out.specialCharNames[1] == "eight");
		assert(out.specialCharNames[2].empty());
		assert(out.specialCharNames[3] == "luigi");
		assert(out.leadWearingPrisonOutfit);
		assert(out.leadPlayingIntro);
		assert(out.buildingSwapHash == 0x12345678u);
		assert(out.buildingSwaps.size() == 1u && out.buildingSwaps[0].oldModelId == 1200u && out.buildingSwaps[0].newModelId == 1201u);
		assert(out.hiddenEntities.size() == 1u && out.hiddenEntities[0].modelId == 1368u);
		assert(out.missionObjectsHash == 0xCAFEBABEu);
		assert(out.missionObjects.size() == 1u && out.missionObjects[0].modelId == 1370u);
	}
	{
		CoopMissionBlipBatch bb{};
		bb.missionSeq = 7;
		bb.markers.push_back({ { 875.5f, -309.0f, 8.6f }, 3.5f, CoopWorldMarkerKind::ObjectiveBlue });
		bb.markers.push_back({ { 892.0f, -425.0f, 15.0f }, 1.5f, CoopWorldMarkerKind::MissionStartPurple });
		ByteWriter w(256);
		bb.Encode(w);
		ByteReader r(w.Buffer().data(), w.Buffer().size());
		CoopMissionBlipBatch out{};
		assert(out.Decode(r));
		assert(out.markers.size() == 2u);
		assert(out.markers[0].kind == CoopWorldMarkerKind::ObjectiveBlue);
		assert(out.markers[1].kind == CoopWorldMarkerKind::MissionStartPurple);
	}
	{
		CoopCutsceneSyncEvent ce{};
		ce.action = CoopCutsceneAction::Start;
		ce.cutsceneName = "L1_LG";
		ce.cutsceneTimeMs = 4250u;
		ce.cutsceneOffset = { 892.7f, -425.2f, 14.1f };
		ce.currLevel = 2;
		ce.camStartPos = { 340.0f, -938.0f, 36.0f };
		ce.specialModelNames[0] = "luigi";
		ce.specialModelNames[1] = "misty";
		ce.cutObjModelNames[0] = "cs_luigih";
		ce.actors.push_back({ 109u, 0u, -1, "luigi", "luigi" });
		ce.actors.push_back({ 113u, 1u, 0, "cs_luigih", "luigih" });
		ce.doors.push_back({ 1368u, { 892.9f, -425.9f, 14.5f }, 1.57f });
		ByteWriter w(512);
		ce.Encode(w);
		ByteReader r(w.Buffer().data(), w.Buffer().size());
		CoopCutsceneSyncEvent out{};
		assert(out.Decode(r));
		assert(out.cutsceneName == "L1_LG");
		assert(out.cutsceneTimeMs == 4250u);
		assert(std::fabs(out.cutsceneOffset.x - 892.7f) < 0.01f);
		assert(out.currLevel == 2);
		assert(std::fabs(out.camStartPos.x - 340.0f) < 0.01f);
		assert(out.specialModelNames[0] == "luigi");
		assert(out.specialModelNames[1] == "misty");
		assert(out.cutObjModelNames[0] == "cs_luigih");
		assert(out.actors.size() == 2u);
		assert(out.actors[1].isHead == 1u && out.actors[1].parentIdx == 0);
		assert(out.doors.size() == 1u && out.doors[0].modelId == 1368u);
		assert(std::fabs(out.doors[0].headingRad - 1.57f) < 0.02f);
	}
	{
		CoopScriptedCameraState sc{};
		sc.active = true;
		sc.pos = { 895.0f, -430.0f, 16.5f };
		sc.forward = { 0.0f, 1.0f, -0.15f };
		sc.up = { 0.0f, 0.15f, 1.0f };
		sc.fovDeg = 55.0f;
		ByteWriter w(128);
		sc.Encode(w);
		ByteReader r(w.Buffer().data(), w.Buffer().size());
		CoopScriptedCameraState out{};
		assert(out.Decode(r));
		assert(out.active);
		assert(std::fabs(out.pos.x - 895.0f) < 0.01f);
		assert(std::fabs(out.forward.y - 1.0f) < 0.01f);
		assert(std::fabs(out.fovDeg - 55.0f) < 0.1f);
	}

	// 9. Vehicle NPC passenger seat conflict resolution & disconnect non-civilian ped adoption
	{
		OwnershipLeaseManager tbl;
		const uint16_t vid = tbl.SpawnEntity(NetEntityKind::Vehicle, 111u, 0u, { 0, 0, 0 }, OwnershipTier::PromotedActive);
		ManagedNetEntity *ve = tbl.FindMutable(vid);
		assert(ve != nullptr);
		ve->seatOccupants[0] = 0u; // Host driving
		ve->npcPassengerModels = { 109u, 0u, 0u }; // Misty in seat 1
		// Player 1 requests seat 1 -> routed to free seat 2 (never sits on top of Misty!)
		SeatClaimOutcome s1 = tbl.TryClaimVehicleSeat(vid, 1u, 1u, 0u, 0u, false, 10u, 4u);
		assert(s1.granted && s1.assignedSeat == 2u);
		// Fill seats 1, 2, 3 with 3 mission NPCs -> player 2 denied boarding cleanly
		ve->npcPassengerModels = { 109u, 110u, 111u };
		ve->seatOccupants[2] = kInvalidPlayerId;
		SeatClaimOutcome s2 = tbl.TryClaimVehicleSeat(vid, 1u, 2u, 0u, 0u, false, 11u, 4u);
		assert(!s2.granted);

		assert(PlanPedAdoption(true, true, false, AmbientPedKind::Medic, false, true) == AdoptPlan::Convert);
		assert(PlanPedAdoption(true, true, false, AmbientPedKind::Fireman, false, true) == AdoptPlan::Convert);
		assert(PlanPedAdoption(true, true, false, AmbientPedKind::Cop, true, true) == AdoptPlan::RebuildAsCop);
	}

	// 10. Regression: 30 Hz coordinator stepping + 100 ms ReviveHoldPulse completes full VR revive
	//     AND Dedicated-Server Script Lead Control channel save-mirror burst is exempt from rate-limit kick!
	{
		auto revHub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 0, 0, 0, 0xCAFEu });
		CoordinatorConfig dCfg{};
		dCfg.manifest.hostTier = HostTier::DedicatedServer;
		dCfg.manifest.mode = GameModeId::StoryCoop;
		dCfg.manifest.maxPlayers = 4;
		dCfg.manifest.coopSharedLives = 3;
		dCfg.maxPacketsPerSec = 100u; // Low cap to verify Script Lead Control exemption
		dCfg.deterministicCryptoSeed = 0x9100u;
		NetCoordinator dedSrv(dCfg, std::make_unique<LoopbackSimTransport>(revHub));
		assert(dedSrv.Start());

		NetClientSession lead(dCfg.manifest, "DedLead", std::make_unique<LoopbackSimTransport>(revHub), 0x9101u);
		NetClientSession mate(dCfg.manifest, "DedMate", std::make_unique<LoopbackSimTransport>(revHub), 0x9102u);
		assert(lead.Connect("127.0.0.1", dedSrv.BoundPort()));
		assert(mate.Connect("127.0.0.1", dedSrv.BoundPort()));

		uint32_t rt = 1000u;
		auto step30 = [&](int ticks) {
			for(int i = 0; i < ticks; ++i){
				rt += 33u;
				dedSrv.Step(rt);
				lead.Step(rt);
				mate.Step(rt);
			}
		};
		step30(15);
		assert(lead.GetState() == NetClientSession::State::Connected);
		assert(mate.GetState() == NetClientSession::State::Connected);
		assert(lead.IsLocalScriptLead());

		// Activate mission and place both players side-by-side.
		CoopMissionStateSnapshot mActive{};
		mActive.phase = CoopMissionPhase::MissionActive;
		mActive.missionSeq = 1u;
		mActive.missionTitle = "GIVE ME LIBERTY";
		assert(lead.SendCoopMissionState(mActive));
		NetVrRigSnapshot rL{}, rM{};
		rL.rootPos = { 900.0f, -425.0f, 15.0f };
		rM.rootPos = { 901.0f, -425.0f, 15.0f };
		lead.SendVrRigSnapshot(rL);
		mate.SendVrRigSnapshot(rM);
		step30(4);

		// Down mate, then pulse ReviveHoldPulse from lead every ~100 ms (every 3 ticks at 30 Hz) for 3 s.
		CoopObjectiveTriggerEvent downEv{};
		downEv.kind = CoopObjectiveTriggerKind::DownedReported;
		downEv.pos = rM.rootPos;
		assert(mate.SendCoopObjectiveTrigger(downEv));
		step30(2);
		{
			const auto &ds = mate.CurrentStoryCoopDownedStates();
			auto it = ds.find(mate.LocalPlayerId());
			assert(it != ds.end() && it->second.lifeState == CoopPlayerLifeState::Downed);
		}
		bool revived = false;
		for(int t = 0; t < 110; ++t){
			if((t % 3) == 0){
				CoopObjectiveTriggerEvent revEv{};
				revEv.kind = CoopObjectiveTriggerKind::ReviveHoldPulse;
				revEv.auxByte = mate.LocalPlayerId();
				revEv.pos = rL.rootPos;
				assert(lead.SendCoopObjectiveTrigger(revEv));
			}
			step30(1);
			const auto &ds = mate.CurrentStoryCoopDownedStates();
			auto it = ds.find(mate.LocalPlayerId());
			if(it != ds.end() && it->second.lifeState == CoopPlayerLifeState::Alive){
				revived = true;
				break;
			}
		}
		assert(revived);

		// Send 260 save chunks in a burst (> 2x maxPacketsPerSec=100) from Dedicated-Server Script Lead:
		// must NOT be throttled or kicked, and all 260 chunks must reach mate!
		CoopSaveChunkMetaPacket meta{};
		meta.transferId = 77u;
		meta.campaignId = 0x12345678ull;
		meta.totalBytes = 260u * kCoopSaveChunkBytes;
		meta.totalChunks = 260u;
		assert(lead.SendCoopSaveChunkMeta(meta));
		for(uint16_t ci = 0; ci < 260u; ++ci){
			CoopSaveChunkDataPacket ch{};
			ch.transferId = 77u;
			ch.chunkIndex = ci;
			ch.bytes.assign(16u, static_cast<uint8_t>(ci & 0xFFu));
			assert(lead.SendCoopSaveChunkData(ch));
		}
		step30(10);
		assert(lead.GetState() == NetClientSession::State::Connected);
		assert(dedSrv.ConnectedPlayerCount() == 2u);
		size_t rxChunkCount = 0;
		CoopSaveChunkDataPacket rxCh{};
		while(mate.PopCoopSaveChunkDataEvent(rxCh))
			++rxChunkCount;
		assert(rxChunkCount == 260u);

		// Verify Tier 2 Story Co-op mission HUD/timer/counter/pickup-flag + hideout storedCars + ProfileRestore!
		CoopMissionStateSnapshot hudSnap{};
		hudSnap.phase = CoopMissionPhase::MissionActive;
		hudSnap.missionSeq = 2u;
		hudSnap.missionTitle = "ESPRESSO-2-GO!";
		hudSnap.objectiveText = "Destroy all 9 Cartel coffee stalls across Liberty City.";
		hudSnap.timerActive = true;
		hudSnap.timerMs = 420000u;
		hudSnap.counterValue = 4u;
		hudSnap.counterMax = 0u;
		hudSnap.counterLabel = "STALLS";
		hudSnap.hiddenPackagesCollected = 23u;
		CoopMissionObjectEntry pickupObj{};
		pickupObj.modelId = 1361u;
		pickupObj.pos = { 105.0f, -640.0f, 26.0f };
		pickupObj.flags = 3u; // visible + collectible mission pickup
		hudSnap.missionObjects.push_back(pickupObj);
		hudSnap.missionObjectsHash = 0x55AA1234u;
		assert(lead.SendCoopMissionState(hudSnap));

		CoopHideoutGarageSnapshot gSnap{};
		gSnap.importExportBitmask0 = 0x0Fu;
		CoopStoredCarEntry sc{};
		sc.hideoutIndex = 0u;
		sc.slotIndex = 0u;
		sc.modelId = 111u;
		sc.colour1 = 3u;
		sc.colour2 = 6u;
		gSnap.storedCars.push_back(sc);
		assert(lead.SendCoopHideoutGarageSync(gSnap));

		CoopMoneyNotification profRestore{};
		profRestore.deltaOrAmount = 42500;
		profRestore.reason = CoopMoneyReason::ProfileRestore;
		profRestore.targetPlayerId = mate.LocalPlayerId();
		profRestore.label = "CREW PROFILE RESTORED";
		assert(lead.SendCoopMoneyEvent(profRestore));

		step30(6);
		const auto &rxMs = mate.CurrentStoryCoopMissionState();
		assert(rxMs.missionTitle == "ESPRESSO-2-GO!");
		assert(rxMs.objectiveText == "Destroy all 9 Cartel coffee stalls across Liberty City.");
		assert(rxMs.timerActive && rxMs.timerMs == 420000u);
		assert(rxMs.counterValue == 4u && rxMs.counterLabel == "STALLS");
		assert(rxMs.hiddenPackagesCollected == 23u);
		assert(rxMs.missionObjects.size() == 1u && (rxMs.missionObjects[0].flags & 2u) != 0u);

		CoopHideoutGarageSnapshot rxGar{};
		bool gotGar = false;
		while(mate.PopCoopHideoutGarageEvent(rxGar))
			gotGar = true;
		assert(gotGar && rxGar.storedCars.size() == 1u && rxGar.storedCars[0].modelId == 111u);

		CoopMoneyNotification rxMon{};
		assert(mate.PopCoopMoneyEvent(rxMon));
		assert(rxMon.reason == CoopMoneyReason::ProfileRestore && rxMon.deltaOrAmount == 42500);

		// Tier 4.1 regressions: CPager text sync, CrewWarpToCoord Lead->Crew broadcast,
		// MissionObjectDamaged Crew->Lead relay, PlayerProfileSync avatarId+weaponAmmo,
		// 1020-byte .coopmeta wire round-trip, and Co-op Side-Activity between Story Co-op missions!
		hudSnap.pagerText = "EIGHT-BALL: MEET ME AT HARWOOD GARAGE.";
		hudSnap.phase = CoopMissionPhase::FreeRoamBetweenMissions;
		assert(lead.SendCoopMissionState(hudSnap));
		CoopObjectiveTriggerEvent warpEv{};
		warpEv.kind = CoopObjectiveTriggerKind::CrewWarpToCoord;
		warpEv.pos = { 1205.0f, -315.0f, 25.0f };
		assert(lead.SendCoopObjectiveTrigger(warpEv));

		CoopObjectiveTriggerEvent objDmgEv{};
		objDmgEv.kind = CoopObjectiveTriggerKind::MissionObjectDamaged;
		objDmgEv.modelIndex = 1361u;
		objDmgEv.pos = { 105.0f, -640.0f, 26.0f };
		assert(mate.SendCoopObjectiveTrigger(objDmgEv));

		CoopObjectiveTriggerEvent profEv{};
		profEv.kind = CoopObjectiveTriggerKind::PlayerProfileSync;
		profEv.money = 12345;
		profEv.avatarId = 14u;
		profEv.weaponMask = 0x001Cu;
		profEv.weaponAmmo[2] = 180u;
		profEv.weaponAmmo[4] = 48u;
		assert(mate.SendCoopObjectiveTrigger(profEv));

		step30(6);
		assert(mate.CurrentStoryCoopMissionState().pagerText == "EIGHT-BALL: MEET ME AT HARWOOD GARAGE.");
		bool gotWarp = false;
		CoopObjectiveTriggerEvent rxMateTrig{};
		while(mate.PopCoopObjectiveTriggerEvent(rxMateTrig)){
			if(rxMateTrig.kind == CoopObjectiveTriggerKind::CrewWarpToCoord &&
			   std::fabs(rxMateTrig.pos.x - 1205.0f) < 0.25f)
				gotWarp = true;
		}
		assert(gotWarp);

		bool gotObjDmg = false, gotRichProf = false;
		CoopObjectiveTriggerEvent rxLeadTrig{};
		while(lead.PopCoopObjectiveTriggerEvent(rxLeadTrig)){
			if(rxLeadTrig.kind == CoopObjectiveTriggerKind::MissionObjectDamaged && rxLeadTrig.modelIndex == 1361u)
				gotObjDmg = true;
			if(rxLeadTrig.kind == CoopObjectiveTriggerKind::PlayerProfileSync &&
			   rxLeadTrig.avatarId == 14u && rxLeadTrig.weaponAmmo[2] == 180u && rxLeadTrig.weaponAmmo[4] == 48u)
				gotRichProf = true;
		}
		assert(gotObjDmg && gotRichProf);

		// Co-op Side-Activity allowed between Story Co-op missions!
		assert(lead.SendCoopActivityAction(1u, CoopActivityKind::Rampage, { 900.0f, -425.0f, 15.0f }));
		step30(5);
		assert(mate.CurrentCoopActivityState().active &&
		       mate.CurrentCoopActivityState().kind == CoopActivityKind::Rampage);

		// 1020-byte .coopmeta wire round-trip (> old 900 B truncation).
		CoopSaveChunkMetaPacket bigMeta{};
		bigMeta.transferId = 99u;
		bigMeta.campaignId = 0xDEADBEEFull;
		bigMeta.totalBytes = 4096u;
		bigMeta.totalChunks = 5u;
		bigMeta.metadataText.assign(1020u, 'M');
		ByteWriter bw(1200);
		bigMeta.Encode(bw);
		ByteReader br(bw.Buffer().data(), bw.Size());
		CoopSaveChunkMetaPacket decMeta{};
		assert(decMeta.Decode(br));
		assert(decMeta.metadataText.size() == 1020u);

		// CutsceneVehicleYield: Lead->Crew relay works; non-lead cannot spoof it.
		CoopObjectiveTriggerEvent yieldEv{};
		yieldEv.kind = CoopObjectiveTriggerKind::CutsceneVehicleYield;
		yieldEv.auxByte = static_cast<uint8_t>(mate.LocalPlayerId() + 1u);
		yieldEv.pos = { 1191.5f, -870.0f, 15.0f };
		assert(lead.SendCoopObjectiveTrigger(yieldEv));
		CoopObjectiveTriggerEvent spoofYield = yieldEv;
		spoofYield.auxByte = static_cast<uint8_t>(lead.LocalPlayerId() + 1u);
		assert(mate.SendCoopObjectiveTrigger(spoofYield));
		step30(6);
		bool gotYieldOnMate = false;
		while(mate.PopCoopObjectiveTriggerEvent(rxMateTrig)){
			if(rxMateTrig.kind == CoopObjectiveTriggerKind::CutsceneVehicleYield &&
			   rxMateTrig.auxByte == static_cast<uint8_t>(mate.LocalPlayerId() + 1u) &&
			   std::fabs(rxMateTrig.pos.x - 1191.5f) < 0.25f)
				gotYieldOnMate = true;
		}
		assert(gotYieldOnMate);
		bool leadGotSpoofYield = false;
		while(lead.PopCoopObjectiveTriggerEvent(rxLeadTrig)){
			if(rxLeadTrig.kind == CoopObjectiveTriggerKind::CutsceneVehicleYield)
				leadGotSpoofYield = true;
		}
		assert(!leadGotSpoofYield);
	}

	// 11. Non-lead proximity retention (<=250 m), Cipriani's Chauffeur & live vehicle obstruction,
	//     >250 m road-vehicle teleport vs on-foot fallback, passenger follow, and Lead promotion policy.
	{
		assert(IsIntroCutsceneRequiringMandatoryRegroup("BET"));
		assert(IsIntroCutsceneRequiringMandatoryRegroup("jb"));
		assert(!IsIntroCutsceneRequiringMandatoryRegroup("L1_LG"));
		assert(!IsIntroCutsceneRequiringMandatoryRegroup("J4_ETH"));

		assert(IsCiprianiChauffeurCutscene("J4_ETH", ""));
		assert(IsCiprianiChauffeurCutscene("joey4", ""));
		assert(IsCiprianiChauffeurCutscene("", "Cipriani's Chauffeur"));
		assert(!IsCiprianiChauffeurCutscene("L1_LG", "Luigi's Girls"));

		const CoopObstructionZone joeyInt = MakeJoeyGarageInteriorZone();
		assert(joeyInt.active);
		assert(IsPointInsideJoeyGarageInterior({ 1185.0f, -859.0f, 15.0f }, 0.5f));  // interior center
		assert(IsPointInsideJoeyGarageInterior({ 1191.54f, -866.05f, 14.0f }, 0.5f)); // jogarageint
		assert(IsPointInsideJoeyGarageInterior({ 1191.18f, -851.10f, 14.0f }, 0.5f)); // jolightbeams
		assert(IsPointInsideJoeyGarageInterior({ 1191.43f, -867.41f, 15.0f }, 0.5f)); // joeysdoor threshold
		assert(!IsPointInsideJoeyGarageInterior({ 1191.69f, -870.0f, 15.0f }, 0.5f)); // outside mission marker
		assert(!IsPointInsideJoeyGarageInterior({ 1197.79f, -879.08f, 14.0f }, 0.5f)); // outside Trenton road
		assert(!IsPointInsideJoeyGarageInterior({ 1185.0f, -859.0f, 32.0f }, 0.5f));  // elevated Z

		const CoopObstructionZone joey = MakeCiprianiChauffeurJoeyGarageCorridor();
		assert(joey.active);
		assert(IsPointInCoopObstructionZone({ 1185.0f, -859.0f, 15.0f }, 0.8f, joey));  // inside garage
		assert(IsPointInCoopObstructionZone({ 1195.0f, -873.0f, 15.0f }, 2.6f, joey));  // SE driveway exit
		assert(IsPointInCoopObstructionZone({ 1197.79f, -879.08f, 14.5f }, 2.6f, joey)); // street apron in front
		assert(!IsPointInCoopObstructionZone({ 1215.0f, -892.0f, 15.0f }, 0.8f, joey)); // far across street
		assert(!IsPointInCoopObstructionZone({ 1215.0f, -850.0f, 15.0f }, 0.8f, joey)); // street NE of building
		assert(!IsPointInCoopObstructionZone({ 1185.0f, -859.0f, 32.0f }, 0.8f, joey)); // elevated Z

		const Vec3 vehDest{ 1040.0f, -500.0f, 15.0f };
		const CoopObstructionZone dyn = MakeScriptedVehicleCorridor(
			{ 1000.0f, -500.0f, 15.0f }, { 0.0f, 1.0f, 0.0f }, &vehDest);
		assert(dyn.active);
		assert(IsPointInCoopObstructionZone({ 1020.0f, -500.0f, 15.0f }, 0.8f, dyn)); // in path toward dest
		assert(!IsPointInCoopObstructionZone({ 1020.0f, -512.0f, 15.0f }, 0.8f, dyn)); // beside corridor

		const Vec3 leadPos{ 1197.8f, -879.1f, 14.5f };

		// Within 250 m (no obstruction): retain regardless of foot/car/non-road/passenger
		CoopRegroupInput in{};
		in.reason = CoopRegroupTriggerReason::CutsceneEnd;
		in.leadPos = leadPos;
		in.playerPos = { leadPos.x + 180.0f, leadPos.y + 120.0f, leadPos.z }; // ~216 m <= 250 m
		in.vehicleRole = CoopPlayerVehicleRole::OnFoot;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::RetainPosition);
		in.vehicleRole = CoopPlayerVehicleRole::DriverRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::RetainPosition);
		in.vehicleRole = CoopPlayerVehicleRole::DriverNonRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::RetainPosition);
		in.vehicleRole = CoopPlayerVehicleRole::PassengerInPlayerVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::RetainPosition);

		// Sealed garage interior (e.g., Dead Skunk in the Trunk at Joey's garage, 16 m from Lead):
		// NEVER retain inside a sealed garage even when close-by!
		in.playerPos = { 1185.0f, -859.0f, 15.0f };
		in.playerInsideSealedGarage = true;
		in.vehicleRole = CoopPlayerVehicleRole::OnFoot;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::NudgeClearOfObstructionOnFoot);
		in.vehicleRole = CoopPlayerVehicleRole::DriverRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::NudgeClearOfObstructionWithVehicle);
		in.playerInsideSealedGarage = false;

		// Cipriani's Chauffeur obstruction check within 250 m:
		// Outside Joey's garage exit -> retained; inside corridor -> nudged clear!
		in.obstructionZone = joey;
		in.playerPos = { 1215.0f, -892.0f, 15.0f };
		in.vehicleRole = CoopPlayerVehicleRole::OnFoot;
		in.entityRadiusMeters = 0.8f;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::RetainPosition);

		in.playerPos = { 1195.0f, -873.0f, 15.0f }; // standing in SE driveway exit
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::NudgeClearOfObstructionOnFoot);

		in.vehicleRole = CoopPlayerVehicleRole::DriverRoadVehicle;
		in.entityRadiusMeters = 2.6f;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::NudgeClearOfObstructionWithVehicle);

		in.vehicleRole = CoopPlayerVehicleRole::PassengerInPlayerVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::FollowDriverVehicle);

		// Beyond 250 m: road driver -> vehicle road teleport; passenger -> follow driver; others -> on foot
		in.obstructionZone = {};
		in.playerPos = { leadPos.x + 300.0f, leadPos.y, leadPos.z }; // 300 m > 250 m
		in.vehicleRole = CoopPlayerVehicleRole::DriverRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::TeleportWithVehicleToRoadNearLead);

		in.vehicleRole = CoopPlayerVehicleRole::PassengerInPlayerVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::FollowDriverVehicle);

		in.vehicleRole = CoopPlayerVehicleRole::DriverNonRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::TeleportOnFootNearLead);

		in.vehicleRole = CoopPlayerVehicleRole::PassengerInNpcOrNonRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::TeleportOnFootNearLead);

		in.vehicleRole = CoopPlayerVehicleRole::OnFoot;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::TeleportOnFootNearLead);

		// Script Lead promotion/failover follows the exact same 250 m + road vehicle rules
		in.reason = CoopRegroupTriggerReason::ScriptLeadPromoted;
		in.playerPos = { leadPos.x + 100.0f, leadPos.y, leadPos.z };
		in.vehicleRole = CoopPlayerVehicleRole::DriverRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::RetainPosition);
		in.playerPos = { leadPos.x + 260.0f, leadPos.y, leadPos.z };
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::TeleportWithVehicleToRoadNearLead);

		// Mandatory intro/reload forces on-foot regroup even within 250 m
		in.reason = CoopRegroupTriggerReason::CutsceneEnd;
		in.playerPos = { leadPos.x + 20.0f, leadPos.y, leadPos.z };
		in.mandatoryIntroOrReload = true;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::TeleportOnFootNearLead);

		// Garage trap rescue: road driver nudges vehicle clear, on-foot teleports near Lead
		in.mandatoryIntroOrReload = false;
		in.reason = CoopRegroupTriggerReason::GarageTrapForced;
		in.vehicleRole = CoopPlayerVehicleRole::DriverRoadVehicle;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::NudgeClearOfObstructionWithVehicle);
		in.vehicleRole = CoopPlayerVehicleRole::OnFoot;
		assert(DecideCoopNonLeadRegroup(in) == CoopRegroupDecisionKind::TeleportOnFootNearLead);
	}

	// 12. Cutscene color-tagged long subtitle (<=240 B) + long native pager (<=192 B) round-trip
	//     and QuestPagerInbox native-only sequence tracking (ignoring synthetic net alerts).
	{
		CoopMissionStateSnapshot snap{};
		snap.phase = CoopMissionPhase::CutscenePlaying;
		snap.objectiveText = "~r~One of my girls needs a ride so grab a car and pick up Misty from the clinic. Then bring her back here, and do not scratch the paint on the way back to Luigi's Club!";
		snap.pagerText = "8-Ball: Drop by my place in Harwood when you've got a moment, I've got some work lined up with Joey Leone down in Trenton.";
		snap.pagerSeq = 7u;
		ByteWriter w(512);
		snap.Encode(w);
		ByteReader r(w.Buffer().data(), w.Buffer().size());
		CoopMissionStateSnapshot dec{};
		assert(dec.Decode(r));
		assert(dec.phase == CoopMissionPhase::CutscenePlaying);
		assert(dec.objectiveText == snap.objectiveText);
		assert(dec.pagerText == snap.pagerText);
		assert(dec.pagerSeq == 7u);

		// Backward-compatibility: packet without trailing pagerSeq still decodes with pagerSeq == 0.
		assert(w.Buffer().size() > 2u);
		ByteReader legacyR(w.Buffer().data(), w.Buffer().size() - 2u);
		CoopMissionStateSnapshot legacyDec{};
		legacyDec.pagerSeq = 99u;
		assert(legacyDec.Decode(legacyR));
		assert(legacyDec.pagerText == snap.pagerText);
		assert(legacyDec.pagerSeq == 0u);

		auto &inbox = QuestPagerInbox::Instance();
		inbox.Clear();
		assert(inbox.LatestNativePagerSeq() == 0u);
		inbox.Push("NET HOST STARTED", 12, 0, /*fromNativePager=*/false);
		assert(inbox.LatestNativePagerSeq() == 0u);
		assert(inbox.LatestNativePagerText().empty());
		const uint16_t wideNative[] = { 'J','o','e','y',':',' ','C','o','m','e',' ','s','e','e',' ','m','e', 0 };
		QuestPagerInbox::RecordWide(wideNative, 14, 30);
		assert(inbox.LatestNativePagerSeq() == 1u);
		assert(inbox.LatestNativePagerText() == "Joey: Come see me");
		inbox.Push("CO-OP CAMPAIGN SAVED", 14, 31, /*fromNativePager=*/false);
		assert(inbox.LatestNativePagerSeq() == 1u);
		assert(inbox.LatestNativePagerText() == "Joey: Come see me");
		inbox.Clear();
	}

	std::printf("PASS test-net-story-coop\n");
	return 0;
}
