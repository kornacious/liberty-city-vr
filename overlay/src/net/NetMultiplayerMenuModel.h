#pragma once
#ifndef LIBERTYVR_NET_MULTIPLAYER_MENU_MODEL_H
#define LIBERTYVR_NET_MULTIPLAYER_MENU_MODEL_H

#include "NetCoopActivities.h"
#include "NetCoopDifficulty.h"
#include "NetCoopDowned.h"
#include "NetDiscovery.h"
#include "NetManifest.h"
#include "NetMatchRules.h"
#include "NetProtocol.h"
#include "NetRoomBroker.h"
#include "NetServerFavorites.h"
#include "NetSoloArcade.h"
#include "NetVoiceChat.h"
#include "CoopSaveManager.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace lcvr::net {

enum class MpHubTab : uint8_t {
	PlayHost = 0,
	Join = 1,
	Rules = 2,
	Crew = 3,
	VoiceAvatar = 4,
	SoloArcade = 5 // Shown only in LovePad while offline in Singleplayer
};

constexpr int kNativeMpHubTabCount = 5;
constexpr int kLovePadMpHubTabCount = 6;

inline const char *MpHubTabShortName(MpHubTab tab)
{
	switch(tab){
	case MpHubTab::PlayHost:    return "PLAY";
	case MpHubTab::Join:        return "JOIN";
	case MpHubTab::Rules:       return "RULES";
	case MpHubTab::Crew:        return "CREW";
	case MpHubTab::VoiceAvatar: return "VOICE";
	case MpHubTab::SoloArcade:  return "ARCADE";
	}
	return "PLAY";
}

inline const char *MpHubTabFullName(MpHubTab tab)
{
	switch(tab){
	case MpHubTab::PlayHost:    return "PLAY / HOST";
	case MpHubTab::Join:        return "JOIN / BROWSE";
	case MpHubTab::Rules:       return "RULES & WORLD";
	case MpHubTab::Crew:        return "CREW / SCORE";
	case MpHubTab::VoiceAvatar: return "VOICE & AVATAR";
	case MpHubTab::SoloArcade:  return "SOLO ARCADE";
	}
	return "PLAY / HOST";
}

enum class MpMenuRowAction : uint8_t {
	None = 0,
	SectionHeader,
	HostOrDisconnect,
	CycleMode,
	CycleArena,
	CycleCoopSaveSource,
	ReloadStoryCoopWorld,
	ImportSpSaveToCoop,
	DeleteSelectedCoopSave,
	CycleCoopDifficulty,
	CycleCoopSharedLives,
	CycleMaxPlayers,
	CycleTraffic,
	CycleWanted,
	CycleMaxWanted,
	CycleUnlockIslands,
	CycleCheats,
	CycleStealthRuleset,
	CycleFriendlyFire,
	CycleMinPlayers,
	CycleTargetRounds,
	CycleKillLimit,
	CycleTimeLimit,
	CycleObjectiveTarget,
	CycleRaceVehicleClass,
	CycleStrictEvenTeams,
	CycleInviteOnly,
	CycleLobbyPassword,
	SwitchTeam,
	ScanLan,
	CycleDirectIpOctet,
	EditDirectPort,
	EditRoomCode,
	EditBrokerIp,
	CycleJoinPassword,
	DirectConnect,
	SaveFavorite,
	JoinRoomCode,
	JoinLanServer,
	RefreshWanDirectory,
	JoinPublicWanServer,
	JoinFavorite,
	DeleteFavorite,
	EditPlayerName,
	TransferLeadToPeer,
	SaveCoopCampaignNow,
	SendPing,
	SendQuickComms,
	CancelConnect,
	ResetRaceCar,
	CycleCoopActivity,
	HostForceStart,
	HostRestartMatch,
	HostAutoBalance,
	HostKickPeer,
	HostBanPeer,
	CastMapVote,
	CycleVoice,
	CycleVoiceInputMode,
	CycleMasterVoiceVolume,
	CyclePeerVoiceVolume,
	CycleNameplates,
	CycleMpHudStrip,
	CycleAvatarModel,
	// Offline Singleplayer Solo Arcade (LovePad only)
	SoloStopArcade,
	SoloStartWave,
	SoloCycleWaveArena,
	SoloStartRampage,
	SoloStartVigilante,
	SoloStartParamedic,
	SoloStartFirefighter,
	SoloStartTaxi,
	SoloStartRace,
	SoloResetRaceCar,
	SoloCycleRaceArena,
	SoloCycleRaceVehicle,
	SoloCycleRaceLaps,
	SoloToggleAllIslands,
	SoloToggleEvasionDecay,
	SoloSaveQuickSnapshot,
	SoloRestoreQuickSnapshot,
	SoloPlacePing,
	SoloClearPing,
	SoloUnflipCar,
	SoloToggleAutoUnflip,
	// Confirmation screen
	ConfirmTransition,
	CancelTransition
};

constexpr uint8_t kQuickCommsPingKindBase = 4u;
constexpr uint8_t kQuickCommsCount = 6u;

inline const char *QuickCommsLabel(uint8_t index)
{
	static constexpr const char *kLabels[kQuickCommsCount] = {
		"FOLLOW ME",
		"GET IN CAR",
		"NEED HELP!",
		"ENEMY SPOTTED",
		"REGROUP",
		"NICE!"
	};
	return kLabels[index % kQuickCommsCount];
}

struct MpMenuRow {
	std::string label;
	std::string value;
	bool available = true;
	bool isSectionHeader = false;
	bool hasStepper = false;
	MpMenuRowAction action = MpMenuRowAction::None;
	int auxIndex = -1;
};

struct MpMenuRosterEntry {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	std::string name;
	uint16_t kills = 0;
	uint16_t deaths = 0;
	uint32_t score = 0;
	bool alive = true;
	bool isLead = false;
	CoopPlayerLifeState lifeState = CoopPlayerLifeState::Alive;
	bool speaking = false;
	bool muted = false;
	uint8_t voiceVolumePct = 100;
};

