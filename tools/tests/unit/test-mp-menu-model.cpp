#include "NetMpConfigStore.h"
#include "NetMultiplayerMenuModel.h"

#include <cassert>
#include <cstdio>

int main()
{
	using namespace lcvr::net;

	MpMenuSnapshotInput in{};
	in.inMainMenu = true;
	in.offline = true;
	in.selectedMode = GameModeId::StoryCoop;
	in.localEngineVariant = EngineVariant::Classic;
	in.localWeaponVariant = WeaponTableVariant::StockGta3;
	in.localHostTier = HostTier::DedicatedServer;
	in.selectedMaxPlayers = 16; // Should clamp to 4 for StoryCoop
	in.selectedCoopSaveLabel = "SLOT 1: LUIGIS GIRLS";
	in.selectedCoopSaveIsExisting = true;
	in.localLanIp = "192.168.1.42";

	// 1. PLAY / HOST tab shows Story Co-op campaign save controls, active variant, and locks arena to Liberty City.
	const auto playPage = BuildMultiplayerMenuPage(MpHubTab::PlayHost, in);
	assert(playPage.headerBanner.find("MAIN MENU MULTIPLAYER") != std::string::npos);
	assert(playPage.variantBadge.find("CLASSIC") != std::string::npos);
	bool foundHost = false, foundSavePicker = false, foundDiff = false, foundDelete = false;
	for(const auto &r : playPage.rows){
		if(r.action == MpMenuRowAction::HostOrDisconnect && r.value == "LAUNCH NOW") foundHost = true;
		if(r.action == MpMenuRowAction::CycleCoopSaveSource) foundSavePicker = true;
		if(r.action == MpMenuRowAction::CycleCoopDifficulty) foundDiff = true;
		if(r.action == MpMenuRowAction::DeleteSelectedCoopSave) foundDelete = true;
	}
	assert(foundHost && foundSavePicker && foundDiff && foundDelete);

	// Navigation skips non-selectable SectionHeaders cleanly.
	const int firstSel = MoveSelectionSkippingHeaders(playPage.rows, 0, 0);
	assert(!playPage.rows[firstSel].isSectionHeader);
	const int nextSel = MoveSelectionSkippingHeaders(playPage.rows, firstSel, 1);
	assert(!playPage.rows[nextSel].isSectionHeader);

	// 2. RULES tab enforces Story Co-op 4-player cap even on DedicatedServer tier.
	const auto rulesPage = BuildMultiplayerMenuPage(MpHubTab::Rules, in);
	bool foundMaxPlayers4 = false;
	for(const auto &r : rulesPage.rows){
		if(r.action == MpMenuRowAction::CycleMaxPlayers){
			assert(r.value == "4 / 4 MAX");
			foundMaxPlayers4 = true;
		}
	}
	assert(foundMaxPlayers4);

	// 3. JOIN tab displays compatibility badges for matching vs mismatched Upstate/protocol LAN servers.
	DiscoveredLanServer okSrv{};
	okSrv.hostIp = "192.168.1.50";
	okSrv.beacon.protocolVersion = kProtocolVersion;
	okSrv.beacon.engine = EngineVariant::Classic;
	okSrv.beacon.weapons = WeaponTableVariant::StockGta3;
	okSrv.beacon.roomCode = "LC-ABCD";
	okSrv.beacon.serverName = "Portland Co-op";
	okSrv.beacon.activePlayers = 2;
	okSrv.beacon.maxPlayers = 4;

	DiscoveredLanServer upstateSrv = okSrv;
	upstateSrv.hostIp = "192.168.1.51";
	upstateSrv.beacon.engine = EngineVariant::Upstate;
	upstateSrv.beacon.serverName = "Upstate Co-op";

	in.lanServers = { okSrv, upstateSrv };
	const auto joinPage = BuildMultiplayerMenuPage(MpHubTab::Join, in);
	bool sawOkJoin = false, sawMismatchBlocked = false;
	for(const auto &r : joinPage.rows){
		if(r.action == MpMenuRowAction::JoinLanServer && r.auxIndex == 0){
			assert(r.available);
			assert(r.value.find("LC-ABCD") != std::string::npos);
			sawOkJoin = true;
		}
		if(r.action == MpMenuRowAction::JoinLanServer && r.auxIndex == 1){
			assert(!r.available);
			assert(r.value == "[UPSTATE]");
			sawMismatchBlocked = true;
		}
	}
	assert(sawOkJoin && sawMismatchBlocked);

	// 4. CREW tab shows Lead badge, Downed tag, and Transfer Lead action for host/lead.
	in.offline = false;
	in.connected = true;
	in.isHost = true;
	in.isScriptLead = true;
	in.localPlayerId = 0;
	in.scriptLeadPlayerId = 0;
	in.roster = {
		{ 0, 0, "HostClaude", 10, 0, 1000, true, true, CoopPlayerLifeState::Alive, false, false, 100 },
		{ 1, 0, "GuestVR", 7, 1, 700, true, false, CoopPlayerLifeState::Downed, true, false, 90 }
	};
	const auto crewPage = BuildMultiplayerMenuPage(MpHubTab::Crew, in);
	bool sawSaveCampaign = false, sawTransferLead = false, sawDownTag = false;
	for(const auto &r : crewPage.rows){
		if(r.action == MpMenuRowAction::SaveCoopCampaignNow) sawSaveCampaign = true;
		if(r.action == MpMenuRowAction::TransferLeadToPeer && r.auxIndex == 1) sawTransferLead = true;
		if(r.label.find("[DOWN]") != std::string::npos) sawDownTag = true;
	}
	assert(sawSaveCampaign && sawTransferLead && sawDownTag);

	// 5. VOICE & AVATAR tab populates voice + avatar controls.
	const auto voicePage = BuildMultiplayerMenuPage(MpHubTab::VoiceAvatar, in);
	bool sawVoice = false, sawAvatar = false;
	for(const auto &r : voicePage.rows){
		if(r.action == MpMenuRowAction::CycleVoice) sawVoice = true;
		if(r.action == MpMenuRowAction::CycleAvatarModel) sawAvatar = true;
	}
	assert(sawVoice && sawAvatar);

	// 6. Live Story Co-op Host can switch save or start a New Game in-session without stopping the server;
	//    non-host clients cannot.
	{
		in.selectedCoopSaveIsExisting = true;
		in.selectedCoopSaveIsImportSp = false;
		const auto hostPlayExisting = BuildMultiplayerMenuPage(MpHubTab::PlayHost, in);
		bool sawEditablePicker = false, sawLoadAction = false;
		for(const auto &r : hostPlayExisting.rows){
			if(r.action == MpMenuRowAction::CycleCoopSaveSource && r.available) sawEditablePicker = true;
			if(r.action == MpMenuRowAction::ReloadStoryCoopWorld && r.available &&
			   r.label == "LOAD SELECTED CO-OP SAVE" && r.value == "KEEP SERVER")
				sawLoadAction = true;
		}
		assert(sawEditablePicker && sawLoadAction);

		in.selectedCoopSaveIsExisting = false;
		const auto hostPlayNew = BuildMultiplayerMenuPage(MpHubTab::PlayHost, in);
		bool sawNewAction = false;
		for(const auto &r : hostPlayNew.rows){
			if(r.action == MpMenuRowAction::ReloadStoryCoopWorld && r.available &&
			   r.label == "START NEW CO-OP GAME" && r.value == "KEEP SERVER")
				sawNewAction = true;
		}
		assert(sawNewAction);

		in.isHost = false;
		const auto clientPlay = BuildMultiplayerMenuPage(MpHubTab::PlayHost, in);
		for(const auto &r : clientPlay.rows){
			assert(r.action != MpMenuRowAction::ReloadStoryCoopWorld);
			if(r.action == MpMenuRowAction::CycleCoopSaveSource)
				assert(!r.available);
		}
	}

	// 7. Tier 3: Persistent VR config round-trip (playerName, brokerIp, brokerPort, port, password)
	//    and editable JOIN / VOICE&AVATAR VR OSK rows + favorite deletion.
	{
		SavedMultiplayerConfig cfg{};
		cfg.playerName = "ClaudeVR99";
		cfg.brokerIp = "broker.libertyvr.example";
		cfg.brokerPort = 24400u;
		cfg.directHostIp = "10.0.0.25";
		cfg.directPort = 24555u;
		cfg.lobbyPassword = "MYPASS";
		const std::string serialized = SerializeMultiplayerConfig(cfg);
		const SavedMultiplayerConfig loaded = ParseMultiplayerConfig(serialized);
		assert(loaded.playerName == "ClaudeVR99");
		assert(loaded.brokerIp == "broker.libertyvr.example");
		assert(loaded.brokerPort == 24400u);
		assert(loaded.directHostIp == "10.0.0.25");
		assert(loaded.directPort == 24555u);
		assert(loaded.lobbyPassword == "MYPASS");

		MpMenuSnapshotInput oskIn{};
		oskIn.offline = true;
		oskIn.playerName = "ClaudeVR99";
		oskIn.directHostIp = "10.0.0.25";
		oskIn.directPort = 24555u;
		oskIn.brokerIp = "broker.libertyvr.example";
		oskIn.brokerPort = 24400u;
		oskIn.targetJoinRoomCode = "LC-9X4B";
		SavedFavoriteServer fav{};
		fav.name = "Crew Box";
		fav.hostIp = "10.0.0.25";
		fav.port = 24555u;
		oskIn.favoriteServers = { fav };

		const auto joinOsk = BuildMultiplayerMenuPage(MpHubTab::Join, oskIn);
		bool sawPort = false, sawRoom = false, sawBroker = false, sawDelFav = false;
		for(const auto &r : joinOsk.rows){
			if(r.action == MpMenuRowAction::EditDirectPort && r.value == "24555") sawPort = true;
			if(r.action == MpMenuRowAction::EditRoomCode && r.value == "LC-9X4B") sawRoom = true;
			if(r.action == MpMenuRowAction::EditBrokerIp && r.value.find("broker.libertyvr.example") != std::string::npos) sawBroker = true;
			if(r.action == MpMenuRowAction::DeleteFavorite && r.auxIndex == 0) sawDelFav = true;
		}
		assert(sawPort && sawRoom && sawBroker && sawDelFav);

		const auto voiceOsk = BuildMultiplayerMenuPage(MpHubTab::VoiceAvatar, oskIn);
		bool sawPlayerName = false;
		for(const auto &r : voiceOsk.rows){
			if(r.action == MpMenuRowAction::EditPlayerName && r.value == "ClaudeVR99") sawPlayerName = true;
		}
		assert(sawPlayerName);
	}

	// 8. Tier 5: CancelConnect during connecting, Live Host RULES editing, Crew Kick/Ban/QuickComms,
	//    and TOFU serverKeyFingerprint round-trip in SavedFavoriteServer.
	{
		MpMenuSnapshotInput connIn{};
		connIn.offline = false;
		connIn.connected = false;
		connIn.isHost = false;
		const auto playConn = BuildMultiplayerMenuPage(MpHubTab::PlayHost, connIn);
		const auto joinConn = BuildMultiplayerMenuPage(MpHubTab::Join, connIn);
		bool sawCancelPlay = false, sawCancelJoin = false;
		for(const auto &r : playConn.rows)
			if(r.action == MpMenuRowAction::CancelConnect && r.available) sawCancelPlay = true;
		for(const auto &r : joinConn.rows)
			if(r.action == MpMenuRowAction::CancelConnect && r.available) sawCancelJoin = true;
		assert(sawCancelPlay && sawCancelJoin);

		// Live Host RULES editing
		MpMenuSnapshotInput hostIn{};
		hostIn.offline = false;
		hostIn.connected = true;
		hostIn.isHost = true;
		hostIn.selectedMode = GameModeId::FenTy0_Deathmatch;
		hostIn.selectedWanted = WantedPolicy::PerPlayer;
		hostIn.localPlayerId = 0;
		hostIn.selectedQuickCommsIdx = 2; // NEED HELP!
		hostIn.roster = {
			{ 0, 0, "HostVR", 3, 1, 300, true, false, CoopPlayerLifeState::Alive, false, false, 100 },
			{ 1, 0, "GuestVR", 1, 2, 100, true, false, CoopPlayerLifeState::Alive, false, false, 100 }
		};
		const auto hostRules = BuildMultiplayerMenuPage(MpHubTab::Rules, hostIn);
		bool liveCheats = false, liveWanted = false, liveKill = false, liveTime = false, liveInvite = false, livePw = false;
		for(const auto &r : hostRules.rows){
			if(r.action == MpMenuRowAction::CycleCheats && r.available) liveCheats = true;
			if(r.action == MpMenuRowAction::CycleMaxWanted && r.available) liveWanted = true;
			if(r.action == MpMenuRowAction::CycleKillLimit && r.available) liveKill = true;
			if(r.action == MpMenuRowAction::CycleTimeLimit && r.available) liveTime = true;
			if(r.action == MpMenuRowAction::CycleInviteOnly && r.available) liveInvite = true;
			if(r.action == MpMenuRowAction::CycleLobbyPassword && r.available) livePw = true;
		}
		assert(liveCheats && liveWanted && liveKill && liveTime && liveInvite && livePw);

		const auto hostCrew = BuildMultiplayerMenuPage(MpHubTab::Crew, hostIn);
		bool sawQuick = false, sawKick = false, sawBan = false;
		for(const auto &r : hostCrew.rows){
			if(r.action == MpMenuRowAction::SendQuickComms && r.value == "NEED HELP!" && r.available) sawQuick = true;
			if(r.action == MpMenuRowAction::HostKickPeer && r.auxIndex == 1 && r.available) sawKick = true;
			if(r.action == MpMenuRowAction::HostBanPeer && r.auxIndex == 1 && r.available) sawBan = true;
		}
		assert(sawQuick && sawKick && sawBan);

		// Non-host client must NOT have Kick/Ban or live Rules editing
		hostIn.isHost = false;
		const auto cliRules = BuildMultiplayerMenuPage(MpHubTab::Rules, hostIn);
		for(const auto &r : cliRules.rows)
			assert(!r.available);
		const auto cliCrew = BuildMultiplayerMenuPage(MpHubTab::Crew, hostIn);
		for(const auto &r : cliCrew.rows){
			assert(r.action != MpMenuRowAction::HostKickPeer);
			assert(r.action != MpMenuRowAction::HostBanPeer);
		}

		// TOFU serverKeyFingerprint round-trip & backward compatibility
		SavedFavoriteServer pinned{};
		pinned.name = "Public DedSrv";
		pinned.hostIp = "203.0.113.10";
		pinned.port = 23314u;
		pinned.serverKeyFingerprint = 0xDEADBEEFCAFE1234ull;
		const std::string favText = SerializeFavoriteServers({ pinned });
		const auto parsedFavs = ParseFavoriteServers(favText);
		assert(parsedFavs.size() == 1u);
		assert(parsedFavs[0].serverKeyFingerprint == 0xDEADBEEFCAFE1234ull);
		const auto legacyFavs = ParseFavoriteServers("Legacy|10.0.0.5|23314||23316||\n");
		assert(legacyFavs.size() == 1u && legacyFavs[0].serverKeyFingerprint == 0u);
	}

	// 9. Post-Tier 5: Opt-in Public WAN Server Browser, Post-Match Map Voting, and VR Match HUD Strip toggle.
	{
		MpMenuSnapshotInput wanIn{};
		wanIn.offline = true;
		wanIn.brokerIp = "broker.libertyvr.example";
		wanIn.localEngineVariant = EngineVariant::Classic;
		wanIn.localWeaponVariant = WeaponTableVariant::StockGta3;
		PublicRoomListing pubGood{};
		pubGood.roomCode = "LC-PUB1";
		pubGood.serverName = "Liberty Public";
		pubGood.engine = EngineVariant::Classic;
		pubGood.weapons = WeaponTableVariant::StockGta3;
		pubGood.activePlayers = 3;
		pubGood.maxPlayers = 16;
		PublicRoomListing pubUpstate{};
		pubUpstate.roomCode = "LC-UPS2";
		pubUpstate.serverName = "Upstate Crew";
		pubUpstate.engine = EngineVariant::Upstate;
		pubUpstate.weapons = WeaponTableVariant::StockGta3;
		wanIn.publicWanServers = { pubGood, pubUpstate };

		const auto joinWan = BuildMultiplayerMenuPage(MpHubTab::Join, wanIn);
		bool sawRefresh = false, sawGoodWan = false, sawIncompatWan = false;
		for(const auto &r : joinWan.rows){
			if(r.action == MpMenuRowAction::RefreshWanDirectory && r.available) sawRefresh = true;
			if(r.action == MpMenuRowAction::JoinPublicWanServer && r.auxIndex == 0 && r.available) sawGoodWan = true;
			if(r.action == MpMenuRowAction::JoinPublicWanServer && r.auxIndex == 1 && !r.available) sawIncompatWan = true;
		}
		assert(sawRefresh && sawGoodWan && sawIncompatWan);

		MpMenuSnapshotInput voteIn{};
		voteIn.offline = false;
		voteIn.connected = true;
		voteIn.mapVoteState = BuildPostMatchVoteCandidates(GameModeId::FenTy0_Deathmatch, ArenaMapId::Portland, 42u);
		voteIn.mapVoteState.options[1].votes = 2u;
		voteIn.localVotedMapOption = 1u;
		const auto crewVote = BuildMultiplayerMenuPage(MpHubTab::Crew, voteIn);
		int voteRowCount = 0;
		bool sawSelectedStar = false;
		for(const auto &r : crewVote.rows){
			if(r.action == MpMenuRowAction::CastMapVote && r.available){
				++voteRowCount;
				if(r.auxIndex == 1 && r.label.rfind("* ", 0) == 0) sawSelectedStar = true;
			}
		}
		assert(voteRowCount == 3 && sawSelectedStar);

		const auto voicePage = BuildMultiplayerMenuPage(MpHubTab::VoiceAvatar, voteIn);
		bool sawHudStrip = false;
		for(const auto &r : voicePage.rows){
			if(r.action == MpMenuRowAction::CycleMpHudStrip && r.available) sawHudStrip = true;
		}
		assert(sawHudStrip);
	}

	std::printf("PASS test-mp-menu-model\n");
	return 0;
}
