#pragma once
#ifndef LIBERTYVR_NET_GAME_SESSION_H
#define LIBERTYVR_NET_GAME_SESSION_H

#include "NetCoopActivities.h"
#include "NetCoopDifficulty.h"
#include "NetCoopDowned.h"
#include "NetCoordinator.h"
#include "NetDiscovery.h"
#include "NetMatchRules.h"
#include "NetMultiplayerMenuModel.h"
#include "NetObjectiveModes.h"
#include "NetProtocol.h"
#include "NetRoomBroker.h"
#include "NetServerFavorites.h"
#include "NetSoloArcade.h"
#include "NetStoryCoop.h"
#include "NetVoiceChat.h"
#include "NetVrPassenger.h"
#include "NetWaveSurvival.h"
#include "client/FlatVrRigInput.h"

#include <cstdint>
#include <string>
#include <vector>

class CPed;
class CVehicle;

namespace NetGameSession {

enum class SessionRole : uint8_t {
	Offline = 0,
	HostListenServer = 1,
	RemoteClient = 2
};

struct UiSnapshot {
	SessionRole role = SessionRole::Offline;
	bool connected = false;
	std::string statusText = "OFFLINE";
	std::string roomCode;
	std::string directHostIp = "127.0.0.1";
	uint16_t directPort = lcvr::net::kDefaultGamePort;
	lcvr::net::GameModeId selectedMode = lcvr::net::GameModeId::FreeRoamCoop;
	lcvr::net::ArenaMapId selectedArena = lcvr::net::ArenaMapId::LibertyCity;
	lcvr::net::TrafficDensityMode selectedTraffic = lcvr::net::TrafficDensityMode::Normal;
	lcvr::net::WantedPolicy selectedWanted = lcvr::net::WantedPolicy::PerPlayer;
	uint8_t selectedMaxWantedStars = 6;
	bool selectedCheatsAllowed = false;
	bool selectedUnlockAllIslands = true;
	bool selectedInviteOnly = false;
	std::string lobbyPassword;
	std::string joinPassword;
	std::string brokerIp;
	uint16_t brokerPort = lcvr::net::kDefaultBrokerPort;
	bool selectedStealthRuleset = false;
	bool selectedFriendlyFire = false;
	uint8_t selectedMinPlayers = 1;
	uint8_t selectedTargetRounds = 6;
	uint16_t selectedKillLimit = 20;
	uint16_t selectedTimeLimitMin = 5;
	uint16_t selectedObjectiveTarget = 0;
	lcvr::net::RaceVehicleClass selectedRaceVehicleClass = lcvr::net::RaceVehicleClass::Sports;
	bool selectedRequireStrictEvenTeams = false;
	lcvr::net::VoiceChannelMode selectedVoice = lcvr::net::VoiceChannelMode::Off;
	lcvr::net::VoiceInputMode selectedVoiceInputMode = lcvr::net::VoiceInputMode::OpenMicVad;
	uint8_t masterVoiceVolumePct = 100;
	bool localMicTransmitting = false;
	bool localMicCaptureReady = false;
	bool localPttHeld = false;
	bool showPlayerNameplates = true;
	uint8_t localPlayerId = lcvr::net::kInvalidPlayerId;
	uint8_t activePlayers = 0;
	uint8_t maxPlayers = 4;
	uint8_t effectiveWantedStars = 0;
	uint8_t localVehicleSeat = 7; // 0=driver, 1..3=passenger, 7=on-foot
	uint8_t localTeamId = 0;
	size_t syncedEntityCount = 0;
	lcvr::net::WaveState waveState{};
	lcvr::net::MatchLifecycleState matchState{};
	lcvr::net::CoopActivityState coopActivityState{};
	std::string objectiveSummary;
	std::string matchSummary;
	std::string coopActivitySummary;
	lcvr::net::SoloArcadeMode soloArcadeMode = lcvr::net::SoloArcadeMode::None;
	bool soloArcadeMissionBlocked = false;
	lcvr::net::ArenaMapId soloWaveArena = lcvr::net::ArenaMapId::LibertyCity;
	lcvr::net::ArenaMapId soloRaceArena = lcvr::net::ArenaMapId::Portland;
	lcvr::net::RaceVehicleClass soloRaceVehicleClass = lcvr::net::RaceVehicleClass::Sports;
	uint8_t soloRaceLaps = 2;
	std::string soloArcadeSummary;
	std::string soloArcadeNotice;
	bool spAllIslandsUnlocked = false;
	bool spHighStarEvasionDecay = false;
	bool quickSnapshotAvailable = false;
	std::string quickSnapshotLabel;
	bool spPingActive = false;
	float spPingDistanceM = 0.0f;
	bool spAutoUnflipCar = false;
	bool comfortCurbDragRecovery = true;
	uint16_t localAvatarId = 0;
	std::string localAvatarName;
	bool avatarLockedByMode = false;
	std::string targetJoinRoomCode;
	bool arenaBoundaryWarning = false;
	struct PeerVoiceUiState {
		uint8_t playerId = lcvr::net::kInvalidPlayerId;
		bool speaking = false;
		bool muted = false;
		uint8_t volumePct = 100;
	};
	std::vector<lcvr::net::DiscoveredLanServer> lanServers;
	std::vector<lcvr::net::SavedFavoriteServer> favoriteServers;
	std::vector<lcvr::net::PlayerScoreEntry> scoreboard;
	std::vector<PeerVoiceUiState> peerVoiceStates;
};

bool IsActive();
SessionRole Role();
bool IsLocalPlayerPassenger();
bool IsLocalPassengerTransitioning();
bool GetLocalPassengerVehicleAndSeat(CVehicle **outVeh, uint8_t *outSeat = nullptr);
void SyncLocalPassengerSeatPose(bool postPhysics);
void RefreshLocalPassengerPreRenderPose(CPed *ped);
bool AreLocalScriptsAuthorized();
bool AreCheatsAllowed();
std::string GetObjectiveSummary();
std::string GetMatchSummary();

bool HostSession(lcvr::net::GameModeId mode,
                 lcvr::net::ArenaMapId arena,
                 uint16_t port = lcvr::net::kDefaultGamePort);
bool JoinSession(const std::string &hostIp,
                 uint16_t port = lcvr::net::kDefaultGamePort);
bool JoinByRoomCode(const std::string &roomCode);
void Disconnect();

// Hard world-reload session transitions (safe SP <-> MP boundary with zero leaked state).
void RequestHostWithReload(lcvr::net::GameModeId mode,
                           lcvr::net::ArenaMapId arena,
                           uint16_t port = lcvr::net::kDefaultGamePort);
void RequestJoinWithReload(const std::string &hostIp,
                           uint16_t port = lcvr::net::kDefaultGamePort);
void RequestJoinByRoomCodeWithReload(const std::string &roomCode);
void RequestDisconnectToSinglePlayerWithReload();
void RequestDisconnectToMainMenuOrSpWithReload();
bool RequestReloadStoryCoopHostWorld(const std::string &coopSavePath,
                                     uint64_t campaignId = 0,
                                     bool fromSpSlot = false);
bool RequestHostStoryCoopMenuRestart(bool wantToLoad, int32_t saveSlot);
bool HasPendingWorldTransition();
bool IsPendingTransitionReturnToMainMenu();
// Executed at the top of the main frame loop (outside CGame::Process / CWorld::Process).
bool ExecutePendingWorldTransition();

// Story Co-op & Shared 5-Tab Multiplayer Hub Controls:
void CycleSelectedCoopDifficulty(int direction);
void CycleSelectedCoopSharedLives(int direction);
void CycleSelectedMaxPlayers(int direction);
void RefreshCoopSaveChoices();
void CycleSelectedCoopSave(int direction);
bool ImportSelectedSpSaveToCoop(std::string *outNotice = nullptr);
bool DeleteSelectedCoopSave(std::string *outNotice = nullptr);
bool RequestTransferScriptLead(uint8_t newLeadPlayerId);
bool RequestSaveCoopCampaignNow(std::string *outNotice = nullptr);
bool IsStoryCoopActive();
bool IsLocalScriptLead();
bool GetActiveCoopScriptedCamera(float outPos[3], float outFwd[3], float outUp[3], float &outFovDeg);
lcvr::net::MpMenuSnapshotInput BuildMultiplayerMenuSnapshot(bool inMainMenu, bool includeSoloArcade);
bool CycleMultiplayerMenuAction(lcvr::net::MpMenuRowAction action, int auxIndex, int direction,
                                bool inMainMenu, std::string &outNotice);
bool ActivateMultiplayerMenuAction(lcvr::net::MpMenuRowAction action, int auxIndex,
                                   bool inMainMenu, bool skipConfirm, std::string &outNotice);

void CycleSelectedMode(int direction);
void CycleSelectedArena(int direction);
void CycleSelectedTraffic(int direction);
void CycleSelectedWanted(int direction);
void CycleSelectedMaxWantedStars(int direction);
void CycleSelectedCheatsAllowed(int direction = 1);
void CycleSelectedUnlockAllIslands(int direction = 1);
void CycleSelectedInviteOnly(int direction = 1);
void CycleLobbyPasswordPreset(int direction = 1);
void CycleJoinPasswordPreset(int direction = 1);
void SetLobbyPassword(const std::string &password);
void SetJoinPassword(const std::string &password);
bool SaveCurrentTargetAsFavorite(const std::string &customName = "");
bool RemoveFavoriteServer(size_t index);
void CycleSelectedStealthRuleset(int direction = 1);
void CycleSelectedFriendlyFire(int direction = 1);
void CycleSelectedMinPlayers(int direction);
void CycleSelectedTargetRounds(int direction);
void CycleSelectedKillLimit(int direction);
void CycleSelectedTimeLimitMin(int direction);
void CycleSelectedObjectiveTarget(int direction);
void CycleSelectedRaceVehicleClass(int direction);
void CycleSelectedStrictEvenTeams(int direction = 1);
void CycleVoiceMode(int direction);
void CycleVoiceInputMode(int direction = 1);
void CycleMasterVoiceVolume(int direction);
void CyclePeerVoiceVolume(uint8_t playerId, int direction = 1);
void TogglePeerMuted(uint8_t playerId);
void SetLocalPushToTalkHeld(bool held);
void CycleShowPlayerNameplates(int direction = 1);
void CycleShowMpHudStrip(int direction = 1);
bool IsShowMpHudStripEnabled();
bool FormatPersistentVrHudStrip(char *line1, size_t line1Cap, char *line2, size_t line2Cap);
void TriggerWanDirectoryRefresh();
bool CastPostMatchMapVote(uint8_t optionIndex);
void CycleLocalAvatarModel(int direction = 1);
bool SetLocalAvatarModel(uint16_t avatarId);
uint16_t GetLocalAvatarModelId();
const char *GetLocalAvatarModelName();
bool RequestSelectTeam(uint8_t teamOrAuto); // 0=Red/Crooks, 1=Blue/Cops, 2=Auto
bool HostForceStartMatch();
bool HostRestartMatch();
bool HostAutoBalanceTeams();
bool HostKickPlayer(uint8_t playerId);
bool HostBanPlayer(uint8_t playerId);
bool HostApplyLiveHotReload();
bool CancelPendingConnect();
void CycleSelectedQuickComms(int direction);
bool SendQuickCommsCallout(uint8_t calloutIndex);
bool ResetLocalRaceVehicle();
bool StartCoopActivity(lcvr::net::CoopActivityKind kind);
bool StopCoopActivity();
bool CycleCoopActivity(int direction);
bool IsSoloArcadeActive();
bool StartSoloWaveSurvival(lcvr::net::ArenaMapId arena);
bool StartSoloSideActivity(lcvr::net::CoopActivityKind kind);
bool StartSoloStreetRace(lcvr::net::ArenaMapId arena,
                         lcvr::net::RaceVehicleClass vehClass,
                         uint8_t laps);
bool StopSoloArcade();
bool ResetSoloRaceVehicle();
void CycleSoloWaveArena(int direction);
void CycleSoloRaceArena(int direction);
void CycleSoloRaceVehicleClass(int direction);
void CycleSoloRaceLaps(int direction);
bool IsSinglePlayerAllIslandsUnlocked();
bool SetSinglePlayerAllIslandsUnlocked(bool unlock);
bool ToggleSinglePlayerAllIslandsUnlocked();
bool ToggleSinglePlayerHighStarEvasionDecay();
bool ToggleSinglePlayerAutoUnflipCar();
bool UnflipOrResetLocalVehicle();
bool IsComfortCurbDragRecoveryEnabled();
bool ToggleComfortCurbDragRecovery();
bool HasLocalTacticalPing();
bool ClearLocalTacticalPing();
bool HasQuickSnapshot();
std::string GetQuickSnapshotLabel();
bool CanSaveQuickSnapshot();
bool SaveQuickSnapshot();
bool RequestRestoreQuickSnapshot();
bool DeleteQuickSnapshot();
lcvr::net::GameModeId SelectedMode();
lcvr::net::ArenaMapId SelectedArena();
lcvr::net::TrafficDensityMode SelectedTraffic();
lcvr::net::WantedPolicy SelectedWanted();
uint8_t SelectedMaxWantedStars();
bool SelectedCheatsAllowed();
bool SelectedUnlockAllIslands();
bool SelectedStealthRuleset();
bool SelectedFriendlyFire();
uint8_t SelectedMinPlayers();
uint8_t SelectedTargetRounds();
uint16_t SelectedKillLimit();
uint16_t SelectedTimeLimitMin();
uint16_t SelectedObjectiveTarget();
lcvr::net::RaceVehicleClass SelectedRaceVehicleClass();
bool SelectedRequireStrictEvenTeams();
lcvr::net::VoiceChannelMode SelectedVoiceMode();
void SetDirectConnectTarget(const std::string &hostIp, uint16_t port);
void SetBrokerEndpoint(const std::string &brokerIp, uint16_t brokerPort = lcvr::net::kDefaultBrokerPort);
void SetTargetJoinRoomCode(const std::string &roomCode);
void SetLocalPlayerName(const std::string &name);
void SetLocalSimulatedRigPose(const lcvr::net::FlatSimulatedRigPose *overridePose);

// 3D Tactical Ping (VR aim/position or safe Lua lcvr.net.sendPing).
bool SendTacticalPingAtAimOrPos();
bool SendTacticalPingAt(float x, float y, float z, uint8_t pingKind = 0);

// Multi-seat VR DoorGrabGesture & passenger exit hooks (called from QuestDrivingVR).
bool OnExteriorDoorGrabTriggered(CVehicle *vehicle, bool grabbedRightSide, bool grabbedRear = false);
void RequestLeavePassengerSeat();

void TriggerLanScan(bool forceRestartSweep = true);
// Lightweight background LAN discovery + listen-host beacon poll (safe to call even when paused / in LovePad).
void PollBackgroundNetwork();
UiSnapshot GetUiSnapshot();

struct InspectorLabelTarget {
	lcvr::net::Vec3 worldPos{};
	std::string label;
	uint8_t kind = 0; // 0=player, 1=vehicle, 2=ped, 3=cop
	bool localOwned = false;
};
void GetInspectorTargets(std::vector<InspectorLabelTarget> &out);

// Called once per game tick from VrScripting::OnGameTick() (fast early-out when Offline).
void Tick();
void Shutdown();

// Called from OculusVR::BeginTrackedWeaponFire() when the local player fires a weapon.
void OnLocalWeaponFired(int hand, int weaponType,
                        float ox, float oy, float oz,
                        float dx, float dy, float dz);

} // namespace NetGameSession

#endif // LIBERTYVR_NET_GAME_SESSION_H