struct MpMenuSnapshotInput {
	bool inMainMenu = false; // True when opened from MENUPAGE_START_MENU (m_bGameNotLoaded)
	bool offline = true;
	bool isHost = false;
	bool isScriptLead = false;
	bool connected = false;
	bool includeSoloArcadeTab = false;
	EngineVariant localEngineVariant = EngineVariant::Classic;
	WeaponTableVariant localWeaponVariant = WeaponTableVariant::StockGta3;
	HostTier localHostTier = HostTier::DesktopPcvr;
	std::string statusText = "OFFLINE";
	std::string roomCode;
	std::string localLanIp;
	std::string directHostIp = "127.0.0.1";
	uint16_t directPort = kDefaultGamePort;
	std::string targetJoinRoomCode;
	std::string brokerIp;
	uint16_t brokerPort = kDefaultBrokerPort;
	std::string playerName;
	std::string lobbyPassword;
	std::string joinPassword;
	GameModeId selectedMode = GameModeId::StoryCoop;
	ArenaMapId selectedArena = ArenaMapId::LibertyCity;
	TrafficDensityMode selectedTraffic = TrafficDensityMode::Normal;
	WantedPolicy selectedWanted = WantedPolicy::PerPlayer;
	uint8_t selectedMaxWantedStars = 6;
	uint8_t selectedMaxPlayers = 4;
	CoopDifficultyPreset selectedCoopDifficulty = CoopDifficultyPreset::CoopBalanced;
	uint8_t selectedCoopSharedLives = 3;
	bool selectedCheatsAllowed = false;
	bool selectedUnlockAllIslands = true;
	bool selectedInviteOnly = false;
	bool selectedStealthRuleset = false;
	bool selectedFriendlyFire = false;
	uint8_t selectedMinPlayers = 1;
	uint8_t selectedTargetRounds = 6;
	uint16_t selectedKillLimit = 20;
	uint16_t selectedTimeLimitMin = 5;
	uint16_t selectedObjectiveTarget = 0;
	RaceVehicleClass selectedRaceVehicleClass = RaceVehicleClass::Sports;
	bool selectedRequireStrictEvenTeams = false;
	VoiceChannelMode selectedVoice = VoiceChannelMode::Off;
	VoiceInputMode selectedVoiceInputMode = VoiceInputMode::OpenMicVad;
	uint8_t masterVoiceVolumePct = 100;
	bool localMicTransmitting = false;
	bool localMicCaptureReady = false;
	bool showPlayerNameplates = true;
	bool showMpHudStrip = true;
	uint8_t localPlayerId = kInvalidPlayerId;
	uint8_t scriptLeadPlayerId = kInvalidPlayerId;
	uint8_t activePlayers = 0;
	uint8_t maxPlayers = 4;
	uint8_t effectiveWantedStars = 0;
	uint8_t localTeamId = 0;
	uint8_t selectedQuickCommsIdx = 0;
	size_t syncedEntityCount = 0;
	std::string localAvatarName = "CLAUDE";
	bool avatarLockedByMode = false;
	std::string matchSummary;
	std::string objectiveSummary;
	std::string coopMissionSummary;
	WaveState waveState{};
	MatchLifecycleState matchState{};
	MapVoteState mapVoteState{};
	uint8_t localVotedMapOption = 0xFFu;
	CoopActivityState coopActivityState{};
	// Story Co-op Save Selection
	std::string selectedCoopSaveLabel = "NEW CO-OP CAMPAIGN";
	bool selectedCoopSaveIsExisting = false;
	bool selectedCoopSaveIsImportSp = false;
	size_t availableCoopSaveCount = 0;
	size_t availableSpImportCount = 0;
	// Network listings & roster
	std::vector<DiscoveredLanServer> lanServers;
	std::vector<PublicRoomListing> publicWanServers;
	std::vector<SavedFavoriteServer> favoriteServers;
	std::vector<MpMenuRosterEntry> roster;
	// Offline Solo Arcade fields (LovePad)
	SoloArcadeMode soloArcadeMode = SoloArcadeMode::None;
	bool soloArcadeMissionBlocked = false;
	ArenaMapId soloWaveArena = ArenaMapId::LibertyCity;
	ArenaMapId soloRaceArena = ArenaMapId::Portland;
	RaceVehicleClass soloRaceVehicleClass = RaceVehicleClass::Sports;
	uint8_t soloRaceLaps = 2;
	std::string soloArcadeSummary;
	std::string soloArcadeNotice;
	bool spAllIslandsUnlocked = false;
	bool spHighStarEvasionDecay = false;
	bool quickSnapshotAvailable = false;
	std::string quickSnapshotLabel;
	bool canSaveQuickSnapshot = false;
	bool spPingActive = false;
	float spPingDistanceM = 0.0f;
	bool spAutoUnflipCar = false;
};

struct MpMenuPageView {
	MpHubTab tab = MpHubTab::PlayHost;
	std::string headerBanner;
	std::string variantBadge;
	std::vector<MpMenuRow> rows;
};

