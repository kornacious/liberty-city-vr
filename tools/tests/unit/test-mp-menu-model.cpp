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

	std::printf("PASS test-mp-menu-model\n");
	return 0;
}