inline bool IsMpRowStepperAction(MpMenuRowAction action)
{
	switch(action){
	case MpMenuRowAction::CycleMode:
	case MpMenuRowAction::CycleArena:
	case MpMenuRowAction::CycleCoopSaveSource:
	case MpMenuRowAction::CycleCoopDifficulty:
	case MpMenuRowAction::CycleCoopSharedLives:
	case MpMenuRowAction::CycleMaxPlayers:
	case MpMenuRowAction::CycleTraffic:
	case MpMenuRowAction::CycleWanted:
	case MpMenuRowAction::CycleMaxWanted:
	case MpMenuRowAction::CycleUnlockIslands:
	case MpMenuRowAction::CycleCheats:
	case MpMenuRowAction::CycleStealthRuleset:
	case MpMenuRowAction::CycleFriendlyFire:
	case MpMenuRowAction::CycleMinPlayers:
	case MpMenuRowAction::CycleTargetRounds:
	case MpMenuRowAction::CycleKillLimit:
	case MpMenuRowAction::CycleTimeLimit:
	case MpMenuRowAction::CycleObjectiveTarget:
	case MpMenuRowAction::CycleRaceVehicleClass:
	case MpMenuRowAction::CycleStrictEvenTeams:
	case MpMenuRowAction::CycleInviteOnly:
	case MpMenuRowAction::CycleLobbyPassword:
	case MpMenuRowAction::SwitchTeam:
	case MpMenuRowAction::CycleDirectIpOctet:
	case MpMenuRowAction::EditDirectPort:
	case MpMenuRowAction::CycleJoinPassword:
	case MpMenuRowAction::CycleCoopActivity:
	case MpMenuRowAction::SendQuickComms:
	case MpMenuRowAction::CycleVoice:
	case MpMenuRowAction::CycleVoiceInputMode:
	case MpMenuRowAction::CycleMasterVoiceVolume:
	case MpMenuRowAction::CyclePeerVoiceVolume:
	case MpMenuRowAction::CycleNameplates:
	case MpMenuRowAction::CycleMpHudStrip:
	case MpMenuRowAction::CycleAvatarModel:
	case MpMenuRowAction::SoloCycleWaveArena:
	case MpMenuRowAction::SoloCycleRaceArena:
	case MpMenuRowAction::SoloCycleRaceVehicle:
	case MpMenuRowAction::SoloCycleRaceLaps:
	case MpMenuRowAction::SoloToggleAllIslands:
	case MpMenuRowAction::SoloToggleEvasionDecay:
	case MpMenuRowAction::SoloToggleAutoUnflip:
		return true;
	default:
		return false;
	}
}

inline std::string FormatVariantBadge(EngineVariant eng, WeaponTableVariant wep)
{
	const char *engStr = (eng == EngineVariant::Upstate) ? "UPSTATE LIBERTY" : "CLASSIC GTA III";
	const char *wepStr = (wep == WeaponTableVariant::TriPack3) ? "TRI-PACK III" : "STOCK WEAPONS";
	return std::string(engStr) + " | " + wepStr;
}

inline std::string FormatLanServerCompatTag(const LanDiscoveryBeacon &b,
                                            EngineVariant localEng,
                                            WeaponTableVariant localWep)
{
	if(b.protocolVersion != kProtocolVersion)
		return "[V" + std::to_string(b.protocolVersion) + " MISMATCH]";
	if(b.engine != localEng)
		return (b.engine == EngineVariant::Upstate) ? "[UPSTATE]" : "[CLASSIC]";
	if(b.weapons != localWep)
		return "[WEAPONS DIFF]";
	char buf[48]{};
	std::snprintf(buf, sizeof(buf), "%s %u/%u",
	              b.roomCode.c_str(),
	              static_cast<unsigned>(b.activePlayers),
	              static_cast<unsigned>(b.maxPlayers));
	return buf;
}

// Moves selection index up/down while cleanly skipping non-selectable SectionHeader rows.
inline int MoveSelectionSkippingHeaders(const std::vector<MpMenuRow> &rows, int current, int delta)
{
	if(rows.empty())
		return 0;
	const int n = static_cast<int>(rows.size());
	int idx = std::clamp(current, 0, n - 1);
	if(delta == 0){
		if(!rows[idx].isSectionHeader)
			return idx;
		for(int i = 0; i < n; ++i){
			if(!rows[i].isSectionHeader) return i;
		}
		return 0;
	}
	const int step = delta > 0 ? 1 : -1;
	for(int tries = 0; tries < n; ++tries){
		idx = (idx + step + n) % n;
		if(!rows[idx].isSectionHeader)
			return idx;
	}
	return std::clamp(current, 0, n - 1);
}

inline MpMenuPageView BuildMultiplayerMenuPage(MpHubTab tab, const MpMenuSnapshotInput &s)
{
	MpMenuPageView page{};
	page.tab = tab;
	page.variantBadge = FormatVariantBadge(s.localEngineVariant, s.localWeaponVariant);

	const bool editableOffline = s.offline;
	const bool connectingNotYetJoined = (!s.offline && !s.connected);
	const bool liveHostEditable = (s.isHost && s.connected);
	const bool isStory = (s.selectedMode == GameModeId::StoryCoop);

	if(s.offline){
		page.headerBanner = s.inMainMenu
			? ("MAIN MENU MULTIPLAYER | " + page.variantBadge)
			: ("OFFLINE | " + page.variantBadge);
	}else{
		char hdr[112]{};
		std::snprintf(hdr, sizeof(hdr), "%s%s | ROOM %s | %u/%u PLAYERS",
		              s.isHost ? "HOST" : "CLIENT",
		              (isStory && s.isScriptLead) ? " [LEAD]" : "",
		              s.roomCode.empty() ? "----" : s.roomCode.c_str(),
		              static_cast<unsigned>(s.activePlayers),
		              static_cast<unsigned>(s.maxPlayers));
		page.headerBanner = hdr;
	}

	auto pushHeader = [&](const std::string &title) {
		MpMenuRow r{};
		r.label = "--- " + title + " ---";
		r.available = false;
		r.isSectionHeader = true;
		r.action = MpMenuRowAction::SectionHeader;
		page.rows.push_back(std::move(r));
	};

	auto pushRow = [&](const std::string &label, const std::string &value,
	                   bool available = true, MpMenuRowAction action = MpMenuRowAction::None, int auxIndex = -1) {
		MpMenuRow r{};
		r.label = label;
		r.value = value;
		r.available = available;
		r.isSectionHeader = false;
		r.hasStepper = available && IsMpRowStepperAction(action);
		r.action = action;
		r.auxIndex = auxIndex;
		page.rows.push_back(std::move(r));
	};

	if(tab == MpHubTab::PlayHost){
		pushHeader("SESSION");
		if(editableOffline){
			pushRow(isStory ? "HOST STORY CO-OP" : "START LISTEN SERVER",
			        s.inMainMenu ? "LAUNCH NOW" : "HOST NOW",
			        true, MpMenuRowAction::HostOrDisconnect);
		}else if(connectingNotYetJoined){
			pushRow("CANCEL CONNECTION", "ABORT NOW", true, MpMenuRowAction::CancelConnect);
		}else{
			pushRow("DISCONNECT SESSION",
			        s.inMainMenu ? "TO MAIN MENU" : "LEAVE TO SP",
			        true, MpMenuRowAction::HostOrDisconnect);
		}
		pushRow("GAME MODE", GameModeDisplayName(s.selectedMode), editableOffline, MpMenuRowAction::CycleMode);
		if(isStory){
			pushRow("WORLD MAP", "LIBERTY CITY (STORY)", false);
		}else{
			pushRow("ARENA MAP", ArenaDisplayName(s.selectedArena), editableOffline, MpMenuRowAction::CycleArena);
		}
		pushRow("ACTIVE VARIANT", page.variantBadge, false);

		if(isStory){
			const bool canEditCoopSave = editableOffline || s.isHost;
			pushHeader("CO-OP CAMPAIGN SAVE");
			pushRow("CAMPAIGN SAVE", s.selectedCoopSaveLabel, canEditCoopSave, MpMenuRowAction::CycleCoopSaveSource);
			if(!editableOffline && s.isHost){
				const bool isLoad = s.selectedCoopSaveIsExisting || s.selectedCoopSaveIsImportSp;
				pushRow(isLoad ? "LOAD SELECTED CO-OP SAVE" : "START NEW CO-OP GAME",
				        "KEEP SERVER", true, MpMenuRowAction::ReloadStoryCoopWorld);
			}
			if(canEditCoopSave && s.selectedCoopSaveIsImportSp){
				pushRow("CLONE SP SAVE TO CO-OP", "COPY NOW", true, MpMenuRowAction::ImportSpSaveToCoop);
			}
			if(canEditCoopSave && s.selectedCoopSaveIsExisting){
				pushRow("DELETE SELECTED CO-OP SAVE", "REMOVE", true, MpMenuRowAction::DeleteSelectedCoopSave);
			}
			pushRow("DIFFICULTY", CoopDifficultyPresetName(s.selectedCoopDifficulty),
			        editableOffline, MpMenuRowAction::CycleCoopDifficulty);
			char livesBuf[24]{};
			std::snprintf(livesBuf, sizeof(livesBuf), "%u LIVES", static_cast<unsigned>(s.selectedCoopSharedLives));
			pushRow("SHARED MISSION LIVES", livesBuf, editableOffline, MpMenuRowAction::CycleCoopSharedLives);
		}

		pushHeader("STATUS & NETWORK");
		pushRow("ROOM CODE", s.roomCode.empty() ? "NOT HOSTING" : s.roomCode, false);
		pushRow("LOCAL LAN IP", s.localLanIp.empty() ? "OFFLINE" : s.localLanIp, false);
		if(s.connected && isStory && !s.coopMissionSummary.empty()){
			pushRow("STORY MISSION", s.coopMissionSummary, false);
		}else if(!s.matchSummary.empty()){
			pushRow("MATCH", s.matchSummary, false);
		}else if(!s.objectiveSummary.empty()){
			pushRow("OBJECTIVE", s.objectiveSummary, false);
		}else{
			char syncBuf[64]{};
			std::snprintf(syncBuf, sizeof(syncBuf), "%zu ENT | %u/%u STARS",
			              s.syncedEntityCount,
			              static_cast<unsigned>(s.effectiveWantedStars),
			              static_cast<unsigned>(std::clamp<uint8_t>(s.selectedMaxWantedStars, 1u, 6u)));
			pushRow("WORLD SYNC", syncBuf, false);
		}
		pushRow("STATUS", s.statusText, false);
	}else if(tab == MpHubTab::Join){
		if(connectingNotYetJoined){
			pushHeader("CONNECTING");
			pushRow("CANCEL CONNECTION", "ABORT NOW", true, MpMenuRowAction::CancelConnect);
		}
		pushHeader("LAN SERVER BROWSER");
		pushRow("SCAN LOCAL LAN", "REFRESH", true, MpMenuRowAction::ScanLan);
		if(s.lanServers.empty()){
			pushRow("NO LAN SERVERS FOUND", "UDP 23315", false);
		}else{
			for(int idx = 0; idx < static_cast<int>(s.lanServers.size()); ++idx){
				const auto &srv = s.lanServers[idx];
				const bool compat = (srv.beacon.protocolVersion == kProtocolVersion &&
				                     srv.beacon.engine == s.localEngineVariant &&
				                     srv.beacon.weapons == s.localWeaponVariant);
				const std::string tag = FormatLanServerCompatTag(
					srv.beacon, s.localEngineVariant, s.localWeaponVariant);
				const std::string name = srv.beacon.serverName.empty() ? srv.hostIp : srv.beacon.serverName;
				pushRow(name, tag, editableOffline && compat, MpMenuRowAction::JoinLanServer, idx);
			}
		}

		pushHeader("DIRECT IP & ROOM CODE");
		pushRow("TARGET IP / HOST (A:TYPE)", s.directHostIp, editableOffline, MpMenuRowAction::CycleDirectIpOctet);
		char portBuf[16]{};
		std::snprintf(portBuf, sizeof(portBuf), "%u", static_cast<unsigned>(s.directPort));
		pushRow("TARGET PORT (A:TYPE)", portBuf, editableOffline, MpMenuRowAction::EditDirectPort);
		pushRow("JOIN PASSWORD (A:TYPE)", s.joinPassword.empty() ? "NONE" : s.joinPassword,
		        editableOffline, MpMenuRowAction::CycleJoinPassword);
		char directBuf[48]{};
		std::snprintf(directBuf, sizeof(directBuf), "%s:%u",
		              s.directHostIp.c_str(), static_cast<unsigned>(s.directPort));
		pushRow("DIRECT CONNECT", directBuf, editableOffline, MpMenuRowAction::DirectConnect);
		const std::string codeVal = !s.targetJoinRoomCode.empty()
			? s.targetJoinRoomCode
			: (!s.lanServers.empty() ? s.lanServers[0].beacon.roomCode : "LC-XXXX");
		pushRow("ROOM CODE (A:TYPE)", codeVal, editableOffline, MpMenuRowAction::EditRoomCode);
		pushRow("WAN BROKER (A:TYPE)", s.brokerIp.empty() ? "NONE (LAN ONLY)" : s.brokerIp,
		        editableOffline, MpMenuRowAction::EditBrokerIp);
		pushRow("JOIN ROOM CODE", codeVal,
		        editableOffline && (!s.targetJoinRoomCode.empty() || !s.lanServers.empty()),
		        MpMenuRowAction::JoinRoomCode);
		pushRow("SAVE TO FAVORITES", "SAVE IP", editableOffline, MpMenuRowAction::SaveFavorite);

		if(!s.brokerIp.empty()){
			pushHeader("PUBLIC WAN SERVER BROWSER");
			pushRow("REFRESH WAN DIRECTORY", s.brokerIp, true, MpMenuRowAction::RefreshWanDirectory);
			if(s.publicWanServers.empty()){
				pushRow("NO PUBLIC WAN SERVERS", "PRESS REFRESH", false);
			}else{
				for(int wi = 0; wi < static_cast<int>(s.publicWanServers.size()); ++wi){
					const auto &ws = s.publicWanServers[wi];
					const bool compat = (ws.engine == s.localEngineVariant && ws.weapons == s.localWeaponVariant);
					char tag[64]{};
					if(!compat){
						std::snprintf(tag, sizeof(tag), "%s",
							ws.engine != s.localEngineVariant
								? (ws.engine == EngineVariant::Upstate ? "[UPSTATE]" : "[CLASSIC]")
								: "[WEAPONS DIFF]");
					}else{
						std::snprintf(tag, sizeof(tag), "%s%s %u/%u",
							ws.hasPassword ? "[PW] " : "",
							ws.roomCode.c_str(),
							static_cast<unsigned>(ws.activePlayers),
							static_cast<unsigned>(ws.maxPlayers));
					}
					const std::string title = std::string("[WAN] ") +
						(ws.serverName.empty() ? ws.roomCode : ws.serverName);
					pushRow(title, tag, editableOffline && compat, MpMenuRowAction::JoinPublicWanServer, wi);
				}
			}
		}

		if(!s.favoriteServers.empty()){
			pushHeader("SAVED FAVORITES");
			for(int fi = 0; fi < static_cast<int>(s.favoriteServers.size()); ++fi){
				const auto &fav = s.favoriteServers[fi];
				char fval[48]{};
				std::snprintf(fval, sizeof(fval), "%s:%u",
				              fav.hostIp.c_str(), static_cast<unsigned>(fav.port));
				pushRow(std::string("[FAV] ") + fav.name, fval, editableOffline, MpMenuRowAction::JoinFavorite, fi);
				pushRow("  -> REMOVE FAVORITE", fav.name, editableOffline, MpMenuRowAction::DeleteFavorite, fi);
			}
		}
	}else if(tab == MpHubTab::Rules){
		pushHeader("WORLD RULES");
		const char *trafficLabel =
			s.selectedTraffic == TrafficDensityMode::Off ? "OFF" :
			(s.selectedTraffic == TrafficDensityMode::Low ? "LOW" : "NORMAL");
		pushRow("AMBIENT TRAFFIC", trafficLabel, editableOffline, MpMenuRowAction::CycleTraffic);
		const char *wantedLabel =
			s.selectedWanted == WantedPolicy::Disabled ? "OFF" :
			(s.selectedWanted == WantedPolicy::PerPlayer ? "PER-PLAYER" : "SHARED CO-OP");
		pushRow("WANTED / POLICE", wantedLabel, editableOffline, MpMenuRowAction::CycleWanted);
		if(s.selectedWanted != WantedPolicy::Disabled){
			char starBuf[24]{};
			const unsigned st = static_cast<unsigned>(std::clamp<uint8_t>(s.selectedMaxWantedStars, 1u, 6u));
			std::snprintf(starBuf, sizeof(starBuf), "%u %s", st, st == 1u ? "STAR" : "STARS");
			pushRow("MAX WANTED LEVEL", starBuf, editableOffline || liveHostEditable, MpMenuRowAction::CycleMaxWanted);
		}
		if(isStory){
			pushRow("ISLAND UNLOCKS", "STORY PROGRESS", false);
		}else{
			pushRow("ALL 3 ISLANDS", s.selectedUnlockAllIslands ? "UNLOCKED" : "STORY LOCKED",
			        editableOffline, MpMenuRowAction::CycleUnlockIslands);
		}
		pushRow("CHEATS", s.selectedCheatsAllowed ? "ALLOWED" : "DISALLOWED",
		        editableOffline || liveHostEditable, MpMenuRowAction::CycleCheats);

		pushHeader(isStory ? "STORY CO-OP RULES" : "MATCH RULES");
		if(isStory){
			pushRow("DIFFICULTY PRESET", CoopDifficultyPresetName(s.selectedCoopDifficulty),
			        editableOffline, MpMenuRowAction::CycleCoopDifficulty);
			char livesBuf[24]{};
			std::snprintf(livesBuf, sizeof(livesBuf), "%u LIVES", static_cast<unsigned>(s.selectedCoopSharedLives));
			pushRow("SHARED MISSION LIVES", livesBuf, editableOffline, MpMenuRowAction::CycleCoopSharedLives);
			pushRow("FRIENDLY FIRE", s.selectedFriendlyFire ? "ON" : "OFF",
			        editableOffline || liveHostEditable, MpMenuRowAction::CycleFriendlyFire);
		}else if(s.selectedMode == GameModeId::FreeRoamCoop){
			pushRow("FRIENDLY FIRE", s.selectedFriendlyFire ? "ON (CO-OP PVP)" : "OFF",
			        editableOffline || liveHostEditable, MpMenuRowAction::CycleFriendlyFire);
		}
		if(s.selectedMode == GameModeId::FenTy0_Deathmatch ||
		   s.selectedMode == GameModeId::FenTy2_TeamDeathmatch){
			pushRow("STEALTH RULESET", s.selectedStealthRuleset ? "ON (NIGHT/FOG)" : "OFF",
			        editableOffline, MpMenuRowAction::CycleStealthRuleset);
			char killBuf[24]{};
			std::snprintf(killBuf, sizeof(killBuf), "%u KILLS", static_cast<unsigned>(s.selectedKillLimit));
			pushRow("KILL LIMIT", killBuf, editableOffline || liveHostEditable, MpMenuRowAction::CycleKillLimit);
		}
		if(IsPvpCombatMode(s.selectedMode)){
			char timeBuf[24]{};
			std::snprintf(timeBuf, sizeof(timeBuf), "%u MIN", static_cast<unsigned>(s.selectedTimeLimitMin));
			pushRow("TIME LIMIT", timeBuf, editableOffline || liveHostEditable, MpMenuRowAction::CycleTimeLimit);
			char minBuf[24]{};
			std::snprintf(minBuf, sizeof(minBuf), "%u PLAYERS", static_cast<unsigned>(s.selectedMinPlayers));
			pushRow("MIN PLAYERS", minBuf, editableOffline, MpMenuRowAction::CycleMinPlayers);
			const uint16_t effObjTgt = (s.selectedObjectiveTarget > 0u)
				? s.selectedObjectiveTarget
				: DefaultObjectiveTargetForMode(s.selectedMode);
			if(s.selectedMode == GameModeId::FenTy4_StashTheCash){
				char objBuf[24]{};
				std::snprintf(objBuf, sizeof(objBuf), "$%u", static_cast<unsigned>(effObjTgt));
				pushRow("CASH TARGET", objBuf, editableOffline, MpMenuRowAction::CycleObjectiveTarget);
			}else if(s.selectedMode == GameModeId::FenTy5_CaptureTheFlag){
				char objBuf[24]{};
				std::snprintf(objBuf, sizeof(objBuf), "%u CAPS", static_cast<unsigned>(effObjTgt));
				pushRow("FLAG CAPTURES", objBuf, editableOffline, MpMenuRowAction::CycleObjectiveTarget);
			}else if(s.selectedMode == GameModeId::FenTy6_RatRace){
				char objBuf[24]{};
				std::snprintf(objBuf, sizeof(objBuf), "%u SEC", static_cast<unsigned>(effObjTgt));
				pushRow("HOLD TARGET", objBuf, editableOffline, MpMenuRowAction::CycleObjectiveTarget);
			}else if(s.selectedMode == GameModeId::FenTy7_Domination){
				char objBuf[24]{};
				std::snprintf(objBuf, sizeof(objBuf), "%u PTS", static_cast<unsigned>(effObjTgt));
				pushRow("SCORE TARGET", objBuf, editableOffline, MpMenuRowAction::CycleObjectiveTarget);
			}else if(s.selectedMode == GameModeId::GtaRace){
				char objBuf[24]{};
				std::snprintf(objBuf, sizeof(objBuf), "%u %s", static_cast<unsigned>(effObjTgt),
				              effObjTgt == 1u ? "LAP" : "LAPS");
				pushRow("RACE LAPS", objBuf, editableOffline, MpMenuRowAction::CycleObjectiveTarget);
				pushRow("RACE VEHICLE", RaceVehicleClassName(s.selectedRaceVehicleClass),
				        editableOffline, MpMenuRowAction::CycleRaceVehicleClass);
			}else if(s.selectedMode == GameModeId::CopsAndCrooks){
				char rndBuf[24]{};
				std::snprintf(rndBuf, sizeof(rndBuf), "%u ROUNDS", static_cast<unsigned>(s.selectedTargetRounds));
				pushRow("MATCH ROUNDS", rndBuf, editableOffline, MpMenuRowAction::CycleTargetRounds);
			}
			if(IsTeamGameMode(s.selectedMode)){
				pushRow("TEAM BALANCE", s.selectedRequireStrictEvenTeams ? "STRICT EVEN" : "WITHIN 1",
				        editableOffline, MpMenuRowAction::CycleStrictEvenTeams);
			}
		}

		pushHeader("LOBBY ACCESS");
		const uint8_t modeCap = MaxPlayersForMode(s.selectedMode, s.localHostTier);
		const uint8_t effMaxP = std::clamp<uint8_t>(s.selectedMaxPlayers, 2u, std::max<uint8_t>(2u, modeCap));
		char maxPBuf[32]{};
		std::snprintf(maxPBuf, sizeof(maxPBuf), "%u / %u MAX",
		              static_cast<unsigned>(effMaxP), static_cast<unsigned>(modeCap));
		pushRow("MAX PLAYERS", maxPBuf, editableOffline, MpMenuRowAction::CycleMaxPlayers);
		pushRow("INVITE ONLY", s.selectedInviteOnly ? "ON (CODE/IP)" : "OFF (LAN)",
		        editableOffline || liveHostEditable, MpMenuRowAction::CycleInviteOnly);
		pushRow("LOBBY PASSWORD", s.lobbyPassword.empty() ? "NONE" : s.lobbyPassword,
		        editableOffline || liveHostEditable, MpMenuRowAction::CycleLobbyPassword);
	}else if(tab == MpHubTab::Crew){
		if(s.connected && s.mapVoteState.active && s.mapVoteState.optionCount > 0u){
			pushHeader("VOTE NEXT MAP / MODE");
			for(uint8_t vi = 0; vi < s.mapVoteState.optionCount && vi < MapVoteState::kMaxOptions; ++vi){
				const auto &opt = s.mapVoteState.options[vi];
				const bool picked = (s.localVotedMapOption == vi);
				char vLabel[72]{};
				std::snprintf(vLabel, sizeof(vLabel), "%s[%u] %s",
					picked ? "* " : "",
					static_cast<unsigned>(vi + 1u),
					GameModeDisplayName(opt.mode));
				char vVal[56]{};
				std::snprintf(vVal, sizeof(vVal), "%s (%u)",
					ArenaDisplayName(opt.arena),
					static_cast<unsigned>(opt.votes));
				pushRow(vLabel, vVal, true, MpMenuRowAction::CastMapVote, static_cast<int>(vi));
			}
		}
		pushHeader("SESSION ACTIONS");
		if(s.connected){
			if(isStory && s.isScriptLead){
				pushRow("SAVE & SYNC CO-OP CAMPAIGN", "SAVE NOW", true, MpMenuRowAction::SaveCoopCampaignNow);
			}
			const bool storyBetweenMissions = isStory &&
				(s.coopMissionSummary.empty() || s.coopMissionSummary.find("FREE ROAM") != std::string::npos);
			if(s.selectedMode == GameModeId::FreeRoamCoop || storyBetweenMissions){
				const char *actLabel = s.coopActivityState.active
					? CoopActivityName(s.coopActivityState.kind)
					: "NONE (START)";
				pushRow("CO-OP SIDE ACTIVITY", actLabel, true, MpMenuRowAction::CycleCoopActivity);
			}
			pushRow("TACTICAL 3D PING", "SEND PING", true, MpMenuRowAction::SendPing);
			pushRow("QUICK COMMS (A:SEND)", QuickCommsLabel(s.selectedQuickCommsIdx),
			        true, MpMenuRowAction::SendQuickComms);
			if(s.selectedMode == GameModeId::GtaRace){
				pushRow("RESET RACE CAR", std::string("SPAWN ") + RaceVehicleShortName(s.selectedRaceVehicleClass),
				        true, MpMenuRowAction::ResetRaceCar);
			}
			if(IsTeamGameMode(s.selectedMode) && !IsCooperativeMode(s.selectedMode)){
				const char *curTeamStr = (s.selectedMode == GameModeId::CopsAndCrooks)
					? ((s.localTeamId % 2u) == 0u ? "CROOKS" : "COPS")
					: ((s.localTeamId % 2u) == 0u ? "RED TEAM" : "BLUE TEAM");
				pushRow("MY TEAM", curTeamStr, true, MpMenuRowAction::SwitchTeam);
			}
			if(s.isHost && (IsPvpCombatMode(s.selectedMode) || s.selectedMode == GameModeId::WaveSurvival)){
				if(IsPvpCombatMode(s.selectedMode) && s.matchState.phase == MatchPhase::WaitingForTeams){
					pushRow("FORCE START MATCH", "START NOW", true, MpMenuRowAction::HostForceStart);
				}
				pushRow("RESTART MATCH", "NEXT ROUND", true, MpMenuRowAction::HostRestartMatch);
				if(IsTeamGameMode(s.selectedMode) && !IsCooperativeMode(s.selectedMode)){
					pushRow("AUTO-BALANCE TEAMS", "BALANCE", true, MpMenuRowAction::HostAutoBalance);
				}
			}
		}else{
			pushRow("NOT IN A MULTIPLAYER SESSION", "-", false);
		}

		pushHeader("CONNECTED CREW & SCOREBOARD");
		if(s.roster.empty()){
			pushRow("NO CONNECTED PLAYERS", "-", false);
		}else{
			const bool showTeams = IsTeamGameMode(s.selectedMode) && !IsCooperativeMode(s.selectedMode);
			for(const auto &r : s.roster){
				const bool isSelf = (r.playerId == s.localPlayerId);
				const char *vTag = r.speaking ? "[TALK] " : (r.muted && !isSelf ? "[MUTE] " : "");
				const char *leadTag = (isStory && r.isLead) ? "[LEAD] " : "";
				const char *lifeTag = (isStory && r.lifeState == CoopPlayerLifeState::Downed) ? "[DOWN] "
					: ((isStory && r.lifeState == CoopPlayerLifeState::Spectating) ? "[SPEC] " : "");
				char nameBuf[80]{};
				if(showTeams){
					const char *tTag = (s.selectedMode == GameModeId::CopsAndCrooks)
						? ((r.teamId % 2u) == 0u ? "[CRK] " : "[COP] ")
						: ((r.teamId % 2u) == 0u ? "[RED] " : "[BLU] ");
					std::snprintf(nameBuf, sizeof(nameBuf), "%s%s%s", vTag, tTag, r.name.c_str());
				}else{
					std::snprintf(nameBuf, sizeof(nameBuf), "%s%s%s%s", vTag, leadTag, lifeTag, r.name.c_str());
				}
				char statsBuf[64]{};
				if(isSelf){
					std::snprintf(statsBuf, sizeof(statsBuf), "K:%u D:%u  %u",
					              static_cast<unsigned>(r.kills),
					              static_cast<unsigned>(r.deaths),
					              static_cast<unsigned>(r.score));
					pushRow(nameBuf, statsBuf, false);
				}else{
					char vStr[16]{};
					if(r.muted) std::snprintf(vStr, sizeof(vStr), "MUTED");
					else std::snprintf(vStr, sizeof(vStr), "V:%u%%", static_cast<unsigned>(r.voiceVolumePct));
					std::snprintf(statsBuf, sizeof(statsBuf), "K:%u D:%u %s",
					              static_cast<unsigned>(r.kills),
					              static_cast<unsigned>(r.deaths),
					              vStr);
					pushRow(nameBuf, statsBuf, true, MpMenuRowAction::CyclePeerVoiceVolume,
					        static_cast<int>(r.playerId));
					if(isStory && (s.isHost || s.isScriptLead) && !r.isLead){
						pushRow("  -> PROMOTE TO SCRIPT LEAD", r.name, true,
						        MpMenuRowAction::TransferLeadToPeer, static_cast<int>(r.playerId));
					}
					if(s.isHost){
						pushRow("  -> KICK PLAYER", r.name, true,
						        MpMenuRowAction::HostKickPeer, static_cast<int>(r.playerId));
						pushRow("  -> BAN PLAYER", r.name, true,
						        MpMenuRowAction::HostBanPeer, static_cast<int>(r.playerId));
					}
				}
			}
		}
	}else if(tab == MpHubTab::VoiceAvatar){
		pushHeader("VOICE CHAT");
		pushRow("VOICE CHANNEL", VoiceChannelModeName(s.selectedVoice), true, MpMenuRowAction::CycleVoice);
		if(s.selectedVoice != VoiceChannelMode::Off){
			pushRow("MIC INPUT", VoiceInputModeName(s.selectedVoiceInputMode), true, MpMenuRowAction::CycleVoiceInputMode);
		}
		char volBuf[24]{};
		std::snprintf(volBuf, sizeof(volBuf), "%u%%", static_cast<unsigned>(s.masterVoiceVolumePct));
		pushRow("VOICE VOLUME", volBuf, true, MpMenuRowAction::CycleMasterVoiceVolume);
		pushRow("MICROPHONE",
		        s.localMicTransmitting ? "TRANSMITTING" : (s.localMicCaptureReady ? "READY" : "OFF / STANDBY"),
		        false);

		pushHeader("IDENTITY & DISPLAY");
		pushRow("PLAYER NAME (A:TYPE)", s.playerName.empty() ? "DEFAULT VR" : s.playerName,
		        editableOffline, MpMenuRowAction::EditPlayerName);
		pushRow("PLAYER NAMEPLATES", s.showPlayerNameplates ? "ON" : "OFF", true, MpMenuRowAction::CycleNameplates);
		pushRow("VR MATCH HUD STRIP", s.showMpHudStrip ? "ON" : "OFF", true, MpMenuRowAction::CycleMpHudStrip);
		pushRow("PLAYER AVATAR",
		        s.avatarLockedByMode ? (s.localAvatarName + " (ROLE)") : s.localAvatarName,
		        !s.avatarLockedByMode, MpMenuRowAction::CycleAvatarModel);
	}else if(tab == MpHubTab::SoloArcade){
		const bool soloReady = editableOffline && !s.soloArcadeMissionBlocked;
		const bool soloActive = editableOffline && (s.soloArcadeMode != SoloArcadeMode::None);
		if(!editableOffline)
			page.headerBanner = "SOLO ARCADE | DISCONNECT MP TO PLAY SOLO";
		else if(s.soloArcadeMissionBlocked)
			page.headerBanner = "SOLO ARCADE | FINISH STORY MISSION FIRST";
		else if(soloActive && !s.soloArcadeSummary.empty())
			page.headerBanner = s.soloArcadeSummary;
		else
			page.headerBanner = "SOLO ARCADE | OFFLINE SINGLEPLAYER MODES";

		if(soloActive){
			pushHeader("ACTIVE SOLO MODE");
			pushRow("STOP SOLO ARCADE", SoloArcadeModeName(s.soloArcadeMode), true, MpMenuRowAction::SoloStopArcade);
			if(s.soloArcadeMode == SoloArcadeMode::StreetRace){
				pushRow("RESET RACE CAR", RaceVehicleShortName(s.soloRaceVehicleClass), true, MpMenuRowAction::SoloResetRaceCar);
			}
		}
		pushHeader("WAVE & SIDE ACTIVITIES");
		pushRow("START WAVE SURVIVAL", "PLAY SOLO", soloReady, MpMenuRowAction::SoloStartWave);
		pushRow("WAVE ARENA", SoloWaveArenaDisplayName(s.soloWaveArena), editableOffline, MpMenuRowAction::SoloCycleWaveArena);
		pushRow("SOLO RAMPAGE", "20 KILLS / 2:00", soloReady, MpMenuRowAction::SoloStartRampage);
		pushRow("SOLO VIGILANTE", "POLICE TARGET", soloReady, MpMenuRowAction::SoloStartVigilante);
		pushRow("SOLO PARAMEDIC", "AMBULANCE RUN", soloReady, MpMenuRowAction::SoloStartParamedic);
		pushRow("SOLO FIREFIGHTER", "EXTINGUISH FIRE", soloReady, MpMenuRowAction::SoloStartFirefighter);
		pushRow("SOLO TAXI", "STREET FARES", soloReady, MpMenuRowAction::SoloStartTaxi);

		pushHeader("STREET RACE");
		pushRow("START STREET RACE", "TIME TRIAL", soloReady, MpMenuRowAction::SoloStartRace);
		pushRow("RACE CIRCUIT", ArenaDisplayName(s.soloRaceArena), editableOffline, MpMenuRowAction::SoloCycleRaceArena);
		pushRow("RACE VEHICLE", RaceVehicleClassName(s.soloRaceVehicleClass), editableOffline, MpMenuRowAction::SoloCycleRaceVehicle);
		char lapBuf[24]{};
		std::snprintf(lapBuf, sizeof(lapBuf), "%u %s",
		              static_cast<unsigned>(s.soloRaceLaps),
		              s.soloRaceLaps == 1u ? "LAP" : "LAPS");
		pushRow("RACE LAPS", lapBuf, editableOffline, MpMenuRowAction::SoloCycleRaceLaps);

		pushHeader("SANDBOX TOOLS");
		pushRow("UNLOCK ALL 3 ISLANDS", s.spAllIslandsUnlocked ? "UNLOCKED" : "STORY LOCKED",
		        editableOffline, MpMenuRowAction::SoloToggleAllIslands);
		pushRow("2*-6* POLICE EVASION DECAY", s.spHighStarEvasionDecay ? "ON" : "OFF",
		        editableOffline, MpMenuRowAction::SoloToggleEvasionDecay);
		pushRow("QUICK-SAVE SNAPSHOT", s.quickSnapshotAvailable ? s.quickSnapshotLabel : "SAVE NOW",
		        editableOffline && s.canSaveQuickSnapshot, MpMenuRowAction::SoloSaveQuickSnapshot);
		pushRow("QUICK-RESTORE SNAPSHOT", s.quickSnapshotAvailable ? s.quickSnapshotLabel : "EMPTY",
		        editableOffline && s.quickSnapshotAvailable, MpMenuRowAction::SoloRestoreQuickSnapshot);
		pushRow("PLACE 3D TACTICAL PING", "AIM RAY", editableOffline, MpMenuRowAction::SoloPlacePing);
		if(s.spPingActive){
			char distBuf[24]{};
			std::snprintf(distBuf, sizeof(distBuf), "%dm (CLEAR)", static_cast<int>(std::round(s.spPingDistanceM)));
			pushRow("CLEAR 3D PING", distBuf, editableOffline, MpMenuRowAction::SoloClearPing);
		}
		pushRow("UNFLIP / RESET CAR", "UPRIGHT", editableOffline, MpMenuRowAction::SoloUnflipCar);
		pushRow("AUTO-UNFLIP CAR", s.spAutoUnflipCar ? "ON (3s)" : "OFF",
		        editableOffline, MpMenuRowAction::SoloToggleAutoUnflip);
		if(!s.soloArcadeNotice.empty()){
			pushRow("LAST EVENT", s.soloArcadeNotice, false);
		}
	}

	return page;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_MULTIPLAYER_MENU_MODEL_H
