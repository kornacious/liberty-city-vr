#include "common.h"
#include "NetGameSession.h"
#include "client/NetClientPoolGuards.h"
#include "client/NetClientTransition.h"
#include "NetCoordinator.h"
#include "NetDistributedWorld.h"
#include "WorldSession.h"
#include "NetDiscovery.h"
#include "NetMatchRules.h"
#include "NetObjectiveModes.h"
#include "NetQuantize.h"
#include "NetRoomBroker.h"
#include "NetMpConfigStore.h"
#include "NetServerFavorites.h"
#include "NetSoloArcade.h"
#include "NetSpawnResolver.h"
#include "NetTransport.h"
#include "NetVoiceChat.h"
#include "NetVoiceSpatializer.h"
#include "NetVrPassenger.h"
#include "NetVrRigCodec.h"
#include "NetWaveSurvival.h"
#include "VrScriptingRuntime.h"
#include "QuestAmbientCamera.h"
#include "QuestAudio.h"
#include "QuestMusic.h"
#include "QuestPagerInbox.h"
#include "QuestPda.h"
#include "QuestTrafficVisibility.h"
#include "QuestUpstate.h"
#include "ModelSets.h"
#include "NativeAudioOutput.h"
#include "PlatformServices.h"
#include "OculusVR.h"
#include "VrBodyIK.h"
#include "PlayerAvatarModel.h"
#include "VrRagdoll.h"
#include "VrRemoteBodyIK.h"
#include "AnimBlendAssociation.h"
#include "AnimManager.h"
#include "AudioManager.h"
#include "Automobile.h"
#include "Boat.h"
#include "Bridge.h"
#include "Building.h"
#include "Camera.h"
#include "CarCtrl.h"
#include "CivilianPed.h"
#include "Clock.h"
#include "ColPoint.h"
#include "Collision.h"
#include "CopPed.h"
#include "CutsceneHead.h"
#include "CutsceneMgr.h"
#include "Directory.h"
#include "DMAudio.h"
#include "Dummy.h"
#include "Explosion.h"
#include "FileMgr.h"
#include "Fire.h"
#include "Frontend.h"
#include "Game.h"
#include "Garages.h"
#include "General.h"
#include "GenericGameStorage.h"
#include "Heli.h"
#include "Hud.h"
#include "Messages.h"
#include "MusicManager.h"
#include "ModelIndices.h"
#include "ModelInfo.h"
#include "Object.h"
#include "OnscreenTimer.h"
#include "Pad.h"
#include "Particle.h"
#include "PathFind.h"
#include "Ped.h"
#include "PedType.h"
#include "Phones.h"
#include "Pickups.h"
#include "Plane.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "PointLights.h"
#include "Pools.h"
#include "Population.h"
#include "Projectile.h"
#include "ProjectileInfo.h"
#include "Radar.h"
#include "Restart.h"
#include "RpAnimBlend.h"
#include "sampman.h"
#include "Script.h"
#include "ScriptCommands.h"
#include "SpecialFX.h"
#include "Stats.h"
#include "Streaming.h"
#include "Text.h"
#include "Timer.h"
#include "Train.h"
#include "User.h"
#include "Vehicle.h"
#include "VehicleModelInfo.h"
#include "VisibilityPlugins.h"
#include "Wanted.h"
#include "WaterCannon.h"
#include "WaterLevel.h"
#include "WeaponInfo.h"
#include "Weather.h"
#include "World.h"
#include "NetPedAnimSync.h"
#include "Zones.h"
#include "CoopSaveManager.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

extern int GetVrCheatCount(void);
extern bool GetVrCheatToggleState(int index, bool *enabled);
extern bool ActivateVrCheat(int index);

extern int32 gNumRetunePresses;
extern int32 gRetuneCounter;

namespace NetGameSession {

CVector ComputeSafeDoorExitWorldPos(CVehicle *veh, uint8_t seatIndex, CPlayerPed *localPed);
void FinalizePassengerExitNow(CVehicle *veh, uint16_t vehId, uint8_t seat);
void StepLocalPassengerLifecycle(CPlayerPed *localPed, uint32_t nowMs);
void StepSoloArcade(CPlayerPed *localPed, uint32_t nowMs);

namespace {

using namespace lcvr::net;

struct RemoteAvatarProxy {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	int32 pedPoolRef = -1; // Generation-checked CPools::GetPedRef handle (never raw CPed*)
	int32 spawnedModelId = -1;
	uint16_t spawnedAvatarId = 0;
	int32 radarBlip = 0;
	int32 radarBlipColor = -1;
	bool radarBlipVisible = false;
	uint32_t lastSeenMs = 0;
	uint32_t lastLoudFireMs = 0;
	bool hasFiredLoud = false;
	int32 lastAnimId = -1;
	int32 equippedWeaponType = WEAPONTYPE_UNARMED;
	int32 equippedLeftWeaponType = WEAPONTYPE_UNARMED;
	RpAtomic *leftWeaponAtomic = nil;
	NetVrRigSnapshot lastSampled{};
	bool prevInVehicle = false;
	uint8_t prevVehicleSeat = 7;
	uint16_t prevVehicleNetId = kInvalidEntityId;
	uint32_t doorSwingUntilMs = 0;
	uint16_t doorSwingVehId = kInvalidEntityId;
	uint8_t doorSwingSeat = 0;
	// V3-4 Victim-authoritative health & invulnerability state:
	uint8_t syncedHealth = 100;
	uint8_t syncedArmour = 0;
	bool syncedAlive = true;
	bool syncedInvulnerable = false;
	bool syncedSpawnProtected = false;
	uint8_t syncedShieldRemSec = 0;
	uint16_t syncedDeathAnimId = 0xFFFFu;
	bool hasSyncedHealth = false;
	bool onTrain = false;
	Vec3 trainInteriorPos{};
};

std::string gLocalPlayerName = "ClientVR";
FlatSimulatedRigPose gLocalSimulatedRig{};

inline RpClump *SafeGetClump(CEntity *e)
{
	return (e != nil && e->m_rwObject != nil) ? e->GetClump() : nil;
}

inline CPed *ResolveAvatarProxyPed(RemoteAvatarProxy &proxy)
{
	return ResolvePedPoolRef(proxy.pedPoolRef);
}

inline CPed *ResolveAvatarProxyPedConst(const RemoteAvatarProxy &proxy)
{
	int32 ref = proxy.pedPoolRef;
	return ResolvePedPoolRef(ref);
}

struct SyncedWorldEntityProxy {
	uint16_t entityId = kInvalidEntityId;
	NetEntityKind kind = NetEntityKind::Vehicle;
	int32 poolRef = -1; // CPools::GetVehicleRef or CPools::GetPedRef
	float lastSyncedHealth = -1.0f;
	bool destroyed = false;
	int32 lastAnimId = -1;
	int32 driverPoolRef = -1;
	uint16_t driverModelId = 0;
	int32 driverLastAnimId = -1;
	std::array<int32, 3> passengerPoolRefs{ -1, -1, -1 };
	std::array<uint16_t, 3> passengerModelIds{ 0u, 0u, 0u };
	std::array<int32, 3> passengerLastAnimIds{ -1, -1, -1 };
	bool isKinematic = false;
	uint8_t appliedDamageMask = 0;
	uint32_t localHitPredictUntilMs = 0;
	uint32_t lastInteractionSentMs = 0;
	uint32_t lastFireParticleMs = 0;
	uint32_t lastSpeechMs = 0;
	int32 equippedWeaponType = WEAPONTYPE_UNARMED;
	// V3-4 Native STATUS_PHYSICS post-physics correction state:
	bool hasPendingPostPhysicsPose = false;
	bool postPhysicsRestMode = false;
	NetVehicleSnapshot pendingPostPhysicsSnap{};
	uint8_t lastAnimState = 0;
	// V3-7 Wave Survival distributed combatant tracking:
	bool isWaveEnemy = false;
	uint32_t lastWaveOrderMs = 0;
	uint32_t waveFarSinceMs = 0;
	uint32_t lastRemoteFireFxMs = 0;
};

struct CustodianVehicleState {
	uint16_t vehNetId = kInvalidEntityId;
	int32 poolRef = -1;
	uint32_t startedMs = 0;
	uint32_t stillSinceMs = 0;
};

struct HostRetaliatingDriver {
	uint16_t pedNetId = kInvalidEntityId;
	uint16_t vehNetId = kInvalidEntityId;
	uint8_t targetPlayerId = kInvalidPlayerId;
	bool aggressive = false;
	bool wantsReclaimCar = false;
	bool engaged = false;
	uint32_t spawnedMs = 0;
	uint32_t lastAttackMs = 0;
	uint32_t lastSpeechMs = 0;
};

struct RecentCarExplosion {
	CVector pos{};
	uint32_t atMs = 0;
};

constexpr int32 kClaudeModelId = 0;

// Clean 10-mode roster: FreeRoamNoTraffic retired (use Traffic: Off in Co-op Sandbox),
// Stealth DM/TDM folded into the Stealth Ruleset toggle under Deathmatch & Team Deathmatch.
constexpr GameModeId kSelectableModes[] = {
	GameModeId::StoryCoop,
	GameModeId::FreeRoamCoop,
	GameModeId::WaveSurvival,
	GameModeId::FenTy0_Deathmatch,
	GameModeId::FenTy2_TeamDeathmatch,
	GameModeId::FenTy4_StashTheCash,
	GameModeId::FenTy5_CaptureTheFlag,
	GameModeId::FenTy6_RatRace,
	GameModeId::FenTy7_Domination,
	GameModeId::GtaRace,
	GameModeId::CopsAndCrooks
};

// 4 Open/Island maps + 9 compact district arenas across Portland, Staunton Island, and Shoreside Vale.
constexpr ArenaMapId kSelectableArenas[] = {
	ArenaMapId::LibertyCity,
	ArenaMapId::Portland,
	ArenaMapId::Staunton,
	ArenaMapId::Shoreside,
	ArenaMapId::Chinatown,
	ArenaMapId::TheDocks,
	ArenaMapId::BellevillePark,
	ArenaMapId::FortStaunton,
	ArenaMapId::Torrington,
	ArenaMapId::TheTower,
	ArenaMapId::IndustrialPark,
	ArenaMapId::FrancisAirport,
	ArenaMapId::CochraneDam
};

SessionRole gRole = SessionRole::Offline;
GameModeId gSelectedMode = GameModeId::FreeRoamCoop;
ArenaMapId gSelectedArena = ArenaMapId::LibertyCity;
TrafficDensityMode gSelectedTraffic = TrafficDensityMode::Normal;
WantedPolicy gSelectedWanted = WantedPolicy::PerPlayer;
uint8_t gSelectedMaxWantedStars = 6;
bool gSelectedCheatsAllowed = false;
bool gSelectedUnlockAllIslands = true;
bool gSelectedStealthRuleset = false;
bool gSelectedFriendlyFire = false;
uint8_t gSelectedMinPlayers = 1;
uint8_t gSelectedTargetRounds = 6;
// Phase V3-11: Story / Mission Co-op & Main Menu Hub state
CoopDifficultyPreset gSelectedCoopDifficulty = CoopDifficultyPreset::CoopBalanced;
uint8_t gSelectedCoopSharedLives = 3;
uint8_t gSelectedMaxPlayers = 4;
bool gMpConfigLoaded = false;
std::string gSavedCoopSavePathPref;
uint32_t gStoryCoopSpawnWaitStartMs = 0;

bool gEnteredMpFromMainMenu = false;
struct CoopSavePickerChoice {
	coopsave::CoopStartSource source = coopsave::CoopStartSource::NewCampaign;
	int slotIndex = 0;
	std::string savePath;
	std::string label = "NEW CO-OP CAMPAIGN";
	uint64_t campaignId = 0;
};
std::vector<CoopSavePickerChoice> gCoopSaveChoices;
size_t gSelectedCoopSaveChoiceIdx = 0;
uint64_t gActiveCoopCampaignId = 0;
std::string gActiveCoopSavePath;
coopsave::CoopSaveMetadata gActiveCoopMeta{};
std::unordered_set<int32> gScaledMissionPedRefs;
std::vector<int32> gSyncedCoopMissionBlips;
std::array<std::string, 4> gLastLeadSpecialNames{};
std::array<std::string, 4> gAppliedCoopSpecialNames{};
struct LeadHighlightedAreaEntry {
	Vec3 pos{};
	float radius = 2.0f;
	uint32_t seenAtMs = 0;
};
std::vector<LeadHighlightedAreaEntry> gLeadHighlightedAreas;
std::unordered_map<uint16_t, VehicleNpcPassengersPacket> gLastSentNpcPaxByVehNetId;
struct LeadCutsceneHeadRecord {
	void *parentObj = nullptr;
	int32 modelId = 0;
	std::string animName;
};
std::unordered_map<void *, LeadCutsceneHeadRecord> gLeadCutsceneHeads;
uint32_t gPendingCutsceneSeekMs = 0;
bool gPrevLeadScriptedCamActive = false;
uint32_t gLastLeadScriptedCamSendMs = 0;
bool gLocalApplyingScriptedCam = false;
std::vector<int32> gHiddenCutsceneStaticDoorRefs;
CVector gLastCutsceneStreamCamPos(0.0f, 0.0f, 0.0f);
bool gHasLastCutsceneStreamCamPos = false;
bool gPrevLeadPrisonOutfit = false;
bool gPrevAppliedPrisonOutfit = false;
bool gPrevLeadPlayingIntro = false;
bool gNonLeadIntroTrafficSuppressed = false;
bool gHasInitializedCoopWorldReloadSeq = false;
uint16_t gLastAppliedCoopWorldReloadSeq = 0;
bool gPendingCoopReloadRegroup = false;
bool gPendingCoopReloadIsNewGame = false;
uint32_t gPendingCoopReloadRegroupSinceMs = 0;
Vec3 gCoopReloadOldLeadPos{};

struct CoopPreCutsceneSavedState {
	bool valid = false;
	Vec3 pedPos{};
	float pedYawRad = 0.0f;
	eLevelName level = LEVEL_INDUSTRIAL;
	bool wasDriver = false;
	bool wasPassenger = false;
	int32 vehPoolRef = -1;
	uint16_t vehNetId = kInvalidEntityId;
	uint8_t seat = 7u;
	uint8_t driverPlayerId = kInvalidPlayerId;
	Vec3 vehPos{};
	float vehYawRad = 0.0f;
	uint8 prevVehicleCreatedBy = RANDOM_VEHICLE;
	bool pinnedDespawn = false;
	bool vehIsRoad = false;
};
CoopPreCutsceneSavedState gPreCutsceneSavedState{};

struct PendingCoopPassengerFollow {
	bool active = false;
	uint16_t vehNetId = kInvalidEntityId;
	uint8_t seat = 7u;
	uint8_t driverPlayerId = kInvalidPlayerId;
	Vec3 fallbackLeadPos{};
	float fallbackLeadYawRad = 0.0f;
	CoopObstructionZone avoidZone{};
	bool wasObstructed = false;
	bool returnToSavedSpot = false;
	uint32_t deadlineMs = 0;
	uint32_t lastRequestMs = 0;
};
PendingCoopPassengerFollow gPendingCoopPassengerFollow{};

struct PendingLeadPromotionRegroup {
	bool active = false;
	uint8_t newLeadPlayerId = kInvalidPlayerId;
	uint32_t sinceMs = 0;
	bool hadCutsceneSavedState = false;
	CoopPreCutsceneSavedState cutsceneSavedState{};
};
PendingLeadPromotionRegroup gPendingLeadPromotionRegroup{};

bool gHasInitializedNonLeadMissionSeq = false;
uint32_t gLastNonLeadMissionSeq = 0u;
uint32_t gLastCutsceneEndMissionSeq = 0u;
std::unordered_map<uint8_t, uint32_t> gLastLeadYieldSentMsByPid;
uint32_t gLastLeadGarageTrapCheckMs = 0u;
std::unordered_map<uint8_t, uint32_t> gLastLeadGarageRescueSentMsByPid;
uint32_t gCutsceneEndedWithoutRegroupSinceMs = 0u;
uint32_t gNonLeadInsideSealedGarageSinceMs = 0u;
uint32_t gLastNonLeadGarageSelfRescueMs = 0u;
uint32_t gLastLeadBuildingSwapHash = 0;
uint32_t gLastAppliedBuildingSwapHash = 0;
uint32_t gLastLeadMissionObjectsHash = 0;
uint32_t gLastAppliedMissionObjectsHash = 0;
std::vector<int32> gSyncedCoopMissionObjectRefs;
std::vector<int32> gHiddenByMissionObjectObjRefs;
std::vector<int32> gHiddenByMissionObjectBldgRefs;
std::vector<int32> gHiddenByMissionObjectDummyRefs;
bool gLocalCoopDowned = false;
bool gLocalCoopSpectating = false;
CoopPlayerLifeState gPrevLocalCoopLifeState = CoopPlayerLifeState::Alive;
bool gHandledCoopTeamWipe = false;
bool gReportedLocalBustedInMission = false;
bool gLeadHadMissionFlagScript = false;
uint32_t gLeadOrphanOnMissionSinceMs = 0;
bool gPrevLeadOnMission = false;
bool gPrevLeadCutsceneRunning = false;
std::string gLastLeadCutsceneName;
uint16_t gCoopMissionSeq = 0;
uint32_t gLastCoopMissionStateSyncMs = 0;
uint32_t gLastCoopMissionBlipSyncMs = 0;
uint32_t gLastCoopGarageSyncMs = 0;
uint32_t gLastCoopProfileSyncMs = 0;
uint32_t gLastCoopRevivePulseMs = 0;
uint32_t gNextCoopSaveTransferId = 1;
bool gCoopSaveTxActive = false;
CoopSaveChunkMetaPacket gCoopSaveTxMeta{};
std::vector<uint8_t> gCoopSaveTxBytes;
uint16_t gCoopSaveTxNextChunk = 0;
CoopSaveMirrorAssembler gCoopSaveRxAssembler;
uint16_t gSelectedKillLimit = 20;
uint16_t gSelectedTimeLimitMin = 5;
uint16_t gSelectedObjectiveTarget = 0;
RaceVehicleClass gSelectedRaceVehicleClass = RaceVehicleClass::Sports;
bool gSelectedRequireStrictEvenTeams = false;
bool gAllIslandsUnlockedApplied = false;
struct SwappedBridgeBuilding {
	int32 poolRef = -1;
	int32 origModelId = -1;
};
std::vector<int32> gHiddenIslandBarrierBuildings;
std::vector<int32> gHiddenIslandBarrierObjects;
std::vector<SwappedBridgeBuilding> gSpSwappedBridgeBuildings;
bool gSpAllIslandsUnlocked = false;
const CPlayerPed *gSpAllIslandsOwnerPed = nil;
bool gSpSavedIslandStatsValid = false;
int32 gSpOrigIndustrialPassed = 0;
int32 gSpOrigCommercialPassed = 0;
int32 gSpOrigSuburbanPassed = 0;
VoiceChannelMode gSelectedVoice = VoiceChannelMode::Off;
VoiceInputMode gSelectedVoiceInputMode = VoiceInputMode::OpenMicVad;
uint8_t gMasterVoiceVolumePct = 100;
bool gLocalPttHeld = false;
uint32_t gLocalMicSpeakingUntilMs = 0;
bool gShowPlayerNameplates = true;
bool gShowMpHudStrip = true;
uint8_t gLocalVotedMapOption = 0xFFu;
uint32_t gLastAppliedMapVoteRotationSeq = 0u;
bool gCompSpectateCamActive = false;
uint8_t gCompSpectateTargetPid = kInvalidPlayerId;
uint32_t gLastCompSpectateSwitchMs = 0u;
Vec3 gActivePingPos{};
uint8_t gActivePingSender = kInvalidPlayerId;
uint8_t gActivePingKind = 0;
uint16_t gLastRadioSyncVehId = kInvalidEntityId;
uint8_t gLastSentCarRadioStation = 0xFFu;
uint32_t gLastSentCarRadioSyncMs = 0u;
uint32_t gLastSentCarRadioCustomHash = 0u;
uint8_t gSyncedPassengerRadioStation = 0xFFu;
uint16_t gSyncedPassengerRadioVehId = kInvalidEntityId;
uint16_t gLastBombSyncVehId = kInvalidEntityId;
uint8_t gLastSentCarBombType = 0u;
std::array<uint8_t, NUM_GARAGES> gLastGarageStates{};
std::array<uint32_t, NUM_GARAGES> gRemoteGarageOverrideUntilMs{};
uint32_t gLastGarageScanMs = 0u;
int32 gCoopActivityBlip = 0;
Vec3 gCoopActivityBlipPos{};
bool gCoopActivityPrevActive = false;
uint32_t gCoopActivityPaidCash = 0u;
uint32_t gLastCoopFireRefreshMs = 0u;

// Offline Singleplayer Solo Arcade state (zero main.scm, auto-cleans on mission/save/MP).
SoloArcadeController gSoloArcade;
std::vector<int32> gSoloWaveEnemyRefs;
std::unordered_set<int32> gSoloCountedDeadPedRefs;
int32 gSoloArcadeBlip = 0;
Vec3 gSoloArcadeBlipPos{};
int32 gSoloArcadeVehRef = -1;
const CPlayerPed *gSoloArcadeOwnerPed = nil;
uint32_t gSoloLastAiRefreshMs = 0u;
uint32_t gSoloLastHudRefreshMs = 0u;
uint32_t gSoloLastRampageScanMs = 0u;
uint32_t gSoloWaveSpawnSeq = 0u;
bool gSoloPlayerDeathRecorded = false;
bool gSoloFireLitForPos = false;
Vec3 gSoloFirePos{};
uint32_t gSoloFireLitAtMs = 0u;
bool gSoloVigilanteSpawnedForPos = false;
Vec3 gSoloVigilanteTargetPos{};
uint32_t gSoloRaceFlippedSinceMs = 0u;
uint32_t gSoloLastManualRaceResetMs = 0u;
std::string gSoloArcadeNotice;

struct PeerVoicePref {
	bool muted = false;
	uint8_t volumePct = 100;
};
std::unordered_map<uint8_t, PeerVoicePref> gPeerVoicePrefs;
std::string gDirectHostIp = "127.0.0.1";
uint16_t gDirectPort = kDefaultGamePort;
std::string gBrokerIp;
uint16_t gBrokerPort = kDefaultBrokerPort;
bool gSelectedInviteOnly = false;
std::string gLobbyPassword;
std::string gJoinPassword;
std::vector<SavedFavoriteServer> gFavoriteServers;
bool gFavoritesLoaded = false;
std::string gTargetJoinRoomCode;
uint64_t gPendingExpectedServerKeyFingerprint = 0u;
uint8_t gSelectedQuickCommsIdx = 0u;
std::string gPendingBrokerLookupCode;
uint32_t gPendingBrokerLookupStartMs = 0u;
std::string gWanRelayFallbackRoomCode;
uint32_t gWanDirectConnectStartMs = 0u;
bool gWanRelayFallbackAttempted = false;
std::array<uint8_t, 16> gHostBrokerToken{};
uint32_t gLastBrokerRegisterMs = 0;
std::string gStatusText = "OFFLINE";
bool gBoundaryWarning = false;

std::unique_ptr<NetCoordinator> gHostCoordinator;
std::unique_ptr<NetClientSession> gClient;
std::unique_ptr<INetTransport> gPendingWanTransport;
LanDiscoveryResponder gLanResponder;
LanDiscoveryScanner gLanScanner;
NetRoomBrokerClient gBrokerClient;
ArenaPickupManager gPickups;

std::unordered_map<uint8_t, RemoteAvatarProxy> gRemoteProxies;
std::unordered_map<uint16_t, SyncedWorldEntityProxy> gWorldEntities;
std::unordered_map<int32, uint16_t> gVehRefToNetId;
std::unordered_map<uint16_t, int32> gBridgedHostNetToVehRef;
std::unordered_map<int32, uint16_t> gBridgedHostVehRefToNet;
std::unordered_map<uint16_t, int32> gBridgedHostNetToPedRef;
std::unordered_map<int32, uint16_t> gBridgedHostPedRefToNet;
std::unordered_map<uint16_t, uint32_t> gBridgedHostPedHitUntilMs;
std::unordered_map<uint16_t, uint32_t> gBridgedHostPedLastSoundStart;
std::unordered_map<uint16_t, uint32_t> gBridgedHostCarDriverLastSoundStart;
std::unordered_map<uint16_t, HostRetaliatingDriver> gHostRetaliatingDrivers;

// V3 Distributed Client-Authoritative Ambient Population state (unified across all clients).
struct HostedAmbientEntity {
	uint32_t tempId = 0;
	uint16_t netId = kInvalidEntityId;
	uint16_t leaseEpoch = 1;
	NetEntityKind kind = NetEntityKind::Vehicle;
	int32 poolRef = -1;
	uint16_t modelId = 0;
	uint8_t pedType = 0; // AmbientPedKind
	float credit = 0.0f;
	bool neverSent = true;
	bool urgent = false;
	bool lastDeadOrWrecked = false;
	bool lastSiren = false;
	bool lastHorn = false;
	uint16_t lastHealth = 100;
	uint8_t lastDamageMask = 0;
	uint32_t lastHitUntilMs = 0;
	uint32_t lastHandoverMs = 0;
};

int gReplicaConstructGuard = 0;
int gSpeechReplayGuard = 0;
int gAllowReplicaDamageGuard = 0;
struct ScopedReplicaGuard {
	ScopedReplicaGuard() { ++gReplicaConstructGuard; }
	~ScopedReplicaGuard() { --gReplicaConstructGuard; }
};
struct ScopedSpeechReplayGuard {
	ScopedSpeechReplayGuard() { ++gSpeechReplayGuard; }
	~ScopedSpeechReplayGuard() { --gSpeechReplayGuard; }
};
struct ScopedAuthorizedReplicaDamageGuard {
	ScopedAuthorizedReplicaDamageGuard() { ++gAllowReplicaDamageGuard; }
	~ScopedAuthorizedReplicaDamageGuard() { --gAllowReplicaDamageGuard; }
};

std::unordered_map<uint16_t, CustodianVehicleState> gCustodianVehicles;
std::unordered_map<uint16_t, uint32_t> gLastReplicaDmgForwardMs;
uint8_t gLastSentLocalHp = 255;
uint8_t gLastSentLocalArmour = 255;
bool gLastSentLocalAlive = true;
bool gLastSentLocalInvuln = false;
uint32_t gLastLocalHealthSyncMs = 0;
// V3-5 Pure PlanWanted + 3s Peer Hold + CopHandover + Native CHeli Replication state:
uint8_t gLastAppliedWantedStars = 0;
uint8_t gOwnEarnedWantedStars = 0;
bool gLocalWantedBorrowed = false;
std::unordered_map<uint8_t, WantedPeerHold> gWantedPeerHolds;
WantedPeerHold gServerWantedHold{};
uint32_t gLastCopHandoverScanMs = 0;
uint32_t gLastNativeHeliBroadcastMs = 0;
std::array<bool, kMaxPoliceHeliSlots> gLocalNativeHeliWasActive{};
std::array<uint16_t, kMaxPoliceHeliSlots> gLocalNativeHeliSeqIds{ 1u, 1001u };
uint32_t gLastPassengerArrestMs = 0;
uint32_t gLastPassengerPullOutMs = 0;
uint8_t gLastLocalWbState = WBSTATE_PLAYING;

std::unordered_map<uint32_t, HostedAmbientEntity> gHostedByTempId;
std::unordered_map<uint16_t, uint32_t> gHostedNetToTempId;
std::unordered_map<int32, uint32_t> gHostedVehRefToTempId;
std::unordered_map<int32, uint32_t> gHostedPedRefToTempId;
uint32_t gNextAmbientTempId = 1;
std::vector<int32> gPendingClaimVehRefs;
std::vector<int32> gPendingClaimPedRefs;
std::vector<Vec3> gUnbuiltCarSpots;
std::vector<Vec3> gUnbuiltPedSpots;
uint32_t gLastDistributedStreamMs = 0;
uint32_t gSpeechWindowStartMs = 0;
uint32_t gSpeechSentThisWindow = 0;
uint32_t gLastHostBridgeMs = 0;
uint32_t gLastHostPromotedBridgeMs = 0;
uint16_t gOptimisticHijackVehId = kInvalidEntityId;
uint32_t gOptimisticHijackUntilMs = 0;
uint32_t gSeatGrantedAtMs = 0;
size_t gProcessedSeatEvents = 0;
uint32_t gLastAppliedEnvSeq = 0;
bool gTrafficLightPhaseSynced = false;
uint32_t gLastHostEnvSyncMs = 0;
uint32_t gLastLocalHitscanFireMs = 0;
uint32_t gLastLocalFlamethrowerFireMs = 0;
uint32_t gLastLocalFireScanMs = 0;
uint32_t gLastPropScanMs = 0;
std::unordered_set<int32> gReportedBrokenPropRefs;
std::vector<RecentCarExplosion> gRecentCarExplosions;

struct LocalTrackedProjectile {
	bool active = false;
	uint16_t clientSeq = 0;
	NetProjectileType type = NetProjectileType::Grenade;
	Vec3 lastPos{};
	Vec3 lastSentVel{};
	uint32_t lastSyncMs = 0;
};
constexpr size_t kMaxTrackedProjectileSlots = sizeof(gaProjectileInfo) / sizeof(gaProjectileInfo[0]);
std::array<LocalTrackedProjectile, kMaxTrackedProjectileSlots> gLocalTrackedProjectiles{};
std::array<bool, kMaxTrackedProjectileSlots> gRemoteOwnedProjectileSlot{};
std::unordered_map<uint16_t, int> gRemoteProjectileIdToSlot;
uint16_t gNextLocalProjectileSeq = 1;
std::unordered_map<int, uint32_t> gReportedLocalFireStartTimes;
std::array<int32, kMaxPoliceHeliSlots> gRemotePoliceHeliPoolRefs{ -1, -1 };
std::array<uint16_t, kMaxPoliceHeliSlots> gRemotePoliceHeliIds{};
std::array<bool, kMaxPoliceHeliSlots> gRemotePoliceHeliTailDetached{};
std::array<uint32_t, kMaxPoliceHeliSlots> gRemotePoliceHeliLastShoutMs{};
uint32_t gLastRemoteHeliSmokeMs = 0;
PoliceHeliController gHostPoliceHeliCtrl;
uint32_t gLastHostHeliBroadcastMs = 0;
uint32_t gHostPoliceRng = 0x9E3779B9u;

CHeli *GetRemotePoliceHeli(uint8_t slot)
{
	if(slot >= kMaxPoliceHeliSlots)
		return nil;
	const int32 ref = gRemotePoliceHeliPoolRefs[slot];
	if(ref < 0)
		return nil;
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(vPool == nil){
		gRemotePoliceHeliPoolRefs[slot] = -1;
		return nil;
	}
	CVehicle *v = vPool->GetAt(ref);
	if(v == nil || !v->IsHeli()){
		gRemotePoliceHeliPoolRefs[slot] = -1;
		return nil;
	}
	return static_cast<CHeli *>(v);
}

void DestroyRemotePoliceHeliSlot(uint8_t slot)
{
	if(slot >= kMaxPoliceHeliSlots)
		return;
	if(CHeli *h = GetRemotePoliceHeli(slot)){
		CWorld::Remove(h);
		delete h;
	}
	gRemotePoliceHeliPoolRefs[slot] = -1;
	gRemotePoliceHeliIds[slot] = 0u;
	gRemotePoliceHeliTailDetached[slot] = false;
	gRemotePoliceHeliLastShoutMs[slot] = 0u;
}
enum class PassengerTransitionPhase : uint8_t {
	None = 0,
	Entering = 1,
	Seated = 2,
	Exiting = 3,
	DraggedOut = 4
};

PassengerComfortFilter gPassengerComfort;
PassengerTransitionPhase gPassengerPhase = PassengerTransitionPhase::None;
bool gWasLocalPassenger = false;
bool gPassengerCollisionSuspended = false;
uint16_t gLocalPassengerVehId = kInvalidEntityId;
uint8_t gLocalPassengerSeat = 7;
int32 gSpPassengerVehRef = -1;      // Generation-checked vehicle ref for Singleplayer VR passenger mode
uint8_t gSpPassengerSeat = 7;       // 1..3 when riding as SP passenger, 7 = none
int32 gSpPassengerDoorVehRef = -1;  // Vehicle ref for post-exit door-close animation in SP
constexpr uint16_t kSpPassengerSentinelVehId = 0xFFFEu;
int32 gLocalPassengerAnimId = -1;
uint32 gLocalPassengerLastComfortFrame = 0xFFFFFFFFu;
uint32_t gPaxTransStartMs = 0;
CVector gPaxEnterStartLocal(0.0f, 0.0f, 0.0f);
float gPaxEnterPullOutSec = 0.0f;
bool gPaxEnterDidDragNpc = false;
uint16_t gPaxExitVehId = kInvalidEntityId;
uint8_t gPaxExitSeat = 1;
bool gPaxDragIsArrest = false;
int32 gPaxDragPullerRef = -1;
int32 gPaxDragPullerAnimId = -1;
float gPaxDragOpenDoorSec = 0.0f;
CVector gPaxDragPullerStartPos(0.0f, 0.0f, 0.0f);
int32 gPaxDragPostHoldPullerRef = -1;
uint32_t gPaxDragPostHoldUntilMs = 0;
uint32_t gLocalPassengerDoorOpenUntilMs = 0;
uint16_t gLocalPassengerDoorVehId = kInvalidEntityId;
uint8_t gLocalPassengerDoorSeat = 1;
uint32_t gLastButtonDriveByAmmo = 0xFFFFFFFFu;
uint32_t gLastButtonDriveByTimer = 0;
uint32_t gLastButtonDriveBySentMs = 0;

CVehicle *FindSyncedVehicleByNetId(uint16_t netVehId)
{
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(vPool == nil || netVehId == kInvalidEntityId)
		return nil;
	auto wIt = gWorldEntities.find(netVehId);
	if(wIt != gWorldEntities.end() && wIt->second.kind == NetEntityKind::Vehicle && wIt->second.poolRef >= 0)
		return vPool->GetAt(wIt->second.poolRef);
	auto hIt = gHostedNetToTempId.find(netVehId);
	if(hIt != gHostedNetToTempId.end()){
		auto tIt = gHostedByTempId.find(hIt->second);
		if(tIt != gHostedByTempId.end() && tIt->second.kind == NetEntityKind::Vehicle && tIt->second.poolRef >= 0)
			return vPool->GetAt(tIt->second.poolRef);
	}
	auto bIt = gBridgedHostNetToVehRef.find(netVehId);
	if(bIt != gBridgedHostNetToVehRef.end() && bIt->second >= 0)
		return vPool->GetAt(bIt->second);
	return nil;
}

bool VehicleSupportsRearPassengerSeats(CVehicle *veh)
{
	if(veh == nil || !veh->IsCar())
		return false;
	const CAutomobile *car = static_cast<const CAutomobile *>(veh);
	if(car->m_aCarNodes[CAR_DOOR_LR] == nil || car->m_aCarNodes[CAR_DOOR_RR] == nil)
		return false;
	return CVehicleModelInfo::GetMaximumNumberOfPassengersFromNumberOfDoors(veh->GetModelIndex()) >= 3;
}

uint8_t MaxTotalSeatsForVehicle(CVehicle *veh)
{
	if(veh == nil)
		return 1u;
	if(VehicleSupportsRearPassengerSeats(veh))
		return 4u;
	const int maxPax = CVehicleModelInfo::GetMaximumNumberOfPassengersFromNumberOfDoors(veh->GetModelIndex());
	return (maxPax >= 1) ? 2u : 1u;
}

void ResolveSeatDoorNodeAndDoor(CVehicle *veh, uint8_t seatIndex, int32 &outNode, eDoors &outDoor)
{
	outNode = CAR_DOOR_LF;
	outDoor = DOOR_FRONT_LEFT;
	if(veh == nil || !veh->IsCar())
		return;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	switch(DoorSideForSeat(seatIndex)){
	case VehicleDoorSide::DriverLeft:     outNode = CAR_DOOR_LF; outDoor = DOOR_FRONT_LEFT;  break;
	case VehicleDoorSide::PassengerRight: outNode = CAR_DOOR_RF; outDoor = DOOR_FRONT_RIGHT; break;
	case VehicleDoorSide::RearLeft:
		if(car->m_aCarNodes[CAR_DOOR_LR] != nil){ outNode = CAR_DOOR_LR; outDoor = DOOR_REAR_LEFT; }
		else{ outNode = CAR_DOOR_LF; outDoor = DOOR_FRONT_LEFT; }
		break;
	case VehicleDoorSide::RearRight:
		if(car->m_aCarNodes[CAR_DOOR_RR] != nil){ outNode = CAR_DOOR_RR; outDoor = DOOR_REAR_RIGHT; }
		else{ outNode = CAR_DOOR_RF; outDoor = DOOR_FRONT_RIGHT; }
		break;
	}
}

void OpenVehicleDoorForSeat(CVehicle *veh, uint8_t seatIndex, float openRatio)
{
	if(veh == nil || !veh->IsCar())
		return;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	int32 node = CAR_DOOR_LF;
	eDoors door = DOOR_FRONT_LEFT;
	ResolveSeatDoorNodeAndDoor(veh, seatIndex, node, door);
	if(car->m_aCarNodes[node] != nil)
		car->OpenDoor(node, door, openRatio);
}

void ReleaseDraggedOutPuller(int32 pullerRef);

void RestoreLocalPassengerPhysicsState()
{
	if(!gPassengerCollisionSuspended && gLocalPassengerAnimId < 0)
		return;
	if(CPlayerPed *lp = FindPlayerPed()){
		if(lp->EnteringCar())
			lp->QuitEnteringCar();
		lp->ClearObjective();
		lp->m_pVehicleAnim = nil;
		const bool pedDead = (lp->m_nPedState == PED_DEAD);
		const bool pedDeadOrBusted = lp->DyingOrDead() || lp->m_nPedState == PED_ARRESTED;
		lp->bUsesCollision = !pedDead;
		lp->bAffectedByGravity = true;
		if(!pedDeadOrBusted){
			lp->SetPedState(PED_IDLE);
			lp->SetMoveState(PEDMOVE_STILL);
			lp->RestoreHeadingRate();
		}
		lp->SetHeading(lp->m_fRotationCur);
		if(RpClump *clump = SafeGetClump(lp); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
			if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
				CAnimBlendLink *link = clumpData->link.next;
				while(link != nil){
					CAnimBlendLink *nextLink = link->next;
					CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
					if(assoc != nil && (assoc->animId == ANIM_STD_CAR_SIT ||
					                    assoc->animId == ANIM_STD_CAR_SIT_LO ||
					                    assoc->animId == ANIM_STD_CAR_SIT_P ||
					                    assoc->animId == ANIM_STD_CAR_SIT_P_LO ||
					                    assoc->animId == ANIM_STD_CAR_OPEN_DOOR_LHS ||
					                    assoc->animId == ANIM_STD_CAR_OPEN_DOOR_RHS ||
					                    assoc->animId == ANIM_STD_CAR_GET_IN_LHS ||
					                    assoc->animId == ANIM_STD_CAR_GET_IN_LO_LHS ||
					                    assoc->animId == ANIM_STD_CAR_GET_IN_RHS ||
					                    assoc->animId == ANIM_STD_CAR_GET_IN_LO_RHS ||
					                    assoc->animId == ANIM_STD_GETOUT_LHS ||
					                    assoc->animId == ANIM_STD_GETOUT_LO_LHS ||
					                    assoc->animId == ANIM_STD_GETOUT_RHS ||
					                    assoc->animId == ANIM_STD_GETOUT_LO_RHS ||
					                    assoc->animId == ANIM_STD_JACKEDCAR_LHS ||
					                    assoc->animId == ANIM_STD_JACKEDCAR_LO_LHS ||
					                    assoc->animId == ANIM_STD_JACKEDCAR_RHS ||
					                    assoc->animId == ANIM_STD_JACKEDCAR_LO_RHS)){
						delete assoc;
					}
					link = nextLink;
				}
			}
			// Never overwrite an active PED_DIE / PED_DEAD / PED_ARRESTED animation with IDLE,
			// otherwise FinishDieAnimCB is cancelled and WASTED/hospital respawn can stall.
			if(!pedDeadOrBusted){
				CAnimManager::BlendAnimation(clump, lp->m_animGroup, ANIM_STD_IDLE, 100.0f);
				RpAnimBlendClumpUpdateAnimations(clump, 0.001f);
			}
		}
		lp->GetMatrix().UpdateRW();
		lp->UpdateRwFrame();
	}
	gPassengerCollisionSuspended = false;
	gLocalPassengerAnimId = -1;
	gLocalPassengerLastComfortFrame = 0xFFFFFFFFu;
}
constexpr size_t kMaxVoiceSpeakerSlots = 32u;

struct VoiceSpeakerSlot {
	// Lock-free SPSC decoded frame inbox (main thread pushes, RT audio callback pops).
	VoiceSpscFrameQueue<16u> inbox;
	std::atomic<uint32_t> resetEpoch{0u};
	std::atomic<float> headX{0.0f};
	std::atomic<float> headY{0.0f};
	std::atomic<float> headZ{0.0f};
	std::atomic<float> gainMultiplier{0.0f};
	std::atomic<uint8_t> mode{static_cast<uint8_t>(VoiceChannelMode::Proximity3D)};
	std::atomic<bool> active{false};
	std::atomic<bool> sameVehicle{false};
	std::atomic<bool> muted{false};
	std::atomic<uint32_t> lastVoiceActiveMs{0u};

	// Audio-thread-exclusive DSP & jitter state (never touched by main thread).
	SpeakerSpatialStream stream;
	std::array<float, SpeakerSpatialStream::kFrame48kSamples * 2u> residual{};
	size_t residualRead = 0;
	size_t residualAvail = 0;
	uint32_t seenResetEpoch = 0u;
};

std::array<VoiceSpeakerSlot, kMaxVoiceSpeakerSlots> gVoiceSlots;
std::atomic<uint32_t> gVoiceListenerSeq{0u};
Vec3 gVoiceListenerPos{};
Vec3 gVoiceListenerRight{ 1.0f, 0.0f, 0.0f };
Vec3 gVoiceListenerForward{ 0.0f, 1.0f, 0.0f };
Vec3 gVoiceListenerUp{ 0.0f, 0.0f, 1.0f };
std::atomic<bool> gVoiceListenerValid{false};
std::atomic<float> gFarEndVoiceRms{0.0f};
VoiceCaptureDsp gLocalVoiceDsp;
VoiceActivityDetector gLocalVoiceVad;
uint16_t gLocalVoiceSeq = 0;
uint32_t gLastMicRetryMs = 0;
bool gVoiceMixRegistered = false;

uint32_t gLastLanBeaconBroadcastMs = 0;

// Hidden temporary singleplayer auto-save (never visible in slots 1..8, deleted on startup/exit).
bool gHasTempSinglePlayerSave = false;
bool gCleanedStartupTempSave = false;
bool gInWorldTransition = false;

// User-triggered Quick-Snapshot Save/Restore (separate file from user slots 1..8 and MP temp save).
bool gHasQuickSnapshot = false;
bool gProbedQuickSnapshot = false;
std::string gQuickSnapshotLabel;

// Offline Singleplayer 3D Tactical Ping, Enhanced Prop VFX, and Vehicle Auto-Unflip state.
bool gSpPingActive = false;
Vec3 gSpPingPos{};
int32 gSpPingBlip = 0;
const CPlayerPed *gSpPingOwnerPed = nil;
std::unordered_set<int32> gSpPropVfxRefs;
uint32_t gSpLastPropVfxScanMs = 0u;
uint32_t gSpCarFlippedSinceMs = 0u;
uint32_t gSpLastManualUnflipMs = 0u;

// Graceful server-disconnect / 15 s timeout 3-2-1 countdown back to temporary singleplayer save.
bool gDisconnectCountdownActive = false;
uint32_t gDisconnectCountdownStartMs = 0;
int gDisconnectCountdownLastSec = 0;

void MixMultiplayerVoice48k(int32_t *stereoMix48k, int32_t numFrames)
{
	if(stereoMix48k == nullptr || numFrames <= 0)
		return;
	if(!gVoiceListenerValid.load(std::memory_order_acquire)){
		gFarEndVoiceRms.store(0.0f, std::memory_order_relaxed);
		return;
	}

	// Lock-free seqlock snapshot of listener pose (zero mutexes on real-time audio thread).
	static Vec3 cachedPos{};
	static Vec3 cachedRight{ 1.0f, 0.0f, 0.0f };
	static Vec3 cachedFwd{ 0.0f, 1.0f, 0.0f };
	static Vec3 cachedUp{ 0.0f, 0.0f, 1.0f };
	const uint32_t seq0 = gVoiceListenerSeq.load(std::memory_order_acquire);
	if((seq0 & 1u) == 0u){
		const Vec3 p = gVoiceListenerPos;
		const Vec3 r = gVoiceListenerRight;
		const Vec3 f = gVoiceListenerForward;
		const Vec3 u = gVoiceListenerUp;
		if(gVoiceListenerSeq.load(std::memory_order_acquire) == seq0){
			cachedPos = p; cachedRight = r; cachedFwd = f; cachedUp = u;
		}
	}

	constexpr float kVoiceScale = 28000.0f;
	double farEndSumSq = 0.0;
	for(auto &sp : gVoiceSlots){
		const uint32_t ep = sp.resetEpoch.load(std::memory_order_acquire);
		if(ep != sp.seenResetEpoch){
			sp.seenResetEpoch = ep;
			sp.stream.Reset();
			sp.residualRead = 0;
			sp.residualAvail = 0;
			VoiceSpscFrameQueue<16u>::Frame drop{};
			while(sp.inbox.Pop(drop)) {}
		}
		if(!sp.active.load(std::memory_order_acquire))
			continue;
		VoiceSpscFrameQueue<16u>::Frame qf{};
		while(sp.inbox.Pop(qf))
			sp.stream.PushDecodedPacket(qf.seq, qf.mode, qf.pcm);

		const VoiceChannelMode mode = static_cast<VoiceChannelMode>(sp.mode.load(std::memory_order_relaxed));
		const bool muted = sp.muted.load(std::memory_order_relaxed);
		const float gainMul = sp.gainMultiplier.load(std::memory_order_relaxed);
		if(mode == VoiceChannelMode::Off || muted || gainMul <= 0.001f)
			continue;
		const Vec3 headPos{
			sp.headX.load(std::memory_order_relaxed),
			sp.headY.load(std::memory_order_relaxed),
			sp.headZ.load(std::memory_order_relaxed)
		};
		const Vec3 effSpeakerPos = sp.sameVehicle.load(std::memory_order_relaxed)
			? Vec3{
				cachedPos.x + cachedRight.x * 0.35f,
				cachedPos.y + cachedRight.y * 0.35f,
				cachedPos.z + cachedRight.z * 0.35f
			}
			: headPos;

		int32_t outPos = 0;
		while(outPos < numFrames){
			if(sp.residualRead >= sp.residualAvail){
				sp.residual.fill(0.0f);
				sp.residualRead = 0;
				const bool mixed = sp.stream.Mix20ms48kStereo(
					cachedPos, cachedRight, cachedFwd, cachedUp,
					effSpeakerPos, mode, sp.residual.data(), gainMul);
				if(!mixed){
					sp.residualAvail = 0;
					break;
				}
				sp.residualAvail = SpeakerSpatialStream::kFrame48kSamples;
			}
			const int32_t take = std::min<int32_t>(
				numFrames - outPos,
				static_cast<int32_t>(sp.residualAvail - sp.residualRead));
			for(int32_t i = 0; i < take; ++i){
				const size_t srcIdx = (sp.residualRead + static_cast<size_t>(i)) * 2u;
				const int32_t dstIdx = (outPos + i) * 2;
				const float ls = sp.residual[srcIdx] * kVoiceScale;
				const float rs = sp.residual[srcIdx + 1] * kVoiceScale;
				stereoMix48k[dstIdx]     += static_cast<int32_t>(ls);
				stereoMix48k[dstIdx + 1] += static_cast<int32_t>(rs);
				const float mono = 0.5f * (ls + rs);
				farEndSumSq += double(mono) * double(mono);
			}
			sp.residualRead += static_cast<size_t>(take);
			outPos += take;
		}
	}
	const float blockRms = static_cast<float>(std::sqrt(farEndSumSq / double(numFrames)));
	const float prevRms = gFarEndVoiceRms.load(std::memory_order_relaxed);
	const float smoothRms = (blockRms > prevRms) ? (prevRms * 0.5f + blockRms * 0.5f) : (prevRms * 0.88f + blockRms * 0.12f);
	gFarEndVoiceRms.store(smoothRms, std::memory_order_relaxed);
}

std::string GetTempSinglePlayerSavePath()
{
	std::string path;
	if(DefaultPCSaveFileName[0] != '\0'){
		path = std::string(DefaultPCSaveFileName) + "_mp_resume.tmp";
	}else{
		const char *root = platform::storageRoot();
		if(root != nullptr && root[0] != '\0')
			path = std::string(root) + "/GTA3sf_mp_resume.tmp";
		else
			path = "GTA3sf_mp_resume.tmp";
	}
	for(char &c : path){
		if(c == '\\')
			c = '/';
	}
	return path;
}

std::string GetQuickSnapshotSavePath()
{
	std::string path;
	if(DefaultPCSaveFileName[0] != '\0'){
		path = std::string(DefaultPCSaveFileName) + "_quick_snap.tmp";
	}else{
		const char *root = platform::storageRoot();
		if(root != nullptr && root[0] != '\0')
			path = std::string(root) + "/GTA3sf_quick_snap.tmp";
		else
			path = "GTA3sf_quick_snap.tmp";
	}
	for(char &c : path){
		if(c == '\\')
			c = '/';
	}
	return path;
}

void DeleteTempSinglePlayerSave()
{
	const std::string path = GetTempSinglePlayerSavePath();
	if(!path.empty())
		std::remove(path.c_str());
	gHasTempSinglePlayerSave = false;
}

// Validates a standalone save file directly by path (unlike CheckDataNotCorrupt(slot, ...),
// which ignores the caller's path and always checks GTA3sf<slot+1>.b!).
bool VerifyTempSaveFile(const std::string &path)
{
	if(path.empty() || path.size() >= sizeof(LoadFileName))
		return false;
	CFileMgr::SetDir("");
	const int file = CFileMgr::OpenFile(path.c_str(), "rb");
	if(file == 0)
		return false;

	constexpr uint32 kExpectedSaveBytes = LCVR_UPSTATE_LIMIT(806916u, 201729u);
	constexpr uint32 kMaxBlockBytes = LCVR_UPSTATE_LIMIT(220000u, 55000u);
	const uint32 expectedPayloadBytes = static_cast<uint32>(align4bytes(static_cast<int32>(kExpectedSaveBytes - sizeof(uint32))));
	std::vector<uint8_t> blockBuf(kMaxBlockBytes);
	int32 blocknum = 0;
	eLevelName level = LEVEL_GENERIC;
	int32 computedSum = 0;
	uint32 bytesProcessed = 0;
	bool ok = true;

	while(kExpectedSaveBytes - sizeof(uint32) > bytesProcessed && blocknum < 40){
		int32 blocksize = 0;
		if(CFileMgr::Read(file, reinterpret_cast<char *>(&blocksize), sizeof(blocksize)) != sizeof(blocksize) ||
		   CFileMgr::GetErrorReadWrite(file)){
			ok = false;
			break;
		}
		const int32 alignedSize = align4bytes(blocksize);
		if(blocksize <= 0 || static_cast<uint32>(alignedSize) > blockBuf.size() ||
		   static_cast<uint32>(alignedSize) > expectedPayloadBytes - bytesProcessed){
			ok = false;
			break;
		}
		if(CFileMgr::Read(file, reinterpret_cast<char *>(blockBuf.data()), static_cast<size_t>(alignedSize)) != static_cast<size_t>(alignedSize) ||
		   CFileMgr::GetErrorReadWrite(file)){
			ok = false;
			break;
		}
		const uint8 *bsBytes = reinterpret_cast<const uint8 *>(&blocksize);
		computedSum += bsBytes[0] + bsBytes[1] + bsBytes[2] + bsBytes[3];
		for(int32 i = 0; i < alignedSize; ++i){
			computedSum += blockBuf[static_cast<size_t>(i)];
			++bytesProcessed;
		}
		if(blocknum == 0 && alignedSize >= 8)
			std::memcpy(&level, blockBuf.data() + 4, sizeof(level));
		// Block 1 is PedPool (uint32 innerSize + int32 numPeds + ...). Reject saves with
		// 0 peds (missing CPlayerPed), which would otherwise leave CWorld::Players[0].m_pPed
		// null during GenericLoad() -> CTheScripts::Process() and crash on the first player opcode.
		if(blocknum == 1){
			if(alignedSize < 8){
				ok = false;
				break;
			}
			int32 numPeds = 0;
			std::memcpy(&numPeds, blockBuf.data() + 4, sizeof(numPeds));
			if(numPeds <= 0){
				ok = false;
				break;
			}
		}
		++blocknum;
	}

	int32 fileCheckSum = 0;
	if(ok && bytesProcessed == expectedPayloadBytes &&
	   CFileMgr::Read(file, reinterpret_cast<char *>(&fileCheckSum), sizeof(fileCheckSum)) == sizeof(fileCheckSum) &&
	   !CFileMgr::GetErrorReadWrite(file)){
		ok = (computedSum == fileCheckSum);
	}else{
		ok = false;
	}
	const bool closedOk = (CFileMgr::CloseFile(file) == 0);
	if(ok && closedOk){
		m_LevelToLoad = level;
		return true;
	}
	return false;
}

bool SaveSinglePlayerTempSnapshot()
{
	const bool busyScriptOrCutscene =
		CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
		CCutsceneMgr::HasLoaded() || CGame::playingIntro ||
		CTheScripts::IsPlayerOnAMission();
	if(FindPlayerPed() == nil || FrontEndMenuManager.m_bGameNotLoaded || busyScriptOrCutscene){
		std::fprintf(stderr, "[NetSession] Temp SP save skipped (ped=%d notLoaded=%d cutscene=%d mission=%d intro=%d)\n",
			FindPlayerPed() != nil ? 1 : 0, FrontEndMenuManager.m_bGameNotLoaded ? 1 : 0,
			(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded()) ? 1 : 0,
			CTheScripts::IsPlayerOnAMission() ? 1 : 0, CGame::playingIntro ? 1 : 0);
		return false;
	}
	const std::string path = GetTempSinglePlayerSavePath();
	if(path.empty() || path.size() >= sizeof(LoadFileName))
		return false;
	CFileMgr::SetDir("");
	const int file = CFileMgr::OpenFile(path.c_str(), "wb");
	if(file == 0){
		std::fprintf(stderr, "[NetSession] Temp SP save open failed: %s\n", path.c_str());
		return false;
	}
	// Save exact as-is singleplayer state (including exact heading/vehicle via QuickSave pose trailer)
	// without DoGameSpecificStuffBeforeSave()'s 6-hour clock skip.
	CGame::TidyUpMemory(true, false);
#ifdef MISSION_REPLAY
	const int8 prevQuickSave = IsQuickSave;
	IsQuickSave = SAVE_TYPE_QUICKSAVE;
#endif
	const bool ok = GenericSave(file);
#ifdef MISSION_REPLAY
	IsQuickSave = prevQuickSave;
#endif
	const bool closedOk = (CFileMgr::CloseFile(file) == 0);
	const bool valid = ok && closedOk && VerifyTempSaveFile(path);
	std::fprintf(stderr, "[NetSession] Temp SP save: %s ok=%d closed=%d valid=%d\n",
		path.c_str(), ok ? 1 : 0, closedOk ? 1 : 0, valid ? 1 : 0);
	if(valid){
		gCleanedStartupTempSave = true;
		gHasTempSinglePlayerSave = true;
		return true;
	}
	std::remove(path.c_str());
	gHasTempSinglePlayerSave = false;
	return false;
}

void PushNetPager(const std::string &msg);

std::string gDisconnectBannerPrefix = "Disconnected from server";
uint32_t gLastLocalWaterCannonMs = 0;

// GTA III's CMessages::AddMessage*, AddBigMessage*, and CPager::AddMessage store raw wchar*
// pointers without copying the string. Use persistent static ring buffers so synced subtitles,
// big titles, HUD banners, and pager messages never dangle into overwritten stack memory!
static wchar gNetSubtitleRing[4][256]{};
static size_t gNetSubtitleRingIdx = 0;

static wchar *AllocPersistentSubtitleWchar(const std::string &ascii)
{
	wchar *dst = gNetSubtitleRing[gNetSubtitleRingIdx++ & 3u];
	const std::string clipped = ascii.substr(0, 250u);
	AsciiToUnicode(clipped.c_str(), dst);
	return dst;
}

static bool IsNetSyntheticSubtitlePtr(const wchar *p)
{
	if(p == nil)
		return false;
	const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
	const uintptr_t base = reinterpret_cast<uintptr_t>(&gNetSubtitleRing[0][0]);
	const uintptr_t end = base + sizeof(gNetSubtitleRing);
	return addr >= base && addr < end;
}

static wchar *AllocPersistentBigTitleWchar(const std::string &ascii)
{
	static wchar sRing[4][128]{};
	static size_t sIdx = 0;
	wchar *dst = sRing[sIdx++ & 3u];
	const std::string clipped = ascii.substr(0, 120u);
	AsciiToUnicode(clipped.c_str(), dst);
	return dst;
}

static wchar *AllocPersistentPagerWchar(const std::string &ascii)
{
	static wchar sRing[4][256]{};
	static size_t sIdx = 0;
	wchar *dst = sRing[sIdx++ & 3u];
	const std::string clipped = ascii.substr(0, 250u);
	AsciiToUnicode(clipped.c_str(), dst);
	return dst;
}

void ShowDisconnectCountdownBanner(int secLeft)
{
	char msg[160];
	const char *prefix = gDisconnectBannerPrefix.empty()
		? "Disconnected from server"
		: gDisconnectBannerPrefix.c_str();
	const char *dest = gEnteredMpFromMainMenu ? "main menu" : "singleplayer";
	std::snprintf(msg, sizeof(msg),
		"%s, returning to %s in %d", prefix, dest, secLeft);
	PushNetPager(msg);
	CMessages::AddMessageJumpQ(AllocPersistentSubtitleWchar(msg), 1100, 0);
	if(DMAudio.IsAudioInitialised())
		DMAudio.PlayFrontEndSound(SOUND_CLOCK_TICK, 0);
}
int32 gObjectiveRadarBlip = 0;
std::vector<int32> gExtraObjectiveBlips;
Vec3 gLastObjectiveBlipPos{};
bool gHasObjectiveBlipPos = false;
uint32_t gLastMultiBlipRefreshMs = 0;
std::unordered_map<uint8_t, uint32_t> gLastDirectPvpClaimMs;
int32 gPingRadarBlip = 0;
uint32_t gPingBlipExpireMs = 0;
uint16_t gLastNotifiedObjectiveRound = 0;
bool gLastNotifiedObjectiveEnded = false;
MatchPhase gLastNotifiedMatchPhase = MatchPhase::FreeRoam;
uint16_t gLastNotifiedMatchRound = 0;
uint16_t gCrewCarSpawnedForRound = 0;
bool gPendingCountdownRoundSpawn = false;
bool gGangHostilitySuppressed = false;
uint32_t gLastGangNeutralizeMs = 0;
uint16_t gLastMatchCountdownSec = 0;
uint16_t gLastActiveMatchRemSec = 0xFFFFu;
uint32_t gLocalSpawnProtectedUntilMs = 0;
bool gLocalSpawnShieldApplied = false;
float gLocalSpawnShieldFloorHp = 100.0f;
uint8_t gLastShieldHudSec = 0;
uint32_t gRaceFlippedSinceMs = 0;
uint32_t gLastRaceManualResetMs = 0;
uint32_t gLastHudStripRefreshMs = 0;
uint16_t gLastRatWarnThreshold = 0;
uint32_t gLastCarrierNoDriveBannerMs = 0;
bool gArenaPickupsLoadedForSession = false;
bool gStarterLoadoutApplied = false;
std::chrono::steady_clock::time_point gSessionStart;
uint32_t gLastRigSendMs = 0;
uint32_t gLastAmbientSendMs = 0;
uint32_t gLastDriverVehSendMs = 0;
uint32_t gLastVehRamSendMs = 0;
uint16_t gLocalRigSeq = 0;
size_t gProcessedDamageEvents = 0;
uint8_t gLastReportedWantedStars = 0;
uint16_t gLastNotifiedWave = 0;
bool gLastNotifiedIntermission = false;
bool gLastNotifiedWaveWiped = false;
bool gInitialArenaSpawnDone = false;
bool gModeRoleIntroShown = false;
std::array<CtfFlagStatus, 2> gPrevCtfFlagStatus{ CtfFlagStatus::AtBase, CtfFlagStatus::AtBase };
std::array<uint8_t, 2> gPrevCtfCaptures{ 0, 0 };
std::array<uint8_t, ObjectiveStateSnapshot::kDomZoneCount> gPrevDomOwner{ 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu };
uint8_t gPrevDomLockdownTeam = kInvalidPlayerId;
uint16_t gPrevDomLockdownSec = 0;
uint32_t gLastDomProgressBannerMs = 0;
uint32_t gLastPersistentHudHintMs = 0;
uint32_t gWaveDeathRespawnAtMs = 0;
std::array<int32, 8> gArenaPickupObjRefs{ -1, -1, -1, -1, -1, -1, -1, -1 };
std::array<int32, 8> gObjectivePropObjRefs{ -1, -1, -1, -1, -1, -1, -1, -1 };
std::array<Vec3, 8> gObjectivePropLastPos{};
std::array<int32, 8> gObjectivePropLastModel{ -1, -1, -1, -1, -1, -1, -1, -1 };
Vec3 gPrevStashZonePos{};
bool gHasPrevStashZonePos = false;
uint8_t gPrevLocalRaceLap = 0;
uint8_t gPrevLocalRaceCp = 0;
bool gHasPrevLocalRaceProgress = false;
bool gStealthAtmosphereApplied = false;
MatchWaitReason gLastNotifiedWaitReason = MatchWaitReason::None;
uint8_t gLastNotifiedWaitCount = 0;
int32 gPendingCrewPassengerModel = 0;
uint8_t gPendingCrewPassengerSeat = 7;
uint32_t gPendingCrewPassengerUntilMs = 0;
uint32_t gLastCrewSeatReqMs = 0;
int32 gLastSpawnedCrewVehRef = -1;
uint32_t gRaceWreckRespawnAtMs = 0;
bool gPrevCaptainAlive = true;
bool gPrevBossIntelStale = false;
int32 gLastObjectiveBlipColor = -1;
uint32_t gLastBoundaryTeleportMs = 0;
bool gLastPrunedPolicyValid = false;
TrafficDensityMode gLastPrunedTraffic = TrafficDensityMode::Off;
WantedPolicy gLastPrunedWanted = WantedPolicy::Disabled;
ArenaMapId gLastPrunedArena = ArenaMapId::LibertyCity;
HostTier gLastPrunedTier = HostTier::DesktopPcvr;
uint8_t gLastPrunedPlayerCount = 0;
bool gSavedSinglePlayerWantedCapValid = false;
int32 gSavedSinglePlayerWantedCap = 6;
bool gDisallowedCheatsResetDone = false;

uint32_t MonotonicClockMs()
{
	static const auto kProcessStart = std::chrono::steady_clock::now();
	const auto now = std::chrono::steady_clock::now();
	return static_cast<uint32_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(now - kProcessStart).count());
}

uint32_t SessionClockMs()
{
	if(gRole == SessionRole::Offline)
		return MonotonicClockMs();
	const auto now = std::chrono::steady_clock::now();
	return static_cast<uint32_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(now - gSessionStart).count());
}

void PushNetPager(const std::string &msg)
{
	QuestPagerInbox::Instance().Push(
		msg,
		static_cast<int>(CClock::ms_nGameClockHours),
		static_cast<int>(CClock::ms_nGameClockMinutes));
}

HostTier LocalHostTier()
{
#ifdef __ANDROID__
	return HostTier::StandaloneHeadset;
#else
	return HostTier::DesktopPcvr;
#endif
}

GameModeId ResolveEffectiveSelectedMode(GameModeId baseMode)
{
	if(gSelectedStealthRuleset){
		if(baseMode == GameModeId::FenTy0_Deathmatch)
			return GameModeId::FenTy1_DeathmatchStealth;
		if(baseMode == GameModeId::FenTy2_TeamDeathmatch)
			return GameModeId::FenTy3_TeamDeathmatchStealth;
	}
	return baseMode;
}

SessionManifest BuildLocalManifest(GameModeId mode, ArenaMapId arena)
{
	mode = ResolveEffectiveSelectedMode(mode);
	SessionManifest m{};
	m.protocolVersion = kProtocolVersion;
	m.engine = QuestUpstate::Active() ? EngineVariant::Upstate : EngineVariant::Classic;
	m.weapons = WeaponTableVariant::StockGta3;
	m.assetPack = ModelSets::IsModernActive()
		? AssetPackVariant::OriginalXboxSkinned
		: AssetPackVariant::PcClassicRigid;
	m.handlingHash = 0x47544133u;
	m.allowedScriptManifestHash = 0;
	m.traffic = (mode == GameModeId::FreeRoamNoTraffic) ? TrafficDensityMode::Off : gSelectedTraffic;
	m.wanted = (mode == GameModeId::WaveSurvival) ? WantedPolicy::Disabled : gSelectedWanted;
	m.maxWantedStars = std::clamp<uint8_t>(gSelectedMaxWantedStars, 1u, 6u);
	m.allowCheats = gSelectedCheatsAllowed;
	m.unlockAllIslands = gSelectedUnlockAllIslands;
	m.friendlyFire = gSelectedFriendlyFire;
	m.requireStrictEvenTeams = gSelectedRequireStrictEvenTeams;
	m.minPlayersToStart = std::clamp<uint8_t>(gSelectedMinPlayers, 1u, 32u);
	m.matchTargetRounds = std::clamp<uint8_t>(gSelectedTargetRounds, 1u, 20u);
	m.matchKillLimit = static_cast<uint16_t>(std::clamp<uint16_t>(gSelectedKillLimit, 5u, 100u));
	m.matchTimeLimitSec = static_cast<uint16_t>(std::clamp<uint16_t>(gSelectedTimeLimitMin, 1u, 30u) * 60u);
	m.objectiveTargetValue = gSelectedObjectiveTarget;
	m.raceVehicleClass = gSelectedRaceVehicleClass;
	m.locomotion = IsPvpCombatMode(mode)
		? LocomotionPolicy::PvpCooldownDash
		: LocomotionPolicy::UnrestrictedDash;
	m.hostTier = LocalHostTier();
	m.mode = mode;
	m.arena = (mode == GameModeId::StoryCoop) ? ArenaMapId::LibertyCity : arena;
	const uint8_t modeCap = MaxPlayersForMode(mode, m.hostTier);
	m.maxPlayers = std::clamp<uint8_t>(gSelectedMaxPlayers, 2u, std::max<uint8_t>(2u, modeCap));
	m.coopDifficulty = gSelectedCoopDifficulty;
	m.coopSharedLives = std::clamp<uint8_t>(gSelectedCoopSharedLives, 0u, 10u);
	m.coopCampaignId = gActiveCoopCampaignId;
	if(mode == GameModeId::StoryCoop)
		m.unlockAllIslands = false;
	return m;
}

Quat MatrixToQuat(const CMatrix &m)
{
	const CVector &r = m.GetRight();
	const CVector &f = m.GetForward();
	const CVector &u = m.GetUp();
	const float trace = r.x + f.y + u.z;
	Quat q{};
	if(trace > 0.0f){
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		q.w = 0.25f * s;
		q.x = (f.z - u.y) / s;
		q.y = (u.x - r.z) / s;
		q.z = (r.y - f.x) / s;
	}else if(r.x > f.y && r.x > u.z){
		const float s = std::sqrt(1.0f + r.x - f.y - u.z) * 2.0f;
		q.w = (f.z - u.y) / s;
		q.x = 0.25f * s;
		q.y = (f.x + r.y) / s;
		q.z = (u.x + r.z) / s;
	}else if(f.y > u.z){
		const float s = std::sqrt(1.0f + f.y - r.x - u.z) * 2.0f;
		q.w = (u.x - r.z) / s;
		q.x = (f.x + r.y) / s;
		q.y = 0.25f * s;
		q.z = (u.y + f.z) / s;
	}else{
		const float s = std::sqrt(1.0f + u.z - r.x - f.y) * 2.0f;
		q.w = (r.y - f.x) / s;
		q.x = (u.x + r.z) / s;
		q.y = (u.y + f.z) / s;
		q.z = 0.25f * s;
	}
	return NormalizeQuat(q);
}

Quat InverseYawQuat(float yawRad)
{
	const float half = -yawRad * 0.5f;
	return { 0.0f, 0.0f, std::sin(half), std::cos(half) };
}

Vec3 WorldToBodyLocal(const CVector &worldPos, const CVector &rootPos, float bodyYawRad)
{
	const float dx = worldPos.x - rootPos.x;
	const float dy = worldPos.y - rootPos.y;
	const float dz = worldPos.z - rootPos.z;
	const float c = std::cos(-bodyYawRad);
	const float s = std::sin(-bodyYawRad);
	return { dx * c - dy * s, dx * s + dy * c, dz };
}

NetVrRigSnapshot SampleLocalPlayerRig()
{
	NetVrRigSnapshot snap{};
	snap.tickSeq = gLocalRigSeq++;
	CPlayerPed *player = FindPlayerPed();
	if(player == nil)
		return snap;

	const CVector pos = player->GetPosition();
	const CVector vel = player->GetMoveSpeed();
	const float yaw = player->m_fRotationCur;

	const bool localDead = player->DyingOrDead() || player->m_fHealth <= 0.0f;
	snap.rootPos = { pos.x, pos.y, pos.z };
	snap.velocity = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
	snap.bodyYawRad = yaw;
	snap.crouchFraction = player->bIsDucking ? 1.0f : 0.0f;
	snap.postureFlags = localDead ? 0u : VR_POSTURE_ALIVE;
	if(!player->bIsInTheAir) snap.postureFlags |= VR_POSTURE_GROUNDED;
	if(player->m_nMoveState == PEDMOVE_SPRINT) snap.postureFlags |= VR_POSTURE_SPRINTING;
	if(OculusVR::IsTrackedWeaponLaserEnabled()) snap.postureFlags |= VR_POSTURE_LASER_ON;
	if(OculusVR::IsTrackedScopeActive()) snap.postureFlags |= VR_POSTURE_SCOPE_AIM;

	// Report authoritative full-body override state (Knockdown / GetUp / Dead / EnteringCar / ExitingCar / Carjacking)
	// so remote viewers suspend upper-body VrBodyIK and animate the entire body + car door smoothly.
	const bool onTrain = (player->m_pMyVehicle != nil && player->m_pMyVehicle->IsTrain()) &&
		(player->bInVehicle || player->m_nPedState == PED_ENTER_TRAIN || player->m_nPedState == PED_EXIT_TRAIN);
	NetPlayerBodyAnimMode bodyMode = NetPlayerBodyAnimMode::NormalVrIk;
	if(localDead){
		bodyMode = NetPlayerBodyAnimMode::Dead;
	}else if(onTrain){
		bodyMode = (player->m_nPedState == PED_EXIT_TRAIN)
			? NetPlayerBodyAnimMode::ExitingCar
			: NetPlayerBodyAnimMode::EnteringCar;
	}else if(gPassengerPhase == PassengerTransitionPhase::DraggedOut){
		bodyMode = NetPlayerBodyAnimMode::Carjacking;
	}else if(gPassengerPhase == PassengerTransitionPhase::Exiting){
		bodyMode = NetPlayerBodyAnimMode::ExitingCar;
	}else if(gPassengerPhase == PassengerTransitionPhase::Entering){
		bodyMode = NetPlayerBodyAnimMode::EnteringCar;
	}else if(player->m_nPedState == PED_EXIT_CAR){
		bodyMode = NetPlayerBodyAnimMode::ExitingCar;
	}else if(player->m_nPedState == PED_CARJACK || player->m_nPedState == PED_DRAG_FROM_CAR){
		bodyMode = NetPlayerBodyAnimMode::Carjacking;
	}else if(!player->bInVehicle && (player->m_nPedState == PED_ENTER_CAR || player->m_nPedState == PED_OPEN_DOOR || player->EnteringCar())){
		bodyMode = NetPlayerBodyAnimMode::EnteringCar;
	}else if(!player->bInVehicle){
		if(player->m_nPedState == PED_FALL){
			bodyMode = NetPlayerBodyAnimMode::Knockdown;
		}else if(player->m_nPedState == PED_GETUP){
			bodyMode = NetPlayerBodyAnimMode::GetUp;
		}else if(RpClump *clump = SafeGetClump(player); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
			if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIGHIMPACT_FRONT) != nil ||
			   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIT_FLOOR) != nil ||
			   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_FALL_COLLAPSE) != nil ||
			   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_FALL_GLIDE) != nil){
				bodyMode = NetPlayerBodyAnimMode::Knockdown;
			}else if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP_FRONT) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP_LEFT) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP_RIGHT) != nil){
				bodyMode = NetPlayerBodyAnimMode::GetUp;
			}else if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GETOUT_LHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GETOUT_LO_LHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GETOUT_RHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GETOUT_LO_RHS) != nil){
				bodyMode = NetPlayerBodyAnimMode::ExitingCar;
			}else if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_PULL_OUT_PED_LHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_PULL_OUT_PED_LO_LHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_PULL_OUT_PED_RHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_PULL_OUT_PED_LO_RHS) != nil){
				bodyMode = NetPlayerBodyAnimMode::Carjacking;
			}else if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_GET_IN_LHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_GET_IN_LO_LHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_OPEN_DOOR_LHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_GET_IN_RHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_GET_IN_LO_RHS) != nil ||
			         RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_OPEN_DOOR_RHS) != nil){
				bodyMode = NetPlayerBodyAnimMode::EnteringCar;
			}
		}
	}
	snap.weaponAimMode = static_cast<uint8_t>(bodyMode);
	anim_sync::CapturePrimaryPlayerBodyAnim(player, snap.bodyAnim);
	if(onTrain && !localDead){
		const uint8_t desiredTrainAnim = (player->m_nPedState == PED_EXIT_TRAIN)
			? static_cast<uint8_t>(ANIM_STD_TRAIN_GETOUT)
			: static_cast<uint8_t>(ANIM_STD_TRAIN_GETIN);
		if(!snap.bodyAnim.Valid() || snap.bodyAnim.animId != desiredTrainAnim){
			snap.bodyAnim.animId = desiredTrainAnim;
			snap.bodyAnim.normTime = (player->bInVehicle && player->m_nPedState != PED_EXIT_TRAIN) ? 1.0f : 0.0f;
			snap.bodyAnim.blendWeight = 1.0f;
			snap.bodyAnim.speed = 1.0f;
			snap.bodyAnim.flags = (player->bInVehicle && player->m_nPedState != PED_EXIT_TRAIN) ? 0u : PED_ANIM_FLAG_RUNNING;
		}
	}
	anim_sync::CaptureLocomotionLegs(player, snap.locoWeight, snap.locoPhase);
	{
		const uint8_t localStars = (player->m_pWanted != nil)
			? static_cast<uint8_t>(std::clamp<int>(player->m_pWanted->GetWantedLevel(), 0, 6))
			: 0u;
		const bool localInvuln = gLocalSpawnShieldApplied
			? !player->m_bCanBeDamaged
			: (!player->m_bCanBeDamaged ||
			   (player->bBulletProof && player->bFireProof && player->bExplosionProof && player->bCollisionProof));
		snap.SetWantedAndFlags(localStars, gLocalWantedBorrowed, localInvuln);
	}
	// When driving in button drive-by mode (ANIM_STD_CAR_DRIVEBY_LEFT/RIGHT), stream that exact
	// lean-out animation layer so remote players & Studio animate the driver leaning out the window.
	if(player->bInVehicle && !localDead){
		if(RpClump *clump = SafeGetClump(player); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
			CAnimBlendAssociation *dbAssoc = RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_DRIVEBY_LEFT);
			if(dbAssoc == nil)
				dbAssoc = RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_DRIVEBY_RIGHT);
			if(dbAssoc != nil && dbAssoc->blendAmount > 0.05f){
				snap.bodyAnim.animId = static_cast<uint8_t>(dbAssoc->animId);
				const float dur = (dbAssoc->hierarchy != nil && dbAssoc->hierarchy->totalLength > 0.001f)
					? dbAssoc->hierarchy->totalLength : 1.0f;
				snap.bodyAnim.normTime = std::clamp(dbAssoc->currentTime / dur, 0.0f, 1.0f);
				snap.bodyAnim.blendWeight = std::clamp(dbAssoc->blendAmount, 0.0f, 1.0f);
				snap.bodyAnim.speed = std::clamp(dbAssoc->speed, 0.0f, 2.55f);
				uint8_t fl = 0;
				if(dbAssoc->flags & ASSOC_RUNNING) fl |= PED_ANIM_FLAG_RUNNING;
				if(dbAssoc->flags & ASSOC_REPEAT) fl |= PED_ANIM_FLAG_REPEAT;
				if(dbAssoc->flags & ASSOC_PARTIAL) fl |= PED_ANIM_FLAG_PARTIAL;
				snap.bodyAnim.flags = fl;
			}
		}
	}

	const bool scriptDrivenPresentation =
		CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
		TheCamera.m_WideScreenOn ||
		(CPad::GetPad(0) != nil && CPad::GetPad(0)->DisablePlayerControls != 0);
	const Quat invBodyQ = InverseYawQuat(yaw);
	if(scriptDrivenPresentation){
		snap.headLocalOffset = { 0.0f, 0.0f, 0.0f };
		snap.headRot = { 0.0f, 0.0f, 0.0f, 1.0f };
	}else{
		const CMatrix &camMat = TheCamera.GetMatrix();
		const Vec3 headLocal = WorldToBodyLocal(camMat.GetPosition(), pos, yaw);
		snap.headLocalOffset = ClampHeadLocalOffset({ headLocal.x, headLocal.y, headLocal.z - kStandingPelvisToEyeZ });
		snap.headRot = VrRemoteBodyIK::MulQuat(invBodyQ, MatrixToQuat(camMat));
	}

	auto fillHand = [&](int handIdx, NetVrHandPose &out) {
		CMatrix handMat;
		float grip = 0.0f, trigger = 0.0f;
		if(OculusVR::GetTrackedVisualHandMatrix(handIdx, &handMat, &grip, &trigger)){
			// Convert tracked visual hand (or exact calibrated rendered weapon matrix) into a
			// guaranteed right-handed (det = +1) semantic basis:
			//   Forward (+Y) = weapon DFF +X (barrel forward, including two-hand & calibration),
			//   Up      (+Z) = weapon DFF +Z (scope / iron-sights top),
			//   Right   (+X) = Cross(Forward, Up).
			const bool holdingWeapon = OculusVR::IsTrackedWeaponHeld(handIdx);
			const int heldSlot = holdingWeapon ? OculusVR::GetHeldWeaponSlot(handIdx) : -1;
			const int heldWepType = (heldSlot >= 0)
				? std::max(0, OculusVR::GetVrWeaponTypeForSlot(heldSlot))
				: 0;

			CVector samplePos = handMat.GetPosition();
			CVector forward(0.0f, 1.0f, 0.0f);
			CVector up = handMat.GetRight() * (handIdx == 1 ? 1.0f : -1.0f);
			bool gotWeaponBasis = false;
			if(holdingWeapon && heldWepType > WEAPONTYPE_UNARMED){
				CMatrix weapMat;
				int weapType = 0;
				if(OculusVR::GetTrackedWeaponContactMatrix(handIdx, &weapMat, &weapType)){
					CVector wf = weapMat.GetRight();
					CVector wu = weapMat.GetUp();
					if(wf.MagnitudeSqr() > 1e-6f && wu.MagnitudeSqr() > 1e-6f){
						wf.Normalise();
						wu -= wf * DotProduct(wu, wf);
						if(wu.MagnitudeSqr() > 1e-4f){
							wu.Normalise();
							forward = wf;
							up = wu;
							const CVector delta = weapMat.GetPosition() - handMat.GetPosition();
							if(delta.MagnitudeSqr() <= 0.60f * 0.60f)
								samplePos = weapMat.GetPosition();
							gotWeaponBasis = true;
						}
					}
				}
			}
			if(!gotWeaponBasis){
				CVector aimOrigin;
				bool gotBarrel = false;
				if(holdingWeapon && heldWepType > WEAPONTYPE_UNARMED)
					gotBarrel = OculusVR::GetTrackedWeaponAim(handIdx, heldWepType, &aimOrigin, &forward);
				if(!gotBarrel && !OculusVR::GetTrackedVisualHandAimRay(handIdx, &aimOrigin, &forward))
					forward = handMat.GetUp();
				if(forward.MagnitudeSqr() > 1e-6f)
					forward.Normalise();
				else
					forward = CVector(0.0f, 1.0f, 0.0f);
				up -= forward * DotProduct(up, forward);
				if(up.MagnitudeSqr() < 1e-4f)
					up = CVector(0.0f, 0.0f, 1.0f) - forward * forward.z;
				if(up.MagnitudeSqr() > 1e-6f)
					up.Normalise();
				else
					up = CVector(0.0f, 0.0f, 1.0f);
			}
			CVector right = CrossProduct(forward, up);
			if(right.MagnitudeSqr() > 1e-6f)
				right.Normalise();
			else
				right = CVector(1.0f, 0.0f, 0.0f);
			up = CrossProduct(right, forward);
			if(up.MagnitudeSqr() > 1e-6f)
				up.Normalise();

			CMatrix presMat;
			presMat.GetRight() = right;
			presMat.GetForward() = forward;
			presMat.GetUp() = up;
			presMat.GetPosition() = samplePos;

			out.localPos = WorldToBodyLocal(samplePos, pos, yaw);
			out.localRot = VrRemoteBodyIK::MulQuat(invBodyQ, MatrixToQuat(presMat));
			out.grip = grip;
			out.trigger = trigger;
			if(holdingWeapon){
				out.propKind = VrHandPropKind::Weapon;
				out.weaponType = static_cast<uint8_t>(heldWepType);
			}else if(OculusVR::IsImmersiveSteeringHandleGrabbed(handIdx)){
				out.propKind = VrHandPropKind::SteeringWheel;
			}else if(OculusVR::IsImmersiveBikeHandleGrabbed(handIdx)){
				out.propKind = VrHandPropKind::BikeHandlebar;
			}else{
				out.propKind = VrHandPropKind::Unarmed;
			}
		}
	};
	if(gLocalSimulatedRig.active && !scriptDrivenPresentation){
		snap.headLocalOffset = ClampHeadLocalOffset(gLocalSimulatedRig.headLocalOffset);
		snap.headRot = gLocalSimulatedRig.headRot;
		snap.leftHand = gLocalSimulatedRig.leftHand;
		snap.rightHand = gLocalSimulatedRig.rightHand;
		if(gLocalSimulatedRig.laserOn) snap.postureFlags |= VR_POSTURE_LASER_ON;
		if(gLocalSimulatedRig.scopeAim) snap.postureFlags |= VR_POSTURE_SCOPE_AIM;
	}else if(!scriptDrivenPresentation){
		fillHand(0, snap.leftHand);
		fillHand(1, snap.rightHand);
	}
	// Populate heldWeaponPose for protocol v9 parity; both leftHand and rightHand already carry
	// the exact calibrated det=+1 weapon pose for single-hand, left-hand, two-hand, and dual-wield.
	{
		const int primaryWeapHand =
			(snap.rightHand.propKind == VrHandPropKind::Weapon) ? 1 :
			((snap.leftHand.propKind == VrHandPropKind::Weapon) ? 0 : -1);
		if(primaryWeapHand >= 0){
			const NetVrHandPose &srcHand = (primaryWeapHand == 1) ? snap.rightHand : snap.leftHand;
			snap.heldWeaponPose.valid = true;
			snap.heldWeaponPose.handIndex = static_cast<uint8_t>(primaryWeapHand);
			snap.heldWeaponPose.weaponType = static_cast<uint8_t>(std::min<uint8_t>(srcHand.weaponType, 63u));
			snap.heldWeaponPose.localPos = srcHand.localPos;
			snap.heldWeaponPose.localRot = srcHand.localRot;
		}
	}
	if(snap.leftHand.propKind != VrHandPropKind::Weapon &&
	   snap.rightHand.propKind != VrHandPropKind::Weapon){
		const eWeaponType activeWep = player->GetWeapon()->m_eWeaponType;
		if(activeWep > WEAPONTYPE_UNARMED && activeWep < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS &&
		   (!OculusVR::AreTrackedHandsEnabled() || player->InVehicle())){
			snap.rightHand.propKind = VrHandPropKind::Weapon;
			snap.rightHand.weaponType = static_cast<uint8_t>(activeWep);
		}
	}

	const bool inCarTransition =
		bodyMode == NetPlayerBodyAnimMode::EnteringCar ||
		bodyMode == NetPlayerBodyAnimMode::ExitingCar ||
		bodyMode == NetPlayerBodyAnimMode::Carjacking;
	auto resolveVehNetId = [&](CVehicle *v) -> uint16_t {
		if(v == nil) return kInvalidEntityId;
		const int32 vRef = CPools::GetVehicleRef(v);
		if(auto vIt = gVehRefToNetId.find(vRef); vIt != gVehRefToNetId.end())
			return vIt->second;
		if(auto bIt = gBridgedHostVehRefToNet.find(vRef); bIt != gBridgedHostVehRefToNet.end())
			return bIt->second;
		return kInvalidEntityId;
	};
	if(onTrain){
		// Trains are deterministic world vehicles (no vehicleNetId): keep inVehicle = false so
		// remote viewers never apply car-sitting fallback, and instead lock onto the local CTrain
		// wagon with ANIM_STD_TRAIN_GETIN/GETOUT's native +1.5m cabin offset & standing pose.
		snap.inVehicle = false;
		snap.vehicleNetId = kInvalidEntityId;
		snap.vehicleSeat = 7;
	}else if(inCarTransition){
		// During car entry/exit/carjack, keep inVehicle = false so remote viewers render the
		// full-body door-open + climb animation at rootPos instead of snapping into the seat early.
		snap.inVehicle = false;
		if(gPassengerPhase == PassengerTransitionPhase::Entering){
			snap.vehicleSeat = gLocalPassengerSeat;
			snap.vehicleNetId = gLocalPassengerVehId;
		}else if(gPassengerPhase == PassengerTransitionPhase::Exiting ||
		         gPassengerPhase == PassengerTransitionPhase::DraggedOut){
			snap.vehicleSeat = gPaxExitSeat;
			snap.vehicleNetId = gPaxExitVehId;
		}else{
			snap.vehicleSeat = 0;
			CVehicle *tv = player->m_pMyVehicle;
			if(tv == nil && player->m_pSeekTarget != nil && player->m_pSeekTarget->IsVehicle())
				tv = static_cast<CVehicle *>(player->m_pSeekTarget);
			snap.vehicleNetId = resolveVehNetId(tv);
			if(snap.vehicleNetId == kInvalidEntityId && gClient && gClient->LocalVehicleId() != kInvalidEntityId)
				snap.vehicleNetId = gClient->LocalVehicleId();
		}
	}else if(player->InVehicle() && player->m_pMyVehicle != nil && !IsLocalPlayerPassenger()){
		snap.inVehicle = true;
		snap.vehicleSeat = 0;
		const uint16_t resolvedVehId = resolveVehNetId(player->m_pMyVehicle);
		snap.vehicleNetId = (resolvedVehId != kInvalidEntityId)
			? resolvedVehId
			: ((gClient && gClient->LocalVehicleSeat() == 0) ? gClient->LocalVehicleId() : kInvalidEntityId);
	}else if(gClient && gClient->LocalVehicleId() != kInvalidEntityId && gClient->LocalVehicleSeat() < 4 &&
	         (IsLocalPlayerPassenger() || player->bInVehicle || player->m_nPedState == PED_DRIVING)){
		snap.inVehicle = true;
		snap.vehicleNetId = gClient->LocalVehicleId();
		snap.vehicleSeat = gClient->LocalVehicleSeat();
	}
	return snap;
}

void ClearProxyLeftWeapon(CPed *ped, RpAtomic *&leftWeaponAtomic, int32 &equippedLeftWeaponType)
{
	if(leftWeaponAtomic != nil){
		if(ped != nil && SafeGetClump(ped) != nil)
			RpClumpRemoveAtomic(SafeGetClump(ped), leftWeaponAtomic);
		RpAtomicSetFrame(leftWeaponAtomic, nil);
		RpAtomicDestroy(leftWeaponAtomic);
		leftWeaponAtomic = nil;
	}
	equippedLeftWeaponType = WEAPONTYPE_UNARMED;
}

void DestroyProxy(RemoteAvatarProxy &proxy)
{
	ScopedReplicaGuard replicaGuard;
	if(proxy.radarBlip != 0){
		CRadar::ClearBlip(proxy.radarBlip);
		proxy.radarBlip = 0;
		proxy.radarBlipVisible = false;
	}
	CPed *ped = ResolveAvatarProxyPed(proxy);
	ClearProxyLeftWeapon(ped, proxy.leftWeaponAtomic, proxy.equippedLeftWeaponType);
	if(ped != nil){
		VrBodyIK::UnregisterRemoteRig(ped);
		CWorld::Remove(ped);
		delete ped;
	}
	proxy.pedPoolRef = -1;
}

void DestroyAllWorldEntities()
{
	ScopedReplicaGuard replicaGuard;
	CVehiclePool *vPool = CPools::GetVehiclePool();
	CPedPool *pPool = CPools::GetPedPool();
	for(const auto &kv : gWorldEntities){
		if(kv.second.driverPoolRef >= 0 && pPool != nil){
			if(CPed *dp = pPool->GetAt(kv.second.driverPoolRef)){
				CWorld::Remove(dp);
				delete dp;
			}
		}
		if(pPool != nil){
			for(int32 pref : kv.second.passengerPoolRefs){
				if(pref >= 0){
					if(CPed *pp = pPool->GetAt(pref)){
						CWorld::Remove(pp);
						delete pp;
					}
				}
			}
		}
		if(kv.second.poolRef < 0) continue;
		if(kv.second.kind == NetEntityKind::Vehicle && vPool){
			if(CVehicle *v = vPool->GetAt(kv.second.poolRef)){
				CWorld::Remove(v);
				delete v;
			}
		}else if(kv.second.kind == NetEntityKind::AmbientPed && pPool){
			if(CPed *p = pPool->GetAt(kv.second.poolRef)){
				CWorld::Remove(p);
				delete p;
			}
		}
	}
	gWorldEntities.clear();
	gVehRefToNetId.clear();
	gHostedByTempId.clear();
	gHostedNetToTempId.clear();
	gHostedVehRefToTempId.clear();
	gLastSentNpcPaxByVehNetId.clear();
	gHostedPedRefToTempId.clear();
	gNextAmbientTempId = 1;
	gPendingClaimVehRefs.clear();
	gPendingClaimPedRefs.clear();
	gUnbuiltCarSpots.clear();
	gUnbuiltPedSpots.clear();
	gCustodianVehicles.clear();
	gLastReplicaDmgForwardMs.clear();
	gLastSentLocalHp = 255;
	gLastSentLocalArmour = 255;
	gLastSentLocalAlive = true;
	gLastSentLocalInvuln = false;
	gLastLocalHealthSyncMs = 0;
	gLastAppliedWantedStars = 0;
	gOwnEarnedWantedStars = 0;
	gLocalWantedBorrowed = false;
	gWantedPeerHolds.clear();
	gServerWantedHold = WantedPeerHold{};
	gLastCopHandoverScanMs = 0;
	gLastNativeHeliBroadcastMs = 0;
	gLocalNativeHeliWasActive.fill(false);
	gLastPassengerArrestMs = 0;
	gLastPassengerPullOutMs = 0;
	gLastLocalWbState = WBSTATE_PLAYING;
	gLastDistributedStreamMs = 0;
	gSpeechWindowStartMs = 0;
	gSpeechSentThisWindow = 0;
	gBridgedHostNetToVehRef.clear();
	gBridgedHostVehRefToNet.clear();
	gBridgedHostNetToPedRef.clear();
	gBridgedHostPedRefToNet.clear();
	gBridgedHostPedHitUntilMs.clear();
	gBridgedHostPedLastSoundStart.clear();
	gBridgedHostCarDriverLastSoundStart.clear();
	gHostRetaliatingDrivers.clear();
	gLastHostBridgeMs = 0;
	gLastHostPromotedBridgeMs = 0;
	gLastHostEnvSyncMs = 0;
	gLastPropScanMs = 0;
	gReportedBrokenPropRefs.clear();
	gRecentCarExplosions.clear();
	gOptimisticHijackVehId = kInvalidEntityId;
	gOptimisticHijackUntilMs = 0;
	gSeatGrantedAtMs = 0;
	gProcessedSeatEvents = 0;
	gLastAppliedEnvSeq = 0;
	gTrafficLightPhaseSynced = false;
	gLastHostEnvSyncMs = 0;
	gLastPropScanMs = 0;
	gReportedBrokenPropRefs.clear();
	gRecentCarExplosions.clear();
	gLastLocalFlamethrowerFireMs = 0;
	gLastLocalFireScanMs = 0;
	gLocalTrackedProjectiles.fill({});
	gRemoteOwnedProjectileSlot.fill(false);
	gRemoteProjectileIdToSlot.clear();
	gNextLocalProjectileSeq = 1;
	gReportedLocalFireStartTimes.clear();
	for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot)
		DestroyRemotePoliceHeliSlot(slot);
	gLastRemoteHeliSmokeMs = 0;
	gHostPoliceHeliCtrl.Reset();
	gLastHostHeliBroadcastMs = 0;
	ReleaseDraggedOutPuller(gPaxDragPullerRef);
	RestoreLocalPassengerPhysicsState();
	gPassengerComfort.Reset();
	gPassengerPhase = PassengerTransitionPhase::None;
	gWasLocalPassenger = false;
	gLocalPassengerVehId = kInvalidEntityId;
	gLocalPassengerSeat = 7;
	gSpPassengerVehRef = -1;
	gSpPassengerSeat = 7;
	gSpPassengerDoorVehRef = -1;
	gPaxTransStartMs = 0;
	gPaxEnterPullOutSec = 0.0f;
	gPaxEnterDidDragNpc = false;
	gPaxExitVehId = kInvalidEntityId;
	gPaxExitSeat = 1;
	gPaxDragIsArrest = false;
	gPaxDragPullerRef = -1;
	gPaxDragPullerAnimId = -1;
	gPaxDragOpenDoorSec = 0.0f;
	gPaxDragPostHoldPullerRef = -1;
	gPaxDragPostHoldUntilMs = 0;
	gLocalPassengerDoorOpenUntilMs = 0;
	gLocalPassengerDoorVehId = kInvalidEntityId;
	gLastButtonDriveByAmmo = 0xFFFFFFFFu;
	gLastButtonDriveByTimer = 0;
	gLastButtonDriveBySentMs = 0;
}

void DestroyAllProxies()
{
	for(auto &kv : gRemoteProxies)
		DestroyProxy(kv.second);
	gRemoteProxies.clear();
	DestroyAllWorldEntities();
	for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot)
		DestroyRemotePoliceHeliSlot(slot);
	{
		gVoiceListenerValid.store(false, std::memory_order_release);
		gFarEndVoiceRms.store(0.0f, std::memory_order_relaxed);
		for(auto &sp : gVoiceSlots){
			sp.active.store(false, std::memory_order_release);
			sp.lastVoiceActiveMs.store(0u, std::memory_order_relaxed);
			sp.resetEpoch.fetch_add(1u, std::memory_order_release);
		}
	}
	gLocalVoiceDsp.Reset();
	gLocalVoiceVad.Reset();
	gLocalVoiceSeq = 0;
	gLastMicRetryMs = 0;
	if(gObjectiveRadarBlip != 0){
		CRadar::ClearBlip(gObjectiveRadarBlip);
		gObjectiveRadarBlip = 0;
		gHasObjectiveBlipPos = false;
	}
	for(int32 b : gExtraObjectiveBlips){
		if(b != 0)
			CRadar::ClearBlip(b);
	}
	gExtraObjectiveBlips.clear();
	gLastMultiBlipRefreshMs = 0;
	gLastDirectPvpClaimMs.clear();
	// Cleanly remove any custom spinning pickup & objective CObject props so nothing leaks to singleplayer.
	if(CObjectPool *oPool = CPools::GetObjectPool()){
		ScopedReplicaGuard guard;
		for(int32 &ref : gArenaPickupObjRefs){
			if(ref >= 0){
				if(CObject *obj = oPool->GetAt(ref)){
					CWorld::Remove(obj);
					delete obj;
				}
				ref = -1;
			}
		}
		for(size_t i = 0; i < gObjectivePropObjRefs.size(); ++i){
			if(gObjectivePropObjRefs[i] >= 0){
				if(CObject *obj = oPool->GetAt(gObjectivePropObjRefs[i])){
					CWorld::Remove(obj);
					delete obj;
				}
				gObjectivePropObjRefs[i] = -1;
			}
			gObjectivePropLastModel[i] = -1;
		}
	}
	gPrevDomOwner.fill(0xFFu);
	gPrevDomLockdownTeam = kInvalidPlayerId;
	gPrevDomLockdownSec = 0;
	gLastPersistentHudHintMs = 0;
	gWaveDeathRespawnAtMs = 0;
	gArenaPickupsLoadedForSession = false;
	gStarterLoadoutApplied = false;
	gLastNotifiedMatchPhase = MatchPhase::FreeRoam;
	gLastNotifiedMatchRound = 0;
	gCrewCarSpawnedForRound = 0;
	gPendingCountdownRoundSpawn = false;
	if(gGangHostilitySuppressed){
		CPedType::LoadPedData();
		gGangHostilitySuppressed = false;
	}
	gLastGangNeutralizeMs = 0;
	gLastMatchCountdownSec = 0;
	gLastActiveMatchRemSec = 0xFFFFu;
	gLocalSpawnProtectedUntilMs = 0;
	gLastShieldHudSec = 0;
	gRaceFlippedSinceMs = 0;
	gLastRaceManualResetMs = 0;
	gLastHudStripRefreshMs = 0;
	gLastRatWarnThreshold = 0;
	gLastCarrierNoDriveBannerMs = 0;
	if(gLocalSpawnShieldApplied){
		if(CPlayerPed *lp = FindPlayerPed(); lp != nil && lp->m_bCanBeDamaged){
			lp->bBulletProof = false;
			lp->bFireProof = false;
			lp->bExplosionProof = false;
			lp->bCollisionProof = false;
			lp->bMeleeProof = false;
		}
		gLocalSpawnShieldApplied = false;
	}
	if(gPingRadarBlip != 0){
		CRadar::ClearBlip(gPingRadarBlip);
		gPingRadarBlip = 0;
		gPingBlipExpireMs = 0;
	}
	gActivePingSender = kInvalidPlayerId;
	gLocalMicSpeakingUntilMs = 0;
	gLocalPttHeld = false;
	gLocalVoiceVad.Reset();
	gLastRadioSyncVehId = kInvalidEntityId;
	gLastSentCarRadioStation = 0xFFu;
	gLastSentCarRadioSyncMs = 0u;
	gLastSentCarRadioCustomHash = 0u;
	gSyncedPassengerRadioStation = 0xFFu;
	gSyncedPassengerRadioVehId = kInvalidEntityId;
	gLastBombSyncVehId = kInvalidEntityId;
	gLastSentCarBombType = 0u;
	gLastGarageStates.fill(0xFFu);
	gRemoteGarageOverrideUntilMs.fill(0u);
	gLastGarageScanMs = 0u;
	if(gCoopActivityBlip != 0){
		CRadar::ClearBlip(gCoopActivityBlip);
		gCoopActivityBlip = 0;
	}
	gCoopActivityPrevActive = false;
	gCoopActivityPaidCash = 0u;
	gLastCoopFireRefreshMs = 0u;
	VrBodyIK::ClearRemoteRigs();
}

CVector ClampToSafeWorldSectorBounds(const Vec3 &p)
{
	constexpr float kMargin = 24.0f;
	const float x = std::isfinite(p.x) ? std::clamp(p.x, float(WORLD_MIN_X) + kMargin, float(WORLD_MAX_X) - kMargin) : 0.0f;
	const float y = std::isfinite(p.y) ? std::clamp(p.y, float(WORLD_MIN_Y) + kMargin, float(WORLD_MAX_Y) - kMargin) : 0.0f;
	const float z = std::isfinite(p.z) ? std::clamp(p.z, -90.0f, 450.0f) : 15.0f;
	return CVector(x, y, z);
}

bool IsInsideSafeWorldSectorBounds(const CVector &p)
{
	constexpr float kMargin = 10.0f;
	return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
	       p.x > float(WORLD_MIN_X) + kMargin && p.x < float(WORLD_MAX_X) - kMargin &&
	       p.y > float(WORLD_MIN_Y) + kMargin && p.y < float(WORLD_MAX_Y) - kMargin &&
	       p.z > -150.0f && p.z < 500.0f;
}

bool EnsureClaudeModelLoaded()
{
	if(CWorld::Players[0].m_pSkinTexture == nil)
		CWorld::Players[0].LoadPlayerSkin();
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(kClaudeModelId);
	if(mi == nil)
		return false;

	// Determine whether Story Co-op should keep/load "playerp" (orange prison jumpsuit during
	// Give Me Liberty) or default "player" (leather jacket). On Story Co-op Lead, preserve
	// whatever main.scm loaded into MI_PLAYER; on Non-Lead, mirror Lead's outfit state!
	const char *desiredModelName = "player";
	const bool inStoryCoop =
		(gClient && gClient->GetState() == NetClientSession::State::Connected &&
		 gClient->ServerManifest().mode == GameModeId::StoryCoop) ||
		(gRole == SessionRole::HostListenServer && gSelectedMode == GameModeId::StoryCoop);
	if(inStoryCoop){
		const bool isLead =
			(gClient && gClient->IsLocalScriptLead()) ||
			(gRole == SessionRole::HostListenServer && gSelectedMode == GameModeId::StoryCoop);
		if(isLead){
			if(mi->GetModelName() != nil && CGeneral::faststricmp(mi->GetModelName(), "playerp") == 0)
				desiredModelName = "playerp";
		}else if(gClient && gClient->CurrentStoryCoopMissionState().leadWearingPrisonOutfit){
			desiredModelName = "playerp";
		}
	}
	const bool wantPrison = (CGeneral::faststricmp(desiredModelName, "playerp") == 0);
	const bool wrongModelName = (mi->GetModelName() == nil ||
	                             CGeneral::faststricmp(mi->GetModelName(), desiredModelName) != 0);
	if(wrongModelName || !CStreaming::HasModelLoaded(kClaudeModelId) || mi->GetRwObject() == nil){
		CPlayerPed *localPed = FindPlayerPed();
		const bool redressLocal = (localPed != nil && localPed->GetModelIndex() == kClaudeModelId);
		const eWeaponType savedLocalWep = redressLocal ? localPed->GetWeapon()->m_eWeaponType : WEAPONTYPE_UNARMED;
		if(redressLocal){
			localPed->DeleteRwObject();
			CWorld::Remove(localPed);
		}

		std::vector<CPed *> redressProxies;
		for(auto &kv : gRemoteProxies){
			if(CPed *pp = ResolveAvatarProxyPed(kv.second)){
				if(pp->GetModelIndex() == kClaudeModelId){
					pp->DeleteRwObject();
					CWorld::Remove(pp);
					redressProxies.push_back(pp);
				}
			}
		}

		CStreaming::RequestSpecialModel(kClaudeModelId, desiredModelName, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
		CStreaming::LoadAllRequestedModels(false);
		CWorld::Players[0].LoadPlayerSkin();

		if(CStreaming::HasModelLoaded(kClaudeModelId) && mi->GetRwObject() != nil){
			ScopedReplicaGuard guard;
			if(redressLocal){
				localPed->m_modelIndex = -1;
				localPed->SetModelIndex(kClaudeModelId);
				if(savedLocalWep != WEAPONTYPE_UNARMED)
					localPed->SetCurrentWeapon(savedLocalWep);
				CWorld::Add(localPed);
			}
			for(CPed *pp : redressProxies){
				pp->m_modelIndex = -1;
				pp->SetModelIndex(kClaudeModelId);
				// Only bind RenderPlayerCB on default "player" (binding it onto "playerp" maps
				// leather-jacket skin UVs onto the orange jumpsuit and causes black hands!).
				if(!wantPrison && SafeGetClump(pp) != nil){
					RpClumpForAllAtomics(
						SafeGetClump(pp),
						CClumpModelInfo::SetAtomicRendererCB,
						(void *)CVisibilityPlugins::RenderPlayerCB);
				}
				CWorld::Add(pp);
			}
		}
	}
	return CStreaming::HasModelLoaded(kClaudeModelId) && mi->GetRwObject() != nil;
}

int32 EnsureSalvatoreModelLoaded()
{
	if(CStreaming::ms_pExtraObjectsDir == nil)
		return MI_GANG01;
	static constexpr const char *kSalvatoreNames[] = { "frankie", "frank", "salv" };
	for(const char *cand : kSalvatoreNames){
		uint32 pos = 0, size = 0;
		if(!CStreaming::ms_pExtraObjectsDir->FindItem(cand, pos, size))
			continue;
		CBaseModelInfo *smi = CModelInfo::GetModelInfo(MI_SPECIAL01);
		const bool alreadyLoaded = CStreaming::HasSpecialCharLoaded(0) &&
			smi != nil && smi->GetRwObject() != nil &&
			CGeneral::faststrcmp(smi->GetModelName(), cand) == 0;
		if(!alreadyLoaded){
			CStreaming::RequestSpecialChar(0, cand, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
		}
		smi = CModelInfo::GetModelInfo(MI_SPECIAL01);
		if(CStreaming::HasSpecialCharLoaded(0) && smi != nil && smi->GetRwObject() != nil)
			return MI_SPECIAL01;
	}
	return MI_GANG01;
}

int32 ResolveAvatarModelForMode(GameModeId mode, uint8_t pid, uint8_t teamId,
                                uint8_t bossPlayerId, uint8_t captainPlayerId = kInvalidPlayerId,
                                uint16_t customAvatarId = 0u)
{
	if(mode == GameModeId::CopsAndCrooks){
		if((teamId % 2u) == 1u) return (pid == captainPlayerId) ? MI_SWAT : MI_COP;
		return (pid == bossPlayerId) ? EnsureSalvatoreModelLoaded() : MI_GANG02;
	}
	if(IsPvpCombatMode(mode) && IsTeamGameMode(mode)){
		return ((teamId % 2u) == 0u) ? MI_GANG05 : MI_GANG03; // Red = Diablos, Blue = Triads
	}
	if(customAvatarId != 0u){
		// Use special slots 2..3 for remote custom story characters so slot 0 (Salvatore)
		// and slot 1 (local player special char) never collide.
		const uint8_t remoteSpecSlot = static_cast<uint8_t>(2u + (pid % 2u));
		return PlayerAvatarModel::ResolveAndLoadModelForAvatarId(customAvatarId, true, remoteSpecSlot);
	}
	return kClaudeModelId;
}

bool IsRoleLockedAvatarMode(GameModeId mode)
{
	return (mode == GameModeId::CopsAndCrooks) || (IsPvpCombatMode(mode) && IsTeamGameMode(mode));
}

uint16_t gLastSentAvatarId = 0xFFFFu;
bool gAvatarHooksInitialized = false;

CPed *SpawnRemotePlayerAvatar(const Vec3 &pos, int32 preferredModelId = -1)
{
	ScopedReplicaGuard replicaGuard;
	int32 modelId = (preferredModelId > 0) ? preferredModelId : (EnsureClaudeModelLoaded() ? kClaudeModelId : MI_MALE01);
	if(modelId == MI_SPECIAL01){
		modelId = EnsureSalvatoreModelLoaded();
	}else if(modelId != kClaudeModelId && !CStreaming::HasModelLoaded(modelId)){
		CStreaming::RequestModel(modelId, STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
	}
	if(!CStreaming::HasModelLoaded(modelId)){
		modelId = EnsureClaudeModelLoaded() ? kClaudeModelId : MI_MALE01;
		if(modelId != kClaudeModelId && !CStreaming::HasModelLoaded(modelId)){
			CStreaming::RequestModel(modelId, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
		}
		if(!CStreaming::HasModelLoaded(modelId))
			return nil;
	}

	CCivilianPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, modelId);
	if(ped == nil)
		return nil;
	if(CPedModelInfo *pmi = static_cast<CPedModelInfo *>(CModelInfo::GetModelInfo(modelId))){
		if(pmi->GetHitColModel() == nil){
			if(RpClump *clump = SafeGetClump(ped)){
#ifdef PED_SKIN
				if(IsClumpSkinned(clump))
					pmi->CreateHitColModelSkinned(clump);
				else if(pmi->GetRwObject() != nil)
					pmi->CreateHitColModel();
#else
				if(pmi->GetRwObject() != nil)
					pmi->CreateHitColModel();
#endif
			}
		}
	}
	if(modelId == kClaudeModelId && SafeGetClump(ped) != nil){
		CBaseModelInfo *cmi = CModelInfo::GetModelInfo(kClaudeModelId);
		const bool isPrisonOutfit = (cmi != nil && cmi->GetModelName() != nil &&
		                             CGeneral::faststricmp(cmi->GetModelName(), "playerp") == 0);
		if(!isPrisonOutfit){
			RpClumpForAllAtomics(
				SafeGetClump(ped),
				CClumpModelInfo::SetAtomicRendererCB,
				(void *)CVisibilityPlugins::RenderPlayerCB);
		}
	}
	ped->SetPosition(ClampToSafeWorldSectorBounds(pos));
	ped->SetObjective(OBJECTIVE_NONE);
	ped->SetIdle();
	ped->CharCreatedBy = MISSION_CHAR;
	ped->m_fHealth = 100.0f;
	ped->bBulletProof = true;
	ped->bFireProof = true;
	ped->bCollisionProof = true;
	ped->bMeleeProof = true;
	ped->bExplosionProof = true;
	ped->bUsesCollision = false;
	ped->bRespondsToThreats = false;
	ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	CWorld::Add(ped);
	ped->RemoveFromMovingList();
	ped->SetIsStatic(true);
	return ped;
}

void UpdatePedLocomotionAnim(CPed *ped, int32 &lastAnimId, float horizSpeed, bool alive, bool sprinting, float dtSec, bool inVehicle = false, uint8_t seatIndex = 0, bool lowVehicle = false, uint8_t explicitAnimState = 0, bool visible = true)
{
	if(ped == nil)
		return;
	RpClump *clump = SafeGetClump(ped);
	if(clump == nil)
		return;
	CVisibilityPlugins::SetClumpAlpha(clump, 255);
	ped->bIsVisible = visible;
	if(!RpAnimBlendClumpIsInitialized(clump))
		return;

	AnimationId targetAnim = ANIM_STD_IDLE;
	AssocGroupId targetGroup = ped->m_animGroup;
	bool oneShotNoLoop = false;
	const NetPedAnimState st = static_cast<NetPedAnimState>(explicitAnimState);
	if(!alive || st == NetPedAnimState::Dead){
		// Death animations only exist in ASSOCGRP_STD; using ped->m_animGroup on non-STD peds indexes out of bounds.
		targetAnim = ANIM_STD_KO_SHOT_FACE;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
	}else if(inVehicle){
		targetAnim = (seatIndex == 0)
			? (lowVehicle ? ANIM_STD_CAR_SIT_LO : ANIM_STD_CAR_SIT)
			: (lowVehicle ? ANIM_STD_CAR_SIT_P_LO : ANIM_STD_CAR_SIT_P);
		targetGroup = ASSOCGRP_STD;
	}else if(st == NetPedAnimState::HitStagger){
		targetAnim = ANIM_STD_HIT_FRONT;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
	}else if(st == NetPedAnimState::Knockdown){
		targetAnim = ANIM_STD_HIT_FLOOR;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
	}else if(st == NetPedAnimState::GetUp){
		targetAnim = ANIM_STD_GET_UP;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
	}else if(st == NetPedAnimState::DuckCower){
		targetAnim = ANIM_STD_HANDSCOWER;
		targetGroup = ASSOCGRP_STD;
	}else if(st == NetPedAnimState::MeleeAttack){
		targetAnim = ANIM_STD_PUNCH;
		targetGroup = ASSOCGRP_STD;
	}else if(st == NetPedAnimState::GunAimFire){
		targetAnim = ANIM_STD_WEAPON_HGUN_BODY;
		targetGroup = ASSOCGRP_STD;
	}else if(st == NetPedAnimState::IdleChat){
		targetAnim = ANIM_STD_CHAT;
		targetGroup = ASSOCGRP_STD;
	}else if(st == NetPedAnimState::EnteringCar){
		targetAnim = lowVehicle ? ANIM_STD_CAR_GET_IN_LO_LHS : ANIM_STD_CAR_GET_IN_LHS;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
	}else if(st == NetPedAnimState::ExitingCar){
		targetAnim = lowVehicle ? ANIM_STD_GETOUT_LO_LHS : ANIM_STD_GETOUT_LHS;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
	}else if(st == NetPedAnimState::Carjacking){
		targetAnim = lowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_LHS : ANIM_STD_CAR_PULL_OUT_PED_LHS;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
	}else if(st == NetPedAnimState::SprintFlee || horizSpeed >= 5.6f || (sprinting && horizSpeed >= 3.6f)){
		targetAnim = ANIM_STD_RUNFAST;
	}else if(st == NetPedAnimState::Run || horizSpeed >= (lastAnimId == ANIM_STD_RUN ? 1.85f : 2.35f)){
		targetAnim = ANIM_STD_RUN;
	}else if(st == NetPedAnimState::Walk || horizSpeed >= (lastAnimId == ANIM_STD_WALK ? 0.20f : 0.42f)){
		targetAnim = ANIM_STD_WALK;
	}

	// CAnimManager::BlendAnimation only fades out animations sharing the same IsPartial() flag.
	// Explicitly purge any non-target partial associations (e.g., finished GET_UP, HIT_FLOOR, CAR_SIT,
	// or CWorld-injected HIGHIMPACT/EVADE_DIVE) so locomotion anims like RUN/IDLE are never masked.
	if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
		CAnimBlendLink *link = clumpData->link.next;
		while(link != nil){
			CAnimBlendLink *nextLink = link->next;
			CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
			if(assoc != nil && assoc->IsPartial() && assoc->animId != targetAnim){
				delete assoc;
			}
			link = nextLink;
		}
	}

	float animSpeed = 1.0f;
	if(targetAnim == ANIM_STD_WALK && horizSpeed > 0.1f)
		animSpeed = std::clamp(horizSpeed / 1.45f, 0.72f, 1.32f);
	else if(targetAnim == ANIM_STD_RUN && horizSpeed > 0.5f)
		animSpeed = std::clamp(horizSpeed / 3.85f, 0.76f, 1.24f);
	else if(targetAnim == ANIM_STD_RUNFAST && horizSpeed > 1.0f)
		animSpeed = std::clamp(horizSpeed / 5.85f, 0.82f, 1.20f);

	CAnimBlendAssociation *activeAssoc = RpAnimBlendClumpGetAssociation(clump, targetAnim);
	if(static_cast<int32>(targetAnim) != lastAnimId || activeAssoc == nil){
		activeAssoc = CAnimManager::BlendAnimation(clump, targetGroup, targetAnim, inVehicle ? 100.0f : 7.0f);
		if(activeAssoc != nil){
			if(oneShotNoLoop)
				activeAssoc->flags &= ~(ASSOC_REPEAT | ASSOC_FADEOUTWHENDONE);
		}
		lastAnimId = static_cast<int32>(targetAnim);
	}
	if(activeAssoc != nil){
		if(inVehicle){
			// CAR_SIT / CAR_SIT_P / *_LO hold their upright seated pose at t=0;
			// advancing their timeline plays lateral sway/crash/slump keyframes.
			activeAssoc->blendAmount = 1.0f;
			activeAssoc->blendDelta = 0.0f;
			activeAssoc->speed = 0.0f;
			activeAssoc->flags &= ~(ASSOC_RUNNING | ASSOC_REPEAT | ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE);
			activeAssoc->SetCurrentTime(0.0f);
		}else{
			activeAssoc->speed = animSpeed;
		}
	}
	if(ped->m_movingListNode == nil)
		RpAnimBlendClumpUpdateAnimations(clump, std::clamp(dtSec, 0.001f, 0.05f));
}

uint8_t ClassifyPedAnimState(CPed *p, bool hitStaggerActive)
{
	if(p == nil)
		return static_cast<uint8_t>(NetPedAnimState::Idle);
	if(p->DyingOrDead() || p->m_nPedState == PED_DIE || p->m_nPedState == PED_DEAD)
		return static_cast<uint8_t>(NetPedAnimState::Dead);
	if(p->m_nPedState == PED_FALL)
		return static_cast<uint8_t>(NetPedAnimState::Knockdown);
	if(p->m_nPedState == PED_GETUP)
		return static_cast<uint8_t>(NetPedAnimState::GetUp);
	if(hitStaggerActive || p->m_nPedState == PED_STAGGER)
		return static_cast<uint8_t>(NetPedAnimState::HitStagger);
	if(RpClump *clump = SafeGetClump(p); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIT_FRONT) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIT_BACK) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HITBYGUN_FRONT) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HITBYGUN_BACK) != nil)
			return static_cast<uint8_t>(NetPedAnimState::HitStagger);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIGHIMPACT_FRONT) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIT_FLOOR) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_FALL_COLLAPSE) != nil)
			return static_cast<uint8_t>(NetPedAnimState::Knockdown);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP_FRONT) != nil)
			return static_cast<uint8_t>(NetPedAnimState::GetUp);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HANDSCOWER) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_DUCK_DOWN) != nil)
			return static_cast<uint8_t>(NetPedAnimState::DuckCower);
	}
	if(p->bIsDucking || p->m_nWaitState == WAITSTATE_PLAYANIM_DUCK ||
	   p->m_nWaitState == WAITSTATE_PLAYANIM_COWER ||
	   p->m_nWaitState == WAITSTATE_PLAYANIM_HANDSCOWER)
		return static_cast<uint8_t>(NetPedAnimState::DuckCower);
	if(p->m_nPedState == PED_ATTACK || p->m_nPedState == PED_FIGHT)
		return static_cast<uint8_t>(NetPedAnimState::MeleeAttack);
	if(RpClump *clump = SafeGetClump(p); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_PUNCH) != nil)
			return static_cast<uint8_t>(NetPedAnimState::MeleeAttack);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CHAT) != nil)
			return static_cast<uint8_t>(NetPedAnimState::IdleChat);
	}
	if(p->m_nPedState == PED_CHAT)
		return static_cast<uint8_t>(NetPedAnimState::IdleChat);
	if(p->m_nPedState == PED_AIM_GUN)
		return static_cast<uint8_t>(NetPedAnimState::GunAimFire);
	const CVector vel = p->GetMoveSpeed();
	const float spd = std::hypot(vel.x * 50.0f, vel.y * 50.0f);
	if(p->m_nMoveState == PEDMOVE_SPRINT || spd >= 5.6f)
		return static_cast<uint8_t>(NetPedAnimState::SprintFlee);
	if(p->m_nPedState == PED_FLEE_POS || p->m_nPedState == PED_FLEE_ENTITY ||
	   p->m_nMoveState == PEDMOVE_RUN || spd >= 2.2f)
		return static_cast<uint8_t>(NetPedAnimState::Run);
	if(p->m_nMoveState == PEDMOVE_WALK || spd >= 0.35f)
		return static_cast<uint8_t>(NetPedAnimState::Walk);
	return static_cast<uint8_t>(NetPedAnimState::Idle);
}

void ApplyAuthoritativePedInteraction(CPed *p, const EntityInteractionNotification &ev)
{
	if(p == nil || p->DyingOrDead() || p->bInVehicle || p->IsPlayer())
		return;
	const CVector pedPos = p->GetPosition();
	const CVector2D threatPos(ev.sourcePos.x, ev.sourcePos.y);
	const float awayYaw = std::atan2(-(pedPos.x - ev.sourcePos.x), pedPos.y - ev.sourcePos.y);

	if(ev.kind == EntityInteractionKind::VehicleBump){
		const float push = std::clamp(ev.intensity * 0.015f, 0.04f, 0.22f);
		p->m_vecMoveSpeed.x += ev.impulseDir.x * push;
		p->m_vecMoveSpeed.y += ev.impulseDir.y * push;
		p->m_vecMoveSpeed.z = std::max(p->m_vecMoveSpeed.z, 0.06f);
		if(ev.intensity >= 3.2f){
			p->Say(SOUND_PED_DAMAGE);
			p->SetFall(1100, ANIM_STD_HIGHIMPACT_FRONT, 1);
			p->m_fleeFromPosX = threatPos.x;
			p->m_fleeFromPosY = threatPos.y;
			p->m_fleeTimer = CTimer::GetTimeInMilliseconds() + 15000u;
		}else{
			p->Say(SOUND_PED_EVADE);
			if(RpClump *clump = SafeGetClump(p); clump != nil && RpAnimBlendClumpIsInitialized(clump))
				CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, ANIM_STD_HIT_FRONT, 8.0f);
			p->m_fRotationDest = awayYaw;
			p->SetFlee(threatPos, 15000);
			p->SetMoveState(PEDMOVE_RUN);
			p->SetMoveAnim();
		}
	}else if(ev.kind == EntityInteractionKind::MeleeHit || ev.kind == EntityInteractionKind::BulletHit){
		p->Say(ev.kind == EntityInteractionKind::BulletHit ? SOUND_PED_BULLET_HIT : SOUND_PED_HIT);
		if(RpClump *clump = SafeGetClump(p); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
			const AnimationId hitAnim = (ev.kind == EntityInteractionKind::BulletHit)
				? ANIM_STD_HITBYGUN_FRONT
				: ANIM_STD_HIT_FRONT;
			CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, hitAnim, 8.0f);
		}
		const float push = (ev.kind == EntityInteractionKind::MeleeHit) ? 0.09f : 0.05f;
		p->m_vecMoveSpeed.x += ev.impulseDir.x * push;
		p->m_vecMoveSpeed.y += ev.impulseDir.y * push;
		p->m_fRotationDest = awayYaw;
		p->SetFlee(threatPos, 15000);
		p->SetMoveState(PEDMOVE_RUN);
		p->SetMoveAnim();
	}else if(ev.kind == EntityInteractionKind::GunshotPanic){
		if(p->m_nPedState != PED_FALL && p->m_nPedState != PED_GETUP){
			p->Say(SOUND_PED_FLEE_RUN);
			p->m_fRotationDest = awayYaw;
			p->SetFlee(threatPos, 12000);
			p->SetMoveState(PEDMOVE_RUN);
			p->SetMoveAnim();
		}
	}
}

void SyncProxyHeldWeapon(CPed *ped, int32 &equippedWeaponType,
                         int32 &equippedLeftWeaponType, RpAtomic *&leftWeaponAtomic,
                         const NetVrRigSnapshot &rig)
{
	if(ped == nil)
		return;
	auto ensureWeaponModelLoaded = [](int32 wepType) -> CBaseModelInfo * {
		if(wepType <= WEAPONTYPE_UNARMED || wepType >= WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
			return nil;
		CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(static_cast<eWeaponType>(wepType));
		if(wi == nil || wi->m_nModelId <= 0)
			return nil;
		CBaseModelInfo *mi = CModelInfo::GetModelInfo(wi->m_nModelId);
		if(mi == nil || mi->GetModelType() != MITYPE_SIMPLE)
			return nil;
		if(!CStreaming::HasModelLoaded(wi->m_nModelId) || mi->GetRwObject() == nil){
			CStreaming::RequestModel(wi->m_nModelId, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
		}
		if(!CStreaming::HasModelLoaded(wi->m_nModelId) || mi->GetRwObject() == nil)
			return nil;
		return mi;
	};

	// 1. Right hand (PED_HANDR via native CPed weapon model) — ONLY when right hand holds a weapon.
	int32 desiredRight = WEAPONTYPE_UNARMED;
	if(rig.rightHand.propKind == VrHandPropKind::Weapon &&
	   rig.rightHand.weaponType > WEAPONTYPE_UNARMED &&
	   rig.rightHand.weaponType < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS){
		desiredRight = static_cast<int32>(rig.rightHand.weaponType);
	}
	if(desiredRight != equippedWeaponType){
		if(desiredRight == WEAPONTYPE_UNARMED){
			ped->RemoveWeaponModel(ped->m_wepModelID);
			ped->SetCurrentWeapon(WEAPONTYPE_UNARMED);
			equippedWeaponType = WEAPONTYPE_UNARMED;
		}else if(ensureWeaponModelLoaded(desiredRight) != nil){
			const eWeaponType wt = static_cast<eWeaponType>(desiredRight);
			ped->GiveWeapon(wt, 9999);
			ped->SetCurrentWeapon(wt);
			equippedWeaponType = desiredRight;
		}
	}

	// 2. Left hand (PED_HANDL via managed RpAtomic) — supports left-handed & dual-wield play.
	int32 desiredLeft = WEAPONTYPE_UNARMED;
	if(rig.leftHand.propKind == VrHandPropKind::Weapon &&
	   rig.leftHand.weaponType > WEAPONTYPE_UNARMED &&
	   rig.leftHand.weaponType < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS){
		desiredLeft = static_cast<int32>(rig.leftHand.weaponType);
	}
	if(desiredLeft != equippedLeftWeaponType){
		ClearProxyLeftWeapon(ped, leftWeaponAtomic, equippedLeftWeaponType);
		if(desiredLeft != WEAPONTYPE_UNARMED && SafeGetClump(ped) != nil &&
		   ped->m_pFrames[PED_HANDL] != nil && ped->m_pFrames[PED_HANDL]->frame != nil){
			if(CBaseModelInfo *mi = ensureWeaponModelLoaded(desiredLeft)){
				RpAtomic *atomic = (RpAtomic *)(mi->CreateInstance());
				if(atomic != nil){
					RwFrame *oldFrame = RpAtomicGetFrame(atomic);
					RpAtomicSetFrame(atomic, ped->m_pFrames[PED_HANDL]->frame);
					if(oldFrame != nil)
						RwFrameDestroy(oldFrame);
					RpClumpAddAtomic(SafeGetClump(ped), atomic);
					leftWeaponAtomic = atomic;
					equippedLeftWeaponType = desiredLeft;
				}
			}
		}
	}
}

void PlayRemoteWeaponFireEffects(CPed *shooterPed, const WeaponFireNotification &ev)
{
	const CVector muzzle = ClampToSafeWorldSectorBounds(ev.muzzlePos);
	CVector dir(ev.aimDir.x, ev.aimDir.y, ev.aimDir.z);
	if(dir.MagnitudeSqr() < 1e-6f)
		dir = CVector(0.0f, 1.0f, 0.0f);
	else
		dir.Normalise();

	const eWeaponType wt = (ev.weaponType < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
		? static_cast<eWeaponType>(ev.weaponType)
		: WEAPONTYPE_COLT45;

	auto emitShotImpact = [&](const CVector &pt, const CVector &normal, uint8_t hitKind) {
		if(hitKind == WEAPON_HIT_PED || hitKind == WEAPON_HIT_PLAYER){
			CParticle::AddParticle(PARTICLE_BLOOD, pt, normal * 0.06f);
			CParticle::AddParticle(PARTICLE_BLOOD, pt, normal * 0.10f);
		}else if(hitKind == WEAPON_HIT_VEHICLE){
			CParticle::AddParticle(PARTICLE_SPARK_SMALL, pt, normal * 0.16f);
			CParticle::AddParticle(PARTICLE_SPARK_SMALL, pt, normal * 0.10f);
			CParticle::AddParticle(PARTICLE_GUNSMOKE2, pt, normal * 0.06f, nil, 0.03f);
		}else{
			CParticle::AddParticle(PARTICLE_SPARK_SMALL, pt, normal * 0.12f);
			CParticle::AddParticle(PARTICLE_GUNSMOKE2, pt, normal * 0.06f, nil, 0.03f);
		}
	};

	if(wt == WEAPONTYPE_FLAMETHROWER){
		// Full GTA III pressurized ~6 m flame stream with expanding spread & warm dynamic orange glow.
		CPointLights::AddLight(CPointLights::LIGHT_POINT,
			muzzle + dir * 1.8f, CVector(0.0f, 0.0f, 0.0f), 11.0f,
			1.0f, 0.52f, 0.08f, CPointLights::FOG_NONE, false);
		for(int k = 0; k < 6; ++k){
			const float step = 0.25f + 0.35f * float(k);
			const CVector fp = muzzle + dir * step;
			const float jetSpeed = 0.28f + 0.05f * float(k);
			const float jitterX = (float(((ev.shotSeq + k * 13) & 7) - 3)) * 0.012f;
			const float jitterY = (float(((ev.shotSeq + k * 29) & 7) - 3)) * 0.012f;
			const float jitterZ = 0.015f + (float(((ev.shotSeq + k * 7) & 3)) * 0.008f);
			const CVector fvel(dir.x * jetSpeed + jitterX, dir.y * jetSpeed + jitterY, dir.z * jetSpeed + jitterZ);
			CParticle::AddParticle(PARTICLE_FLAME, fp, fvel, nil, 0.22f + 0.06f * float(k));
		}
	}else if(wt != WEAPONTYPE_UNARMED && wt != WEAPONTYPE_BASEBALLBAT &&
	         wt != WEAPONTYPE_GRENADE && wt != WEAPONTYPE_MOLOTOV &&
	         wt != WEAPONTYPE_ROCKETLAUNCHER && wt != WEAPONTYPE_DETONATOR){
		CPointLights::AddLight(CPointLights::LIGHT_POINT,
			muzzle, CVector(0.0f, 0.0f, 0.0f), wt == WEAPONTYPE_SHOTGUN ? 7.0f : 5.0f,
			1.0f, 0.8f, 0.0f, CPointLights::FOG_NONE, false);

		CVector flashPos = muzzle;
		const float flashScale = (wt == WEAPONTYPE_SHOTGUN || wt == WEAPONTYPE_SNIPERRIFLE) ? 0.12f : 0.08f;
		CParticle::AddParticle(PARTICLE_GUNFLASH_NOANIM, flashPos, CVector(0.0f, 0.0f, 0.0f), nil, flashScale);
		flashPos += dir * 0.06f;
		CParticle::AddParticle(PARTICLE_GUNFLASH_NOANIM, flashPos, CVector(0.0f, 0.0f, 0.0f), nil, flashScale * 0.65f);
		flashPos += dir * 0.05f;
		CParticle::AddParticle(PARTICLE_GUNFLASH_NOANIM, flashPos, CVector(0.0f, 0.0f, 0.0f), nil, flashScale * 0.40f);
		CParticle::AddParticle(PARTICLE_GUNSMOKE2, muzzle, dir * 0.14f, nil, 0.03f);

		// Resolve the shooter's occupied vehicle (if any) so remote drive-by visual bullet rays
		// never stop/spark on the inside of their own vehicle door frame.
		CVehicle *shooterVeh = nil;
		if(auto rpIt = gRemoteProxies.find(ev.shooterPlayerId); rpIt != gRemoteProxies.end()){
			if(rpIt->second.lastSampled.inVehicle && rpIt->second.lastSampled.vehicleNetId != kInvalidEntityId)
				shooterVeh = FindSyncedVehicleByNetId(rpIt->second.lastSampled.vehicleNetId);
		}
		CEntity *const traceIgnore = (shooterVeh != nil)
			? static_cast<CEntity *>(shooterVeh)
			: static_cast<CEntity *>(shooterPed);

		if(wt == WEAPONTYPE_SHOTGUN){
			// Emit all 6 deterministic spread pellets matching server-rewind hit validation.
			for(uint8_t p = 0; p < 6u; ++p){
				const Vec3 pd = ComputeShotgunPelletDir(ev.aimDir, ev.spreadSeed, p);
				const CVector pDir(pd.x, pd.y, pd.z);
				CVector pEnd = ClampToSafeWorldSectorBounds({
					ev.muzzlePos.x + pd.x * 32.0f,
					ev.muzzlePos.y + pd.y * 32.0f,
					ev.muzzlePos.z + pd.z * 32.0f
				});
				CVector pNorm = -pDir;
				uint8_t pHitKind = WEAPON_HIT_WORLD;
				bool pHit = false;
				CColPoint hit{};
				CEntity *hitEnt = nil;
				CEntity *savedIgnore = CWorld::pIgnoreEntity;
				CWorld::pIgnoreEntity = traceIgnore;
				if(CWorld::ProcessLineOfSight(muzzle, pEnd, hit, hitEnt,
					true, true, true, true, true, false, false)){
					pEnd = hit.point;
					pNorm = hit.normal;
					pHit = true;
					if(hitEnt != nil && hitEnt->IsPed()) pHitKind = WEAPON_HIT_PED;
					else if(hitEnt != nil && hitEnt->IsVehicle()) pHitKind = WEAPON_HIT_VEHICLE;
				}
				CWorld::pIgnoreEntity = savedIgnore;
				CVector traceStart = muzzle;
				CBulletTraces::AddTrace(&traceStart, &pEnd);
				if(pHit)
					emitShotImpact(pEnd, pNorm, pHitKind);
				else if(p == 0 && ev.hasImpact)
					emitShotImpact(ClampToSafeWorldSectorBounds(ev.impactPos), -dir, ev.hitKind);
			}
		}else{
			CVector impact = ev.hasImpact
				? ClampToSafeWorldSectorBounds(ev.impactPos)
				: ClampToSafeWorldSectorBounds({
					ev.muzzlePos.x + dir.x * 75.0f,
					ev.muzzlePos.y + dir.y * 75.0f,
					ev.muzzlePos.z + dir.z * 75.0f
				});
			CVector impactNormal = -dir;
			uint8_t hitKind = ev.hitKind;
			if(!ev.hasImpact){
				CColPoint hit{};
				CEntity *hitEnt = nil;
				CEntity *savedIgnore = CWorld::pIgnoreEntity;
				CWorld::pIgnoreEntity = traceIgnore;
				if(CWorld::ProcessLineOfSight(muzzle, impact, hit, hitEnt,
					true, true, true, true, true, false, false)){
					impact = hit.point;
					impactNormal = hit.normal;
					if(hitEnt != nil && hitEnt->IsPed()) hitKind = WEAPON_HIT_PED;
					else if(hitEnt != nil && hitEnt->IsVehicle()) hitKind = WEAPON_HIT_VEHICLE;
				}
				CWorld::pIgnoreEntity = savedIgnore;
			}
			CVector traceStart = muzzle;
			CBulletTraces::AddTrace(&traceStart, &impact);
			emitShotImpact(impact, impactNormal, hitKind);
		}
	}

	if(shooterPed != nil && shooterPed->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised()){
		// Swap only the weapon-type enum across PlayOneShot (never GiveWeapon/AddWeaponModel)
		// so left-handed shots play the exact gun sound without spawning a ghost weapon on PED_HANDR.
		CWeapon *activeSlot = shooterPed->GetWeapon();
		const eWeaponType prevWep = (activeSlot != nil) ? activeSlot->m_eWeaponType : WEAPONTYPE_UNARMED;
		if(activeSlot != nil && wt > WEAPONTYPE_UNARMED && wt < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
			activeSlot->m_eWeaponType = wt;
		if(wt == WEAPONTYPE_BASEBALLBAT){
			DMAudio.PlayOneShot(shooterPed->m_audioEntityId, SOUND_WEAPON_BAT_ATTACK, 0.0f);
		}else if(wt == WEAPONTYPE_FLAMETHROWER){
			DMAudio.PlayOneShot(shooterPed->m_audioEntityId, SOUND_WEAPON_FLAMETHROWER_FIRE, 0.0f);
		}else if(wt != WEAPONTYPE_UNARMED){
			DMAudio.PlayOneShot(shooterPed->m_audioEntityId, SOUND_WEAPON_SHOT_FIRED, 0.0f);
		}
		if(activeSlot != nil)
			activeSlot->m_eWeaponType = prevWep;
	}
}

CPed *SpawnSeatedVehicleDriverProxy(uint16_t modelId, const CVector &pos)
{
	ScopedReplicaGuard replicaGuard;
	if(CPools::GetPedPool() == nil || CPools::GetPedPool()->GetNoOfFreeSpaces() <= 6)
		return nil;
	int32 mid = modelId ? static_cast<int32>(modelId) : MI_MALE01;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(mid);
	if(mi == nil || mid == kClaudeModelId){
		mid = MI_MALE01;
		mi = CModelInfo::GetModelInfo(mid);
	}
	if(mi == nil)
		return nil;
	// Stream ambient ped models asynchronously without STREAMFLAGS_DONT_REMOVE so
	// streaming memory never fills up and force-evicts live scene buildings.
	if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil){
		if(mid >= MI_SPECIAL01 && mid <= MI_SPECIAL04){
			const std::string &sname = gAppliedCoopSpecialNames[static_cast<size_t>(mid - MI_SPECIAL01)];
			if(!sname.empty()){
				CStreaming::RequestSpecialModel(mid, sname.c_str(), STREAMFLAGS_DEPENDENCY);
				CStreaming::LoadAllRequestedModels(false);
			}
			if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil)
				return nil;
		}else{
			CStreaming::RequestModel(mid, 0);
			return nil;
		}
	}

	CCivilianPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, mid);
	if(ped == nil)
		return nil;
	ped->SetPosition(ClampToSafeWorldSectorBounds({ pos.x, pos.y, pos.z }));
	ped->SetObjective(OBJECTIVE_NONE);
	ped->SetIdle();
	ped->CharCreatedBy = MISSION_CHAR;
	ped->m_fHealth = 100.0f;
	ped->bBulletProof = true;
	ped->bFireProof = true;
	ped->bCollisionProof = true;
	ped->bMeleeProof = true;
	ped->bExplosionProof = true;
	ped->bUsesCollision = false;
	ped->bRespondsToThreats = false;
	ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	CWorld::Add(ped);
	ped->RemoveFromMovingList();
	ped->SetIsStatic(true);
	return ped;
}

void PositionPedInVehicleSeat(CPed *ped, CVehicle *veh, uint8_t seatIndex, int32 &lastAnimId, float dtSec, bool alive,
                              const NetPedAnimLayer *bodyAnim = nullptr)
{
	if(ped == nil || veh == nil)
		return;
	CVector seat(0.45f, 0.0f, 0.15f);
	if(CVehicleModelInfo *mi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(veh->GetModelIndex())))
		seat = mi->GetFrontSeatPosn();
	const float absX = std::fabs(seat.x) > 0.05f ? std::fabs(seat.x) : 0.45f;
	float localX = (seatIndex == 0 || seatIndex == 2) ? -absX : absX;
	const float localY = (seatIndex >= 2) ? (seat.y - 0.80f) : seat.y;
	const float localZ = seat.z + 0.04f;
	if(veh->IsBoat())
		localX = 0.0f;

	const CMatrix &vm = veh->GetMatrix();
	const CVector worldPos = vm * CVector(localX, localY, localZ);
	ped->GetMatrix().GetRight() = vm.GetRight();
	ped->GetMatrix().GetForward() = vm.GetForward();
	ped->GetMatrix().GetUp() = vm.GetUp();
	ped->SetPosition(ClampToSafeWorldSectorBounds({ worldPos.x, worldPos.y, worldPos.z }));
	// Clear stale cull-zone surface reference from before boarding: with bInVehicle=false and
	// bUsesCollision=false, CRenderer::IsEntityCullZoneVisible() otherwise culls the seated ped
	// whenever the car enters a CCullZone (Chinatown, Portland Police/Hospital, etc.) that marks
	// the old curb/road surface as bZoneCulled2.
	ped->m_pCurSurface = nil;
	ped->m_pCurrentPhysSurface = nil;
	const float vehHeading = vm.GetForward().Heading();
	ped->m_fRotationCur = vehHeading;
	ped->m_fRotationDest = vehHeading;
	ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	const bool replicatedDriveBy = alive && bodyAnim != nullptr && bodyAnim->Valid() &&
		(bodyAnim->animId == static_cast<uint8_t>(ANIM_STD_CAR_DRIVEBY_LEFT) ||
		 bodyAnim->animId == static_cast<uint8_t>(ANIM_STD_CAR_DRIVEBY_RIGHT));
	if(replicatedDriveBy && anim_sync::ApplyReplicatedPlayerBodyAnim(ped, *bodyAnim, lastAnimId, dtSec)){
		// Replicated driver lean-out Uzi drive-by pose.
	}else{
		UpdatePedLocomotionAnim(ped, lastAnimId, 0.0f, alive, false, dtSec, true, seatIndex, veh->bLowVehicle, 0, !veh->bIsBus);
	}
	ped->GetMatrix().UpdateRW();
	ped->UpdateRwFrame();
	ped->RemoveAndAdd();
}

CPed *SpawnRemoteProxyPed(const Vec3 &pos, int32 modelIndex = MI_MALE01)
{
	ScopedReplicaGuard replicaGuard;
	if(CPools::GetPedPool() == nil || CPools::GetPedPool()->GetNoOfFreeSpaces() <= 6)
		return nil;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(modelIndex);
	if(mi == nil || modelIndex == kClaudeModelId){
		modelIndex = MI_MALE01;
		mi = CModelInfo::GetModelInfo(modelIndex);
	}
	if(mi == nil)
		return nil;
	if(!CStreaming::HasModelLoaded(modelIndex) || mi->GetRwObject() == nil){
		if(modelIndex >= MI_SPECIAL01 && modelIndex <= MI_SPECIAL04){
			const std::string &sname = gAppliedCoopSpecialNames[static_cast<size_t>(modelIndex - MI_SPECIAL01)];
			if(!sname.empty()){
				CStreaming::RequestSpecialModel(modelIndex, sname.c_str(), STREAMFLAGS_DEPENDENCY);
				CStreaming::LoadAllRequestedModels(false);
			}
			if(!CStreaming::HasModelLoaded(modelIndex) || mi->GetRwObject() == nil)
				return nil;
		}else{
			CStreaming::RequestModel(modelIndex, 0);
			return nil;
		}
	}

	CCivilianPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, modelIndex);
	if(ped == nil)
		return nil;
	ped->SetPosition(ClampToSafeWorldSectorBounds(pos));
	ped->SetObjective(OBJECTIVE_NONE);
	ped->SetIdle();
	ped->CharCreatedBy = MISSION_CHAR;
	ped->m_fHealth = 100.0f;
	ped->bUsesCollision = true;
	CWorld::Add(ped);
	return ped;
}

void ShowModeHudBanner(const char *msg, uint32 durationMs = 2400u, int soundId = -1)
{
	if(msg == nullptr || msg[0] == '\0')
		return;
	CMessages::AddMessageJumpQ(AllocPersistentSubtitleWchar(msg), durationMs, 0);
	if(soundId >= 0 && DMAudio.IsAudioInitialised())
		DMAudio.PlayFrontEndSound(soundId, 0);
}

void GiveWeaponLoaded(CPlayerPed *ped, eWeaponType wt, int32 ammo)
{
	if(ped == nil)
		return;
	const CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(wt);
	if(wi != nil && wi->m_nModelId > 0 && !CStreaming::HasModelLoaded(wi->m_nModelId)){
		CStreaming::RequestModel(wi->m_nModelId, 0);
		CStreaming::LoadAllRequestedModels(false);
	}
	ped->GiveWeapon(wt, ammo);
}

bool ClaimLocalVehicleIfEligible(CVehicle *v, bool bypassTrafficGate = false);

// Checks if any active vehicle already sits within minClearanceM (2D) of pos.
bool IsVehicleSpotOccupied(const CVector &pos, float minClearanceM, CVehicle *ignoreVeh = nil)
{
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(vPool == nil)
		return false;
	const float minSq = minClearanceM * minClearanceM;
	const int size = vPool->GetSize();
	for(int i = 0; i < size; ++i){
		CVehicle *other = vPool->GetSlot(i);
		if(other == nil || other == ignoreVeh)
			continue;
		const CVector op = other->GetPosition();
		const float dx = op.x - pos.x;
		const float dy = op.y - pos.y;
		if(dx * dx + dy * dy < minSq && std::fabs(op.z - pos.z) < 4.5f)
			return true;
	}
	return false;
}

// Probes ground Z strictly from below overhead El-Train / bridge decks (~6.5 m above street)
// so GTA Race & crew vehicles NEVER spawn up on elevated train tracks!
float FindSafeRoadGroundZ(float x, float y, float refZ)
{
	bool foundZ = false;
	float gz = CWorld::FindGroundZFor3DCoord(x, y, refZ + 2.2f, &foundZ);
	if(!foundZ){
		gz = CWorld::FindGroundZFor3DCoord(x, y, refZ + 3.6f, &foundZ);
	}
	if(foundZ && gz <= refZ + 2.5f && gz >= refZ - 12.0f)
		return gz + 0.85f;
	return refZ + 0.85f;
}

CVector FindClearRoadSpotForVehicle(const CVector &desiredPos, float headingRad, float minClearanceM)
{
	if(!IsVehicleSpotOccupied(desiredPos, minClearanceM))
		return desiredPos;
	const float fwdX = -std::sin(headingRad);
	const float fwdY = std::cos(headingRad);
	const float rightX = fwdY;
	const float rightY = -fwdX;
	static constexpr float kOffsets[][2] = {
		{  9.0f,  0.0f }, { -9.0f,  0.0f },
		{  0.0f,  4.2f }, {  0.0f, -4.2f },
		{ 16.0f,  0.0f }, {-16.0f,  0.0f },
		{  9.0f,  4.2f }, {  9.0f, -4.2f },
		{-9.0f,  4.2f }, { -9.0f, -4.2f },
		{ 24.0f,  0.0f }, {-24.0f,  0.0f }
	};
	for(const auto &off : kOffsets){
		CVector cand(
			desiredPos.x + fwdX * off[0] + rightX * off[1],
			desiredPos.y + fwdY * off[0] + rightY * off[1],
			desiredPos.z);
		cand.z = FindSafeRoadGroundZ(cand.x, cand.y, desiredPos.z);
		if(!IsVehicleSpotOccupied(cand, minClearanceM))
			return cand;
	}
	return desiredPos;
}

CAutomobile *SpawnModeStarterVehicleNearby(CPlayerPed *ped, int32 modelId, bool seatDriverImmediately = false, const Vec3 *explicitPos = nullptr, const float *explicitHeading = nullptr, float minClearanceM = 6.5f)
{
	if(ped == nil || ped->bInVehicle || CPools::GetVehiclePool() == nil ||
	   CPools::GetVehiclePool()->GetNoOfFreeSpaces() <= 6)
		return nil;
	if(!CStreaming::HasModelLoaded(modelId)){
		CStreaming::RequestModel(modelId, 0);
		CStreaming::LoadAllRequestedModels(false);
	}
	if(!CStreaming::HasModelLoaded(modelId))
		return nil;
	const CVector fwd = ped->GetForward();
	const CVector right = ped->GetRight();
	const float heading = (explicitHeading != nullptr) ? *explicitHeading : ped->m_fRotationCur;
	CVector spawnPos = (explicitPos != nullptr)
		? CVector(explicitPos->x, explicitPos->y, explicitPos->z)
		: (ped->GetPosition() + right * 3.2f + fwd * 2.5f);
	spawnPos.z = FindSafeRoadGroundZ(spawnPos.x, spawnPos.y, spawnPos.z);
	spawnPos = FindClearRoadSpotForVehicle(spawnPos, heading, minClearanceM);
	CAutomobile *car = new CAutomobile(modelId, RANDOM_VEHICLE);
	if(car == nil)
		return nil;
	car->SetPosition(ClampToSafeWorldSectorBounds({ spawnPos.x, spawnPos.y, spawnPos.z }));
	car->SetHeading(heading);
	// Always start as STATUS_ABANDONED before WarpPedIntoCar + SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER)
	// so re3 properly binds PED_DRIVING and immediate player throttle/steering controls on Frame 1!
	car->SetStatus(STATUS_ABANDONED);
	car->m_nDoorLock = CARLOCK_UNLOCKED;
	car->bEngineOn = true;
	CWorld::Add(car);
	if(seatDriverImmediately){
		// Clear stale current/previous objectives first so CPed::SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, car)
		// never silently aborts (PedAI.cpp returns early if m_prevObjective == newObj!), then clear m_objective
		// immediately AFTER WarpPedIntoCar so CPed::ProcessObjective() never clobbers PED_DRIVING -> PED_IDLE!
		ped->m_objective = OBJECTIVE_NONE;
		ped->m_prevObjective = OBJECTIVE_NONE;
		ped->m_carInObjective = nil;
		ped->m_pSeekTarget = nil;
		ped->bObjectiveCompleted = false;
		ped->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, car);
		ped->WarpPedIntoCar(car);
		if(car->pDriver != ped){
			car->SetDriver(ped);
			if(car->pDriver != nil)
				car->pDriver->RegisterReference((CEntity **)&car->pDriver);
		}
		ped->m_objective = OBJECTIVE_NONE;
		ped->m_prevObjective = OBJECTIVE_NONE;
		ped->m_carInObjective = nil;
		ped->m_pSeekTarget = nil;
		ped->bObjectiveCompleted = false;
		ped->bInVehicle = true;
		ped->m_pMyVehicle = car;
		ped->bUsesCollision = false;
		ped->bRenderPedInCar = !car->bIsBus;
		ped->SetPedState(PED_DRIVING);
		ped->m_nLastPedState = PED_DRIVING;
		ped->SetMoveState(PEDMOVE_NONE);
		car->SetStatus(STATUS_PLAYER);
		car->bEngineOn = true;
		car->bIsHandbrakeOn = false;
		car->m_fBrakePedal = 0.0f;
		car->m_fGasPedal = 0.0f;
		car->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		car->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
		if(car->m_movingListNode == nil){
			car->SetIsStatic(false);
			car->AddToMovingList();
		}
		TheCamera.RestoreWithJumpCut();
	}
	ClaimLocalVehicleIfEligible(car, true);
	return car;
}

int32 RaceVehicleModelIndex(RaceVehicleClass cls)
{
	switch(cls){
	case RaceVehicleClass::Sports:  return MI_BANSHEE;
	case RaceVehicleClass::Muscle:  return MI_STALLION;
	case RaceVehicleClass::Mafia:   return MI_MAFIA;
	case RaceVehicleClass::Super:   return MI_CHEETAH;
	case RaceVehicleClass::Offroad: return MI_PATRIOT;
	case RaceVehicleClass::Chaos:   return MI_RHINO;
	}
	return MI_BANSHEE;
}

int32 ActiveSessionRaceVehicleModel()
{
	if(gClient && gClient->GetState() == NetClientSession::State::Connected)
		return RaceVehicleModelIndex(gClient->ServerManifest().raceVehicleClass);
	return RaceVehicleModelIndex(gSelectedRaceVehicleClass);
}

void GrantModeStarterLoadout(GameModeId mode, uint8_t teamId, CPlayerPed *ped, bool spawnModeVehicle)
{
	if(ped == nil || mode == GameModeId::FreeRoamCoop || mode == GameModeId::FreeRoamNoTraffic ||
	   mode == GameModeId::StoryCoop)
		return;
	// Strip leftover weapons from singleplayer or prior competitive rounds so starter loadouts stay fair.
	ped->ClearWeapons();
	if(mode == GameModeId::FenTy1_DeathmatchStealth || mode == GameModeId::FenTy3_TeamDeathmatchStealth){
		GiveWeaponLoaded(ped, WEAPONTYPE_BASEBALLBAT, 1);
		GiveWeaponLoaded(ped, WEAPONTYPE_COLT45, 120);
		GiveWeaponLoaded(ped, WEAPONTYPE_UZI, 180);
		ped->SetCurrentWeapon(WEAPONTYPE_COLT45);
		if(ped->m_fArmour < 25.0f) ped->m_fArmour = 25.0f;
	}else if(mode == GameModeId::GtaRace){
		GiveWeaponLoaded(ped, WEAPONTYPE_UZI, 300);
		ped->SetCurrentWeapon(WEAPONTYPE_UZI);
		if(spawnModeVehicle && !ped->bInVehicle)
			SpawnModeStarterVehicleNearby(ped, ActiveSessionRaceVehicleModel(), true);
	}else if(mode == GameModeId::CopsAndCrooks){
		// Crew vehicles in Cops 'n' Crooks are spawned strictly ONCE per round inside SpawnLocalPlayerForMode()
		// (never on mid-round death respawns!).
		if((teamId % 2u) == 1u){
			GiveWeaponLoaded(ped, WEAPONTYPE_COLT45, 150);
			GiveWeaponLoaded(ped, WEAPONTYPE_SHOTGUN, 40);
			ped->SetCurrentWeapon(WEAPONTYPE_COLT45);
			if(ped->m_fArmour < 75.0f) ped->m_fArmour = 75.0f;
		}else{
			GiveWeaponLoaded(ped, WEAPONTYPE_UZI, 240);
			GiveWeaponLoaded(ped, WEAPONTYPE_SHOTGUN, 30);
			ped->SetCurrentWeapon(WEAPONTYPE_UZI);
			if(ped->m_fArmour < 50.0f) ped->m_fArmour = 50.0f;
		}
	}else{
		GiveWeaponLoaded(ped, WEAPONTYPE_COLT45, 140);
		GiveWeaponLoaded(ped, WEAPONTYPE_UZI, 200);
		GiveWeaponLoaded(ped, WEAPONTYPE_SHOTGUN, 36);
		ped->SetCurrentWeapon(WEAPONTYPE_UZI);
		if(ped->m_fArmour < 50.0f) ped->m_fArmour = 50.0f;
	}
}

CPed *FindNearestAlivePlayerPed(const CVector &fromPos)
{
	CPed *best = nil;
	float bestD2 = 1e12f;
	if(CPlayerPed *lp = FindPlayerPed(); lp != nil && !lp->DyingOrDead()){
		const CVector d = lp->GetPosition() - fromPos;
		bestD2 = d.MagnitudeSqr();
		best = lp;
	}
	if(CPedPool *pPool = CPools::GetPedPool()){
		for(const auto &rkv : gRemoteProxies){
			if(rkv.second.pedPoolRef < 0) continue;
			CPed *rp = pPool->GetAt(rkv.second.pedPoolRef);
			if(rp == nil || rp->DyingOrDead()) continue;
			const float d2 = (rp->GetPosition() - fromPos).MagnitudeSqr();
			if(d2 < bestD2){
				bestD2 = d2;
				best = rp;
			}
		}
	}
	return best;
}

Vec3 ResolveStreetPointForWaveEnemy(ArenaMapId arena, uint8_t slot, const Vec3 &hint);

CPed *SpawnOwnedWaveCombatantPed(const ManagedNetEntity &ent)
{
	ScopedReplicaGuard replicaGuard;
	if(CPools::GetPedPool() == nil || CPools::GetPedPool()->GetNoOfFreeSpaces() <= 6)
		return nil;
	int32 modelIndex = (ent.modelId != 0 && ent.modelId != kClaudeModelId)
		? static_cast<int32>(ent.modelId)
		: MI_GANG01;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(modelIndex);
	if(mi == nil){
		modelIndex = MI_GANG01;
		mi = CModelInfo::GetModelInfo(modelIndex);
	}
	if(mi == nil)
		return nil;
	if(!CStreaming::HasModelLoaded(modelIndex) || mi->GetRwObject() == nil){
		if(modelIndex >= MI_SPECIAL01 && modelIndex <= MI_SPECIAL04){
			const std::string &sname = gAppliedCoopSpecialNames[static_cast<size_t>(modelIndex - MI_SPECIAL01)];
			if(!sname.empty()){
				CStreaming::RequestSpecialModel(modelIndex, sname.c_str(), STREAMFLAGS_DEPENDENCY);
				CStreaming::LoadAllRequestedModels(false);
			}
			if(!CStreaming::HasModelLoaded(modelIndex) || mi->GetRwObject() == nil)
				return nil;
		}else{
			CStreaming::RequestModel(modelIndex, 0);
			return nil;
		}
	}

	const eWeaponType wt = (ent.extra0 >= static_cast<int8_t>(WEAPONTYPE_COLT45) &&
	                        ent.extra0 <= static_cast<int8_t>(WEAPONTYPE_M16))
		? static_cast<eWeaponType>(ent.extra0)
		: WEAPONTYPE_COLT45;
	if(const CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(wt); wi != nil && wi->m_nModelId > 0){
		if(!CStreaming::HasModelLoaded(wi->m_nModelId)){
			CStreaming::RequestModel(wi->m_nModelId, 0);
			return nil;
		}
	}

	const ArenaMapId arena = gClient ? gClient->ServerManifest().arena : ArenaMapId::Portland;
	const Vec3 safeStreet = ResolveStreetPointForWaveEnemy(arena, static_cast<uint8_t>(ent.entityId & 0xFFu), ent.position);
	CVector spawnPos(safeStreet.x, safeStreet.y, safeStreet.z);

	CCivilianPed *ped = new CCivilianPed(PEDTYPE_GANG1, modelIndex);
	if(ped == nil)
		return nil;
	ped->SetPosition(ClampToSafeWorldSectorBounds({ spawnPos.x, spawnPos.y, spawnPos.z }));
	ped->CharCreatedBy = MISSION_CHAR;
	ped->m_fHealth = std::clamp<float>(static_cast<float>(ent.health), 60.0f, 250.0f);
	ped->bUsesCollision = true;
	ped->bAffectedByGravity = true;
	ped->GiveWeapon(wt, 9999);
	ped->SetCurrentWeapon(wt);
	CWorld::Add(ped);
	if(CPed *target = FindNearestAlivePlayerPed(ped->GetPosition())){
		ped->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, target);
		ped->SetAttack(target);
	}
	return ped;
}

CVector SnapMarkerToStreet(const Vec3 &p, float zBias = 0.0f)
{
	// Probe strictly from +2.5 m above the street coordinate (NEVER +25 m from the sky) so markers
	// never snap onto building roofs, awnings, overpasses, or elevated El-train tracks!
	bool found = false;
	const float gz = CWorld::FindGroundZFor3DCoord(p.x, p.y, p.z + 2.5f, &found);
	const bool saneStreetZ = found && (gz <= p.z + 2.0f) && (gz >= p.z - 6.0f);
	return CVector(p.x, p.y, (saneStreetZ ? gz : p.z) + zBias);
}

void ApplyArenaPickupToLocalPlayer(ArenaPickupKind kind, CPlayerPed *ped)
{
	if(ped == nil)
		return;
	const char *label = "PICKUP";
	switch(kind){
	case ArenaPickupKind::Health:
		ped->m_fHealth = 100.0f;
		label = "+HEALTH RESTORED";
		break;
	case ArenaPickupKind::Armour:
		ped->m_fArmour = 100.0f;
		label = "+BODY ARMOUR 100";
		break;
	case ArenaPickupKind::WeaponPistol:
		GiveWeaponLoaded(ped, WEAPONTYPE_COLT45, 90);
		label = "+COLT 45";
		break;
	case ArenaPickupKind::WeaponUzi:
		GiveWeaponLoaded(ped, WEAPONTYPE_UZI, 150);
		label = "+UZI";
		break;
	case ArenaPickupKind::WeaponShotgun:
		GiveWeaponLoaded(ped, WEAPONTYPE_SHOTGUN, 24);
		label = "+SHOTGUN";
		break;
	case ArenaPickupKind::WeaponAk47:
		GiveWeaponLoaded(ped, WEAPONTYPE_AK47, 90);
		label = "+AK-47";
		break;
	case ArenaPickupKind::WeaponM16:
		GiveWeaponLoaded(ped, WEAPONTYPE_M16, 120);
		label = "+M16";
		break;
	case ArenaPickupKind::WeaponSniper:
		GiveWeaponLoaded(ped, WEAPONTYPE_SNIPERRIFLE, 20);
		label = "+SNIPER RIFLE";
		break;
	case ArenaPickupKind::WeaponBat:
		GiveWeaponLoaded(ped, WEAPONTYPE_BASEBALLBAT, 1);
		label = "+BASEBALL BAT";
		break;
	}
	ShowModeHudBanner(label, 1400u, SOUND_FRONTEND_MENU_SETTING_CHANGE);
}

int32 ModelIndexForArenaPickupKind(ArenaPickupKind kind)
{
	switch(kind){
	case ArenaPickupKind::Health:        return MI_PICKUP_HEALTH;
	case ArenaPickupKind::Armour:        return MI_PICKUP_BODYARMOUR;
	case ArenaPickupKind::WeaponPistol:  return CPickups::ModelForWeapon(WEAPONTYPE_COLT45);
	case ArenaPickupKind::WeaponUzi:     return CPickups::ModelForWeapon(WEAPONTYPE_UZI);
	case ArenaPickupKind::WeaponShotgun: return CPickups::ModelForWeapon(WEAPONTYPE_SHOTGUN);
	case ArenaPickupKind::WeaponAk47:    return CPickups::ModelForWeapon(WEAPONTYPE_AK47);
	case ArenaPickupKind::WeaponM16:     return CPickups::ModelForWeapon(WEAPONTYPE_M16);
	case ArenaPickupKind::WeaponSniper:  return CPickups::ModelForWeapon(WEAPONTYPE_SNIPERRIFLE);
	case ArenaPickupKind::WeaponBat:     return CPickups::ModelForWeapon(WEAPONTYPE_BASEBALLBAT);
	}
	return MI_PICKUP_HEALTH;
}

// Maintains a single authentic spinning GTA III CObject pickup prop (bIsPickup = true)
// for arena weapon/health/armour pickups and mode props (Briefcase, Hidden Package/SPANK, Gold Bullion).
void EnsureCustomPickupProp(int32 &poolRef, Vec3 &lastPos, int32 &lastModel,
                            bool wantActive, int32 modelId, const Vec3 &worldPos, float zLift = 0.85f)
{
	CObjectPool *oPool = CPools::GetObjectPool();
	if(oPool == nil)
		return;
	CObject *existing = (poolRef >= 0) ? oPool->GetAt(poolRef) : nil;
	if(!wantActive || modelId <= 0){
		if(existing != nil){
			ScopedReplicaGuard guard;
			CWorld::Remove(existing);
			delete existing;
		}
		poolRef = -1;
		lastModel = -1;
		return;
	}
	if(!CStreaming::HasModelLoaded(modelId)){
		CStreaming::RequestModel(modelId, 0);
		CStreaming::LoadAllRequestedModels(false);
		if(!CStreaming::HasModelLoaded(modelId))
			return;
	}
	CVector groundPos = SnapMarkerToStreet(worldPos, zLift);
	if(existing == nil || lastModel != modelId){
		if(existing != nil){
			ScopedReplicaGuard guard;
			CWorld::Remove(existing);
			delete existing;
		}
		if(oPool->GetNoOfFreeSpaces() <= 6)
			return;
		ScopedReplicaGuard guard;
		CObject *obj = new CObject(modelId, false);
		if(obj == nil)
			return;
		obj->ObjectCreatedBy = MISSION_OBJECT;
		obj->SetPosition(groundPos);
		obj->SetOrientation(0.0f, 0.0f, -HALFPI);
		obj->GetMatrix().UpdateRW();
		obj->UpdateRwFrame();
		obj->bAffectedByGravity = false;
		obj->bExplosionProof = true;
		obj->bUsesCollision = false;
		obj->bIsPickup = true;
		obj->bPickupObjWithMessage = false;
		obj->bOutOfStock = false;
		CWorld::Add(obj);
		poolRef = CPools::GetObjectRef(obj);
		lastModel = modelId;
		lastPos = { groundPos.x, groundPos.y, groundPos.z };
	}else{
		const float dx = groundPos.x - lastPos.x;
		const float dy = groundPos.y - lastPos.y;
		const float dz = groundPos.z - lastPos.z;
		if(dx * dx + dy * dy + dz * dz > 0.04f){
			existing->SetPosition(groundPos);
			existing->GetMatrix().UpdateRW();
			existing->UpdateRwFrame();
			existing->RemoveAndAdd();
			lastPos = { groundPos.x, groundPos.y, groundPos.z };
		}
	}
}

uint32 QuantizedMarkerPosTag(const Vec3 &p)
{
	const uint32 qx = static_cast<uint32>(static_cast<int32>(std::lround(p.x * 0.5f)) & 0x3FF);
	const uint32 qy = static_cast<uint32>(static_cast<int32>(std::lround(p.y * 0.5f)) & 0x3FF);
	return (qx << 10) | qy;
}

void ShowPersistentModeHudTip(const char *msg, uint32_t nowMs, uint32_t minIntervalMs = 450u)
{
	if(msg == nullptr || msg[0] == '\0')
		return;
	if(gLastPersistentHudHintMs != 0u && nowMs - gLastPersistentHudHintMs < minIntervalMs)
		return;
	gLastPersistentHudHintMs = nowMs;
	wchar wbuf[160]{};
	AsciiToUnicode(msg, wbuf);
	CHud::SetHelpMessage(wbuf, true);
}

bool IsLawEnforcementVehicleModel(int32 model);

uint8_t ExtractVehicleDamageMask(CVehicle *veh)
{
	if(veh == nil || !veh->IsCar())
		return 0u;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	uint8_t mask = 0u;
	if(car->Damage.GetDoorStatus(DOOR_BONNET) != DOOR_STATUS_OK) mask |= VEH_DMG_BONNET;
	if(car->Damage.GetDoorStatus(DOOR_BOOT) != DOOR_STATUS_OK) mask |= VEH_DMG_BOOT;
	if(car->Damage.GetDoorStatus(DOOR_FRONT_LEFT) != DOOR_STATUS_OK) mask |= VEH_DMG_DOOR_FL;
	if(car->Damage.GetDoorStatus(DOOR_FRONT_RIGHT) != DOOR_STATUS_OK) mask |= VEH_DMG_DOOR_FR;
	if(car->Damage.GetPanelStatus(VEHBUMPER_FRONT) != PANEL_STATUS_OK) mask |= VEH_DMG_BUMP_FRONT;
	if(car->Damage.GetPanelStatus(VEHBUMPER_REAR) != PANEL_STATUS_OK) mask |= VEH_DMG_BUMP_REAR;
	if(car->Damage.GetPanelStatus(VEHPANEL_WINDSCREEN) != PANEL_STATUS_OK) mask |= VEH_DMG_WINDSCREEN;
	if(car->Damage.GetEngineStatus() >= ENGINE_STATUS_SMOKE) mask |= VEH_DMG_ENGINE_SMOKE;
	return mask;
}

void ApplyVehicleDamageMask(CVehicle *veh, uint8_t desiredMask, uint8_t &appliedMask)
{
	if(veh == nil || !veh->IsCar() || desiredMask == appliedMask)
		return;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	const uint8_t added = static_cast<uint8_t>(desiredMask & ~appliedMask);
	if((added & VEH_DMG_BONNET) && car->IsComponentPresent(CAR_BONNET)){
		car->Damage.SetDoorStatus(DOOR_BONNET, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_BONNET, DOOR_BONNET, true);
	}
	if((added & VEH_DMG_BOOT) && car->IsComponentPresent(CAR_BOOT)){
		car->Damage.SetDoorStatus(DOOR_BOOT, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_BOOT, DOOR_BOOT, true);
	}
	if((added & VEH_DMG_DOOR_FL) && car->IsComponentPresent(CAR_DOOR_LF)){
		car->Damage.SetDoorStatus(DOOR_FRONT_LEFT, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_DOOR_LF, DOOR_FRONT_LEFT, true);
	}
	if((added & VEH_DMG_DOOR_FR) && car->IsComponentPresent(CAR_DOOR_RF)){
		car->Damage.SetDoorStatus(DOOR_FRONT_RIGHT, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_DOOR_RF, DOOR_FRONT_RIGHT, true);
	}
	if((added & VEH_DMG_BUMP_FRONT) && car->IsComponentPresent(CAR_BUMP_FRONT)){
		car->Damage.SetPanelStatus(VEHBUMPER_FRONT, PANEL_STATUS_SMASHED1);
		car->SetBumperDamage(CAR_BUMP_FRONT, VEHBUMPER_FRONT, true);
	}
	if((added & VEH_DMG_BUMP_REAR) && car->IsComponentPresent(CAR_BUMP_REAR)){
		car->Damage.SetPanelStatus(VEHBUMPER_REAR, PANEL_STATUS_SMASHED1);
		car->SetBumperDamage(CAR_BUMP_REAR, VEHBUMPER_REAR, true);
	}
	if((added & VEH_DMG_WINDSCREEN) && car->IsComponentPresent(CAR_WINDSCREEN)){
		car->Damage.SetPanelStatus(VEHPANEL_WINDSCREEN, PANEL_STATUS_SMASHED1);
		car->SetPanelDamage(CAR_WINDSCREEN, VEHPANEL_WINDSCREEN, true);
	}
	if((added & VEH_DMG_ENGINE_SMOKE) && car->Damage.GetEngineStatus() < ENGINE_STATUS_SMOKE){
		car->Damage.SetEngineStatus(ENGINE_STATUS_SMOKE);
	}
	if(desiredMask == 0u && appliedMask != 0u)
		car->Fix();
	appliedMask = desiredMask;
}

void PrepareVehicleExtrasBeforeSpawn(uint16_t modelId, int8_t extra0, int8_t extra1)
{
	CVehicleModelInfo *vmi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(modelId));
	const int32 maxComps = (vmi != nil) ? vmi->m_numComps : 0;
	auto sanitize = [maxComps](int8_t e) -> int8 {
		if(e == -2) return -2;
		if(e < 0) return -1;
		return (e < maxComps) ? static_cast<int8>(e) : -1;
	};
	CVehicleModelInfo::ms_compsToUse[0] = sanitize(extra0);
	CVehicleModelInfo::ms_compsToUse[1] = sanitize(extra1);
}

void ResetVehicleExtrasAfterSpawn()
{
	CVehicleModelInfo::ms_compsToUse[0] = -2;
	CVehicleModelInfo::ms_compsToUse[1] = -2;
}

void ApplyVehicleVisualAppearance(CVehicle *veh, uint8_t colour1, uint8_t colour2)
{
	if(veh == nil)
		return;
	if(colour1 != 0xFFu)
		veh->m_currentColour1 = colour1;
	if(colour2 != 0xFFu)
		veh->m_currentColour2 = colour2;
}

void AdvanceRemoteVehicleWheelVisuals(CVehicle *veh, const NetVehicleSnapshot &vs, float dtSec)
{
	if(veh == nil)
		return;
	veh->m_fSteerAngle = std::clamp(vs.steerAngle, -0.8f, 0.8f);
	veh->m_fGasPedal = std::max(0.0f, vs.throttleBrake);
	veh->m_fBrakePedal = std::max(0.0f, -vs.throttleBrake);
	veh->bLightsOn = vs.LightsOn();
	veh->bEngineOn = vs.EngineOn() || (std::hypot(vs.linearVel.x, vs.linearVel.y) > 0.2f);
	if(veh->IsCar()){
		CAutomobile *car = static_cast<CAutomobile *>(veh);
		const float fwdSpeedMps = DotProduct(
			car->GetForward(),
			CVector(vs.linearVel.x, vs.linearVel.y, vs.linearVel.z));
		const float dRot = -(fwdSpeedMps * std::clamp(dtSec, 0.001f, 0.05f)) / 0.35f;
		for(int w = 0; w < 4; ++w){
			car->m_aWheelRotation[w] += dRot;
			if(car->m_aWheelRotation[w] > kTwoPi)
				car->m_aWheelRotation[w] -= kTwoPi;
			else if(car->m_aWheelRotation[w] < -kTwoPi)
				car->m_aWheelRotation[w] += kTwoPi;
		}
	}
}

void SetEntityKinematicMode(CPhysical *phys, bool kinematic, bool &isKinematicFlag)
{
	if(phys == nil)
		return;
	if(kinematic){
		if(!isKinematicFlag || !phys->GetIsStatic() || phys->m_movingListNode != nil){
			phys->RemoveFromMovingList();
			phys->SetIsStatic(true);
			isKinematicFlag = true;
		}
		phys->bUsesCollision = true;
	}else if(isKinematicFlag || phys->GetIsStatic() || phys->m_movingListNode == nil){
		phys->SetIsStatic(false);
		if(phys->m_movingListNode == nil)
			phys->AddToMovingList();
		isKinematicFlag = false;
	}
}

bool HasRecentCarExplosionNear(const CVector &pos, uint32_t nowMs)
{
	for(auto it = gRecentCarExplosions.begin(); it != gRecentCarExplosions.end(); ){
		if(nowMs - it->atMs >= 1800u){
			it = gRecentCarExplosions.erase(it);
			continue;
		}
		const float dx = it->pos.x - pos.x;
		const float dy = it->pos.y - pos.y;
		const float dz = it->pos.z - pos.z;
		if(dx * dx + dy * dy + dz * dz <= 3.5f * 3.5f)
			return true;
		++it;
	}
	return false;
}

void RecordCarExplosion(const CVector &pos, uint32_t nowMs)
{
	if(gRecentCarExplosions.size() >= 32u)
		gRecentCarExplosions.erase(gRecentCarExplosions.begin());
	gRecentCarExplosions.push_back({ pos, nowMs });
}

void TriggerFullVehicleBlowUp(CVehicle *veh, CEntity *culprit, uint32_t nowMs)
{
	if(veh == nil)
		return;
	if(veh->bRenderScorched && veh->GetStatus() == STATUS_WRECKED)
		return;
	ScopedAuthorizedReplicaDamageGuard authDmgGuard;
	veh->bCanBeDamaged = true;
	veh->BlowUpCar(culprit);
	veh->bRenderScorched = true;
	veh->m_fHealth = 0.0f;
	veh->SetStatus(STATUS_WRECKED);
	RecordCarExplosion(veh->GetPosition(), nowMs);
}

void EmitRemoteVehicleBurningParticles(CVehicle *veh, uint32_t nowMs, uint32_t &lastParticleMs)
{
	if(veh == nil || !veh->IsCar() || veh->GetStatus() == STATUS_WRECKED || veh->bRenderScorched)
		return;
	if(veh->m_fHealth <= 0.0f || veh->m_fHealth >= 250.0f)
		return;
	if(nowMs - lastParticleMs < 40u)
		return;
	lastParticleMs = nowMs;

	CAutomobile *car = static_cast<CAutomobile *>(veh);
	CVehicleModelInfo *mi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(car->GetModelIndex()));
	CVector damagePos = (mi != nil) ? mi->m_positions[CAR_POS_HEADLIGHTS] : CVector(0.0f, 1.5f, 0.1f);
	damagePos.y -= 0.45f;
	damagePos = car->GetMatrix() * damagePos;
	damagePos.z += 0.15f;

	CParticle::AddParticle(
		PARTICLE_CARFLAME, damagePos,
		CVector(0.0f, 0.0f, CGeneral::GetRandomNumberInRange(0.015f, 0.09f)),
		nil, 0.9f);
	CVector smokePos = damagePos;
	smokePos.x += CGeneral::GetRandomNumberInRange(-0.5f, 0.5f);
	smokePos.y += CGeneral::GetRandomNumberInRange(-0.5f, 0.5f);
	smokePos.z += CGeneral::GetRandomNumberInRange(0.5f, 2.0f);
	CParticle::AddParticle(PARTICLE_CARFLAME_SMOKE, smokePos, CVector(0.0f, 0.0f, 0.0f));
	CParticle::AddParticle(PARTICLE_ENGINE_SMOKE2, damagePos, CVector(0.0f, 0.0f, 0.0f), nil, 0.5f);
}

CVehicle *SpawnSyncedVehicle(uint16_t modelId, const Vec3 &pos,
                             uint8_t colour1, uint8_t colour2,
                             int8_t extra0, int8_t extra1,
                             bool ambientReplica = true)
{
	ScopedReplicaGuard replicaGuard;
	if(CPools::GetVehiclePool() == nil || CPools::GetVehiclePool()->GetNoOfFreeSpaces() <= 4)
		return nil;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(modelId);
	if(mi == nil || mi->GetModelType() != MITYPE_VEHICLE)
		return nil;
	CVehicleModelInfo *vmi = static_cast<CVehicleModelInfo *>(mi);
	const bool isMissionAir = !ambientReplica &&
		(vmi->m_vehicleType == VEHICLE_TYPE_HELI || vmi->m_vehicleType == VEHICLE_TYPE_PLANE);
	if(vmi->m_vehicleType != VEHICLE_TYPE_CAR && vmi->m_vehicleType != VEHICLE_TYPE_BOAT && !isMissionAir)
		return nil;
	if(!CStreaming::HasModelLoaded(modelId) || mi->GetRwObject() == nil){
		const bool urgentModeVeh = !ambientReplica ||
			modelId == MI_MAFIA || modelId == MI_POLICE || modelId == MI_BANSHEE ||
			modelId == MI_STALLION || modelId == MI_CHEETAH || modelId == MI_PATRIOT || modelId == MI_RHINO;
		CStreaming::RequestModel(modelId, 0);
		if(urgentModeVeh)
			CStreaming::LoadAllRequestedModels(false);
		if(!CStreaming::HasModelLoaded(modelId) || mi->GetRwObject() == nil)
			return nil;
	}
	PrepareVehicleExtrasBeforeSpawn(modelId, extra0, extra1);
	// V3 Self-Limiting Density Invariant:
	// Ambient vehicle replicas MUST be constructed as RANDOM_VEHICLE (so CVehicle::CVehicle
	// increments CCarCtrl::NumRandomCars just like native traffic and prevents 2x city doubling),
	// with bIsLocked = true so local GTA III reapers never delete an active remote replica.
	CVehicle *veh = nil;
	if(vmi->m_vehicleType == VEHICLE_TYPE_BOAT)
		veh = new CBoat(modelId, ambientReplica ? RANDOM_VEHICLE : MISSION_VEHICLE);
	else if(vmi->m_vehicleType == VEHICLE_TYPE_HELI)
		veh = new CHeli(modelId, MISSION_VEHICLE);
	else if(vmi->m_vehicleType == VEHICLE_TYPE_PLANE)
		veh = new CPlane(modelId, MISSION_VEHICLE);
	else
		veh = new CAutomobile(modelId, ambientReplica ? RANDOM_VEHICLE : MISSION_VEHICLE);
	ResetVehicleExtrasAfterSpawn();
	if(veh == nil)
		return nil;
	if(ambientReplica)
		veh->bIsLocked = true;
	ApplyVehicleVisualAppearance(veh, colour1, colour2);
	veh->SetPosition(ClampToSafeWorldSectorBounds(pos));
	veh->SetStatus(STATUS_ABANDONED);
	veh->m_nDoorLock = CARLOCK_UNLOCKED;
	veh->m_bSirenOrAlarm = false;
	CWorld::Add(veh);
	if(isMissionAir){
		// Prevent local flight/heli autopilot from fighting Lead's 6DoF mission aircraft poses,
		// while keeping collision enabled so non-lead rockets/bullets can hit S.A.M. / The Exchange!
		veh->RemoveFromMovingList();
		veh->SetIsStatic(true);
		veh->bUsesCollision = true;
	}
	return veh;
}

void ApplyMultiplayerWorldPolicies(bool active, TrafficDensityMode traffic,
                                   HostTier /*lowestTier*/, uint8_t /*playerCount*/)
{
	const bool keepStoryScripts = active &&
		((gClient && gClient->GetState() == NetClientSession::State::Connected &&
		  gClient->ServerManifest().mode == GameModeId::StoryCoop && gClient->IsLocalScriptLead()) ||
		 (gRole == SessionRole::HostListenServer && gSelectedMode == GameModeId::StoryCoop));
	QuestSetMultiplayerMissionless(active && !keepStoryScripts);
	WorldSession::SetMode(active
		? WorldSession::EngineMode::MultiplayerClient
		: WorldSession::EngineMode::SinglePlayer);
	if(!active){
		QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
		QuestTrafficVisibility::ClearMultiplayerClusterCaps();
		return;
	}
	if(traffic == TrafficDensityMode::Off){
		QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
		QuestTrafficVisibility::ClearMultiplayerClusterCaps();
	}else if(traffic == TrafficDensityMode::Low){
		QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
		QuestTrafficVisibility::SetMultiplayerClusterCaps(true, 6, 12);
	}else{
		// TrafficDensityMode::Normal: Full authentic singleplayer GTA III density!
		// Self-limiting via RANDOM_VEHICLE / CCivilianPed replicas + 160m/200m hysteresis.
		QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
		QuestTrafficVisibility::ClearMultiplayerClusterCaps();
	}
}

struct Re3SpawnQueryState {
	CEntity *ignoreEntity = nil;
	CVector lastLoadedPos{ 0.0f, 0.0f, 0.0f };
	bool hasLoadedPos = false;
};

void Re3EnsureSceneLoaded(const Vec3 &pos, void *user)
{
	auto *st = static_cast<Re3SpawnQueryState *>(user);
	const CVector cpos(pos.x, pos.y, pos.z);
	const eLevelName targetLevel = CTheZones::GetLevelFromPosition(&cpos);
	const bool levelChanged = (targetLevel != CGame::currLevel);
	const bool farFromLast = !st->hasLoadedPos || ((cpos - st->lastLoadedPos).MagnitudeSqr() > 45.0f * 45.0f);
	if(!levelChanged && !farFromLast)
		return;

	CTimer::Suspend();
	if(levelChanged)
		CGame::currLevel = targetLevel;
	CCollision::SortOutCollisionAfterLoad();
	CStreaming::LoadScene(cpos);
	CStreaming::LoadAllRequestedModels(false);
	CTimer::Resume();
	st->lastLoadedPos = cpos;
	st->hasLoadedPos = true;
}

bool Re3FindClosestPedNode(const Vec3 &nearPos, float maxRadius, Vec3 &outNode, void *)
{
	const int32 node = ThePaths.FindNodeClosestToCoors(CVector(nearPos.x, nearPos.y, nearPos.z), PATH_PED, maxRadius);
	if(node < 0)
		return false;
	const CVector p = ThePaths.m_pathNodes[node].GetPosition();
	outNode = { p.x, p.y, p.z };
	return true;
}

bool Re3FindClosestCarNode(const Vec3 &nearPos, float maxRadius, Vec3 &outNode, void *)
{
	const int32 node = ThePaths.FindNodeClosestToCoors(CVector(nearPos.x, nearPos.y, nearPos.z), PATH_CAR, maxRadius);
	if(node < 0)
		return false;
	const CVector p = ThePaths.m_pathNodes[node].GetPosition();
	outNode = { p.x, p.y, p.z };
	return true;
}

bool Re3ProbeGround(float x, float y, float refZ, float &outGroundZ, float &outNormalZ, void *)
{
	const float windows[3][2] = {
		{ refZ + 3.8f,  refZ - 8.0f },  // Street-level window below roofs & El-Train tracks
		{ refZ + 25.0f, refZ - 35.0f }, // Hilly terrain adaptation
		{ 120.0f,       -40.0f }        // Wide fallback
	};
	for(const auto &win : windows){
		CColPoint hit{};
		CEntity *hitEnt = nil;
		if(CWorld::ProcessVerticalLine(
			CVector(x, y, win[0]), win[1], hit, hitEnt,
			/*buildings=*/true, /*vehicles=*/false, /*peds=*/false,
			/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false, nil)){
			outGroundZ = hit.point.z;
			outNormalZ = hit.normal.z;
			return true;
		}
	}
	return false;
}

bool Re3QueryWater(float x, float y, float z, float &outWaterZ, void *)
{
	float waterZ = -1000.0f;
	if(!CWaterLevel::GetWaterLevelNoWaves(x, y, z, &waterZ))
		return false;
	outWaterZ = waterZ;
	return true;
}

bool Re3IsCapsuleClear(const Vec3 &pedCenter, float radius, void *user)
{
	auto *st = static_cast<Re3SpawnQueryState *>(user);
	CEntity *savedIgnore = CWorld::pIgnoreEntity;
	CWorld::pIgnoreEntity = st->ignoreEntity;

	bool clear = true;
	const float zOffsets[3] = { -0.42f, 0.05f, 0.55f };
	for(float dz : zOffsets){
		const CVector p(pedCenter.x, pedCenter.y, pedCenter.z + dz);
		if(CWorld::TestSphereAgainstWorld(
			p, radius, st->ignoreEntity,
			/*buildings=*/true, /*vehicles=*/true, /*peds=*/true,
			/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false) != nil){
			clear = false;
			break;
		}
	}

	if(clear){
		const CVector feet(pedCenter.x, pedCenter.y, pedCenter.z - 0.80f);
		const CVector head(pedCenter.x, pedCenter.y, pedCenter.z + 0.85f);
		if(!CWorld::GetIsLineOfSightClear(feet, head, true, true, false, true, true, false))
			clear = false;
	}

	if(clear){
		const float cz = pedCenter.z + 0.15f;
		const CVector center(pedCenter.x, pedCenter.y, cz);
		const CVector whiskers[4] = {
			CVector(pedCenter.x + 0.48f, pedCenter.y, cz),
			CVector(pedCenter.x - 0.48f, pedCenter.y, cz),
			CVector(pedCenter.x, pedCenter.y + 0.48f, cz),
			CVector(pedCenter.x, pedCenter.y - 0.48f, cz)
		};
		for(const CVector &w : whiskers){
			if(!CWorld::GetIsLineOfSightClear(center, w, true, true, false, true, true, false)){
				clear = false;
				break;
			}
		}
	}

	CWorld::pIgnoreEntity = savedIgnore;
	return clear;
}

bool Re3HasSkyClearance(const Vec3 &pedCenter, float heightMeters, void *user)
{
	auto *st = static_cast<Re3SpawnQueryState *>(user);
	CEntity *savedIgnore = CWorld::pIgnoreEntity;
	CWorld::pIgnoreEntity = st->ignoreEntity;
	const CVector low(pedCenter.x, pedCenter.y, pedCenter.z + 0.40f);
	const CVector high(pedCenter.x, pedCenter.y, pedCenter.z + heightMeters);
	const bool clear = CWorld::GetIsLineOfSightClear(low, high, true, false, false, true, true, false);
	CWorld::pIgnoreEntity = savedIgnore;
	return clear;
}

bool Re3IsNearOtherPed(const Vec3 &pedCenter, float minDistMeters, void *)
{
	const float minSq = minDistMeters * minDistMeters;
	for(const auto &kv : gRemoteProxies){
		CPed *ped = ResolveAvatarProxyPedConst(kv.second);
		if(ped == nil) continue;
		const CVector p = ped->GetPosition();
		const float dx = p.x - pedCenter.x;
		const float dy = p.y - pedCenter.y;
		if(dx * dx + dy * dy < minSq)
			return true;
	}
	return false;
}

SpawnWorldCallbacks MakeRe3SpawnCallbacks(Re3SpawnQueryState &st)
{
	SpawnWorldCallbacks cb{};
	cb.userData = &st;
	cb.ensureSceneLoaded = &Re3EnsureSceneLoaded;
	cb.findClosestPedNode = &Re3FindClosestPedNode;
	cb.findClosestCarNode = &Re3FindClosestCarNode;
	cb.probeGround = &Re3ProbeGround;
	cb.queryWater = &Re3QueryWater;
	cb.isCapsuleClear = &Re3IsCapsuleClear;
	cb.hasSkyClearance = &Re3HasSkyClearance;
	cb.isNearOtherPed = &Re3IsNearOtherPed;
	return cb;
}

void DetachLocalPlayerFromVehicle(CPlayerPed *player)
{
	if(gClient && gClient->LocalVehicleId() != kInvalidEntityId){
		gClient->RequestLeaveVehicleSeat(gClient->LocalVehicleId());
	}
	if(player == nil)
		return;
	if(player->EnteringCar())
		player->QuitEnteringCar();

	const bool hasVehicleState =
		player->bInVehicle ||
		player->m_pMyVehicle != nil ||
		player->m_nPedState == PED_DRIVING ||
		player->m_nPedState == PED_ENTER_CAR ||
		player->m_nPedState == PED_CARJACK ||
		player->m_nPedState == PED_DRAG_FROM_CAR ||
		player->m_nPedState == PED_EXIT_CAR ||
		player->m_nPedState == PED_EXIT_TRAIN;
	if(!hasVehicleState)
		return;

	const bool wasInVehicle = player->bInVehicle;
	CVehicle *veh = player->m_pMyVehicle;
	if(veh != nil){
		if(veh->pDriver == player){
			veh->RemoveDriver();
			veh->SetStatus(STATUS_ABANDONED);
			veh->bEngineOn = false;
			veh->AutoPilot.m_nCarMission = MISSION_NONE;
			veh->AutoPilot.m_nTempAction = TEMPACT_NONE;
			veh->AutoPilot.m_nCruiseSpeed = 0;
		}else{
			veh->RemovePassenger(player);
		}
	}

	player->bInVehicle = false;
	player->m_pMyVehicle = nil;
	if(veh != nil)
		veh->PruneReferences();
	player->bRenderPedInCar = true;
	player->bUsesCollision = true;
	player->RemoveInCarAnims();
	if(player->m_pVehicleAnim != nil){
		player->m_pVehicleAnim->blendDelta = -1000.0f;
		player->m_pVehicleAnim = nil;
	}
	player->ClearObjective();
	player->m_objective = OBJECTIVE_NONE;
	player->m_prevObjective = OBJECTIVE_NONE;
	player->m_carInObjective = nil;
	player->m_pSeekTarget = nil;
	player->SetPedState(PED_IDLE);
	player->SetMoveState(PEDMOVE_STILL);
	player->SetMoveAnim();
	if(wasInVehicle){
		CWorld::Remove(player);
		CWorld::Add(player);
		AudioManager.PlayerJustLeftCar();
	}
}

Vec3 ResolveStreetPointForWaveEnemy(ArenaMapId arena, uint8_t slot, const Vec3 &hint)
{
	Re3SpawnQueryState st{};
	const SpawnWorldCallbacks cb = MakeRe3SpawnCallbacks(st);
	const SpawnResolution res = ResolveSafeStreetSpawn(arena, slot, &hint, 1.0f, cb);
	return res.pedCenterPos;
}

void TeleportLocalPlayerToSafeStreet(ArenaMapId arena,
                                     uint8_t playerSlot,
                                     const Vec3 *optionalHint,
                                     const float *preserveHeadingRad = nullptr)
{
	CPlayerPed *player = FindPlayerPed();
	if(player == nil)
		return;

	// Detach cleanly if player is seated in or transitioning with a vehicle before teleport.
	DetachLocalPlayerFromVehicle(player);

	Re3SpawnQueryState st{};
	st.ignoreEntity = player;
	const SpawnWorldCallbacks cb = MakeRe3SpawnCallbacks(st);
	const float feetOffset = std::max(0.95f, player->GetDistanceFromCentreOfMassToBaseOfModel());
	const SpawnResolution res = ResolveSafeStreetSpawn(arena, playerSlot, optionalHint, feetOffset, cb);

	Re3EnsureSceneLoaded(res.pedCenterPos, &st);
	const CVector dest(res.pedCenterPos.x, res.pedCenterPos.y, res.pedCenterPos.z);
	player->Teleport(dest);
	player->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
	player->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
	player->m_collPoly.valid = false;
	player->m_pCurrentPhysSurface = nil;
	player->m_pCurSurface = nil;
	player->bIsStanding = true;
	player->bWasStanding = true;
	player->bIsInTheAir = false;
	player->bIsLanding = false;
	CStreaming::LoadScene(dest);
	if(preserveHeadingRad != nullptr){
		player->SetHeading(*preserveHeadingRad);
	}else{
		TheCamera.RestoreWithJumpCut();
	}
}

bool IsRoadVehicleEligibleForCoopTeleport(CVehicle *veh)
{
	if(veh == nil)
		return false;
	if((!veh->IsCar() && !veh->IsBike()) || veh->IsTrain() || veh->IsBoat() || veh->IsRealPlane())
		return false;
	if(veh->GetStatus() == STATUS_WRECKED || veh->bRenderScorched || veh->m_fHealth <= 0.0f)
		return false;
	return true;
}

bool IsHideoutGarageType(uint8 garageType)
{
	return garageType == GARAGE_HIDEOUT_ONE ||
	       garageType == GARAGE_HIDEOUT_TWO ||
	       garageType == GARAGE_HIDEOUT_THREE;
}

bool IsPointInsideAnyClosedGarage(const CVector &p, float margin = 1.5f, bool includeOpenNonHideout = false)
{
	if(IsPointInsideJoeyGarageInterior({ p.x, p.y, p.z }, margin))
		return true;
	const uint32 numGar = std::min<uint32>(CGarages::NumGarages, NUM_GARAGES);
	for(uint32 gi = 0u; gi < numGar; ++gi){
		const CGarage &g = CGarages::aGarages[gi];
		const bool isHideout = IsHideoutGarageType(g.m_eGarageType);
		if(isHideout){
			if(g.m_eGarageState == GS_OPENED || g.m_eGarageState == GS_OPENING)
				continue;
		}else if(!includeOpenNonHideout &&
		         (g.m_eGarageState == GS_OPENED || g.m_eGarageState == GS_OPENING)){
			continue;
		}
		const float minX = std::min(g.m_fX1, g.m_fX2) - margin;
		const float maxX = std::max(g.m_fX1, g.m_fX2) + margin;
		const float minY = std::min(g.m_fY1, g.m_fY2) - margin;
		const float maxY = std::max(g.m_fY1, g.m_fY2) + margin;
		const float minZ = std::min(g.m_fZ1, g.m_fZ2) - 1.0f;
		const float maxZ = std::max(g.m_fZ1, g.m_fZ2) + 2.5f;
		if(p.x >= minX && p.x <= maxX &&
		   p.y >= minY && p.y <= maxY &&
		   p.z >= minZ && p.z <= maxZ){
			return true;
		}
	}
	return false;
}

void ResolveVehiclePoolAndNetId(CVehicle *veh, int32 &outPoolRef, uint16_t &outNetId)
{
	outPoolRef = -1;
	outNetId = kInvalidEntityId;
	if(veh == nil)
		return;
	outPoolRef = CPools::GetVehicleRef(veh);
	if(outPoolRef < 0)
		return;
	if(auto it = gVehRefToNetId.find(outPoolRef); it != gVehRefToNetId.end()){
		outNetId = it->second;
	}else if(auto ht = gHostedVehRefToTempId.find(outPoolRef); ht != gHostedVehRefToTempId.end()){
		if(auto h = gHostedByTempId.find(ht->second); h != gHostedByTempId.end())
			outNetId = h->second.netId;
	}
}

CVehicle *ResolveSavedCutsceneVehicle(const CoopPreCutsceneSavedState &st)
{
	if(st.vehNetId != kInvalidEntityId){
		if(CVehicle *v = FindSyncedVehicleByNetId(st.vehNetId))
			return v;
	}
	if(st.vehPoolRef >= 0 && CPools::GetVehiclePool() != nil)
		return CPools::GetVehiclePool()->GetAt(st.vehPoolRef);
	return nil;
}

void ReleaseCutsceneSavedVehiclePin(CoopPreCutsceneSavedState &st)
{
	if(!st.pinnedDespawn)
		return;
	if(CVehicle *v = ResolveSavedCutsceneVehicle(st)){
		v->VehicleCreatedBy = st.prevVehicleCreatedBy;
	}
	st.pinnedDespawn = false;
}

bool SeatLocalPlayerInDriverSeatClean(CPlayerPed *player, CVehicle *veh)
{
	if(player == nil || veh == nil)
		return false;
	if(veh->GetStatus() == STATUS_WRECKED || veh->bRenderScorched || veh->m_fHealth <= 0.0f)
		return false;
	if(veh->pDriver != nil && veh->pDriver != player)
		return false;
	if(IsLocalPlayerPassenger()){
		CVehicle *pv = nil;
		uint8_t ps = 7u;
		GetLocalPassengerVehicleAndSeat(&pv, &ps);
		FinalizePassengerExitNow(pv, gClient ? gClient->LocalVehicleId() : kInvalidEntityId, ps);
	}
	if(player->bInVehicle && player->m_pMyVehicle != veh)
		DetachLocalPlayerFromVehicle(player);

	if(!(player->bInVehicle && player->m_pMyVehicle == veh && veh->pDriver == player)){
		veh->SetStatus(STATUS_ABANDONED);
		veh->m_nDoorLock = CARLOCK_UNLOCKED;
		veh->bEngineOn = true;
		player->m_objective = OBJECTIVE_NONE;
		player->m_prevObjective = OBJECTIVE_NONE;
		player->m_carInObjective = nil;
		player->m_pSeekTarget = nil;
		player->bObjectiveCompleted = false;
		player->SetObjective(OBJECTIVE_ENTER_CAR_AS_DRIVER, veh);
		player->WarpPedIntoCar(veh);
		if(veh->pDriver != player)
			veh->SetDriver(player);
		veh->SetStatus(STATUS_PLAYER);
		veh->bEngineOn = true;
		player->ClearObjective();
		player->m_objective = OBJECTIVE_NONE;
		player->m_prevObjective = OBJECTIVE_NONE;
		player->m_carInObjective = nil;
		player->m_pSeekTarget = nil;
		player->bObjectiveCompleted = false;
	}
	ClaimLocalVehicleIfEligible(veh, true);
	return (player->bInVehicle && player->m_pMyVehicle == veh);
}

// Finds a solid, wall-clear, vehicle-clear ground spot near `leadPos` so joined/regrouping players
// never spawn inside a building wall, vehicle, water, or active cutscene-vehicle obstruction corridor.
CVector FindSafeCoopRegroupSpot(const CVector &leadPos,
                                float leadYawRad,
                                uint8_t slotIndex,
                                const CoopObstructionZone *avoidZone = nullptr)
{
	const CVector safeLead = ClampToSafeWorldSectorBounds({ leadPos.x, leadPos.y, leadPos.z });
	const CVector leadEye(safeLead.x, safeLead.y, safeLead.z + 0.65f);
	const bool leadInsideAvoid =
		(avoidZone != nullptr && IsPointInCoopObstructionZone({ safeLead.x, safeLead.y, safeLead.z }, 0.8f, *avoidZone)) ||
		IsPointInsideAnyClosedGarage(safeLead, 1.5f, true);
	CPlayerPed *localPed = FindPlayerPed();

	auto isSpotClearAndGrounded = [&](const CVector &cand, bool requireLosToLead, CVector &outGrounded) -> bool {
		const CVector c = ClampToSafeWorldSectorBounds({ cand.x, cand.y, cand.z });
		const CVector candEye(c.x, c.y, safeLead.z + 0.65f);
		CColPoint hitPt{};
		CEntity *hitEnt = nil;
		if(requireLosToLead){
			// Reject any offset separated from Lead by a building wall or solid object!
			if(CWorld::ProcessLineOfSight(leadEye, candEye, hitPt, hitEnt, true, false, false, true, false, false, true))
				return false;
		}
		// Probe solid ground near Lead's elevation (reject rooftops / underground voids).
		bool foundGround = false;
		const float gz = CWorld::FindGroundZFor3DCoord(c.x, c.y, safeLead.z + 2.2f, &foundGround);
		const float maxZDiff = requireLosToLead ? 1.8f : 4.0f;
		if(!foundGround || !std::isfinite(gz) || std::fabs((gz + 1.0f) - safeLead.z) > maxZDiff)
			return false;
		float waterZ = -1000.0f;
		if(CWaterLevel::GetWaterLevelNoWaves(c.x, c.y, gz + 0.5f, &waterZ) && gz <= waterZ + 0.35f)
			return false;
		const CVector gPos(c.x, c.y, gz + 1.0f);
		if(avoidZone != nullptr && IsPointInCoopObstructionZone({ gPos.x, gPos.y, gPos.z }, 1.15f, *avoidZone))
			return false;
		if(IsPointInsideAnyClosedGarage(gPos, 1.5f, true))
			return false;
		// Verify vertical headroom and reject spawning inside vehicles, buildings, or solid props.
		if(CWorld::ProcessLineOfSight(CVector(gPos.x, gPos.y, gz + 0.25f),
		                              CVector(gPos.x, gPos.y, gz + 1.75f),
		                              hitPt, hitEnt, true, true, false, true, false, false, true))
			return false;
		CEntity *savedIgnore = CWorld::pIgnoreEntity;
		CWorld::pIgnoreEntity = localPed;
		const bool sphereBlocked = (CWorld::TestSphereAgainstWorld(
			CVector(gPos.x, gPos.y, gz + 0.95f), 0.65f, localPed,
			/*buildings=*/true, /*vehicles=*/true, /*peds=*/false,
			/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false) != nil);
		CWorld::pIgnoreEntity = savedIgnore;
		if(sphereBlocked)
			return false;
		if(requireLosToLead){
			// Re-check LOS at the actual grounded height.
			if(CWorld::ProcessLineOfSight(leadEye, CVector(gPos.x, gPos.y, gz + 1.15f),
			                              hitPt, hitEnt, true, false, false, true, false, false, true))
				return false;
		}
		outGrounded = gPos;
		return true;
	};

	const Vec3 pref = ComputeCrewRegroupOffsetPos({ safeLead.x, safeLead.y, safeLead.z }, leadYawRad, slotIndex);
	CVector grounded{};
	if(!leadInsideAvoid && isSpotClearAndGrounded(CVector(pref.x, pref.y, pref.z), true, grounded))
		return grounded;

	if(!leadInsideAvoid){
		static constexpr float kTightRadii[] = { 1.35f, 2.0f, 2.8f, 4.2f };
		for(float rad : kTightRadii){
			for(int k = 0; k < 8; ++k){
				const float ang = leadYawRad + (static_cast<float>((k + slotIndex) % 8) * (kTwoPi / 8.0f));
				const CVector cand(safeLead.x + std::cos(ang) * rad, safeLead.y + std::sin(ang) * rad, safeLead.z);
				if(isSpotClearAndGrounded(cand, true, grounded))
					return grounded;
			}
		}
	}

	// Wider clear-spot search (also handles Lead inside a garage/obstruction corridor like Joey's garage).
	static constexpr float kWideRadii[] = { 5.0f, 9.0f, 13.5f, 18.0f, 24.0f, 30.0f };
	for(float rad : kWideRadii){
		for(int k = 0; k < 12; ++k){
			const float ang = leadYawRad + (static_cast<float>((k + slotIndex * 3u) % 12u) * (kTwoPi / 12.0f));
			const CVector cand(safeLead.x + std::cos(ang) * rad, safeLead.y + std::sin(ang) * rad, safeLead.z);
			if(isSpotClearAndGrounded(cand, false, grounded))
				return grounded;
		}
	}
	// Narrow doorway/alley fallback: stand on Lead's own verified valid position.
	return safeLead;
}

void SpawnLocalPlayerNearCoopLead(uint8_t localPid,
                                  const Vec3 &leadPos,
                                  float leadYawRad,
                                  const CoopObstructionZone *avoidZone = nullptr)
{
	CPlayerPed *player = FindPlayerPed();
	if(player == nil)
		return;
	if(IsLocalPlayerPassenger()){
		CVehicle *pv = nil;
		uint8_t ps = 7u;
		GetLocalPassengerVehicleAndSeat(&pv, &ps);
		FinalizePassengerExitNow(pv, gClient ? gClient->LocalVehicleId() : kInvalidEntityId, ps);
	}
	DetachLocalPlayerFromVehicle(player);

	CVector leadTarget = ClampToSafeWorldSectorBounds(leadPos);

	// Ensure target island collision is loaded before probing ground Z & building walls (supports Staunton & Shoreside!).
	const eLevelName targetLevel = CTheZones::GetLevelFromPosition(&leadTarget);
	if(targetLevel != CGame::currLevel){
		CTimer::Suspend();
		CGame::currLevel = targetLevel;
		CCollision::SortOutCollisionAfterLoad();
		CStreaming::LoadScene(leadTarget);
		CStreaming::LoadAllRequestedModels(false);
		CTimer::Resume();
	}else{
		CStreaming::LoadScene(leadTarget);
	}

	const CVector safeSpot = FindSafeCoopRegroupSpot(
		leadTarget, leadYawRad, static_cast<uint8_t>((localPid % 3u) + 1u), avoidZone);
	CVector target = safeSpot;

	bool foundGround = false;
	const float gz = CWorld::FindGroundZFor3DCoord(target.x, target.y, target.z + 3.0f, &foundGround);
	float waterZ = -1000.0f;
	const bool hasWater = CWaterLevel::GetWaterLevelNoWaves(target.x, target.y, target.z, &waterZ);
	const bool aboveWater = (!hasWater || gz > waterZ + 0.35f);
	const bool clearOfAvoid = (avoidZone == nullptr ||
		!IsPointInCoopObstructionZone({ target.x, target.y, gz + 1.0f }, 1.0f, *avoidZone));
	const float feetOffset = std::max(0.95f, player->GetDistanceFromCentreOfMassToBaseOfModel());
	if(foundGround && std::isfinite(gz) && aboveWater && clearOfAvoid && std::fabs(gz - leadPos.z) <= 6.0f){
		target.z = gz + feetOffset;
		player->Teleport(target);
		player->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		player->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
		player->m_collPoly.valid = false;
		player->m_pCurrentPhysSurface = nil;
		player->m_pCurSurface = nil;
		player->bIsStanding = true;
		player->bWasStanding = true;
		player->bIsInTheAir = false;
		player->bIsLanding = false;
		player->m_fRotationCur = leadYawRad;
		player->m_fRotationDest = leadYawRad;
		player->SetHeading(leadYawRad);
		CStreaming::LoadScene(target);
		TheCamera.Fade(0.0f, FADE_IN);
		TheCamera.RestoreWithJumpCut();
		return;
	}
	// Fallback (e.g. host is in water, mid-air, or narrow interior): spawn on nearest safe street beside host
	// while keeping clear of any active obstruction zone.
	Vec3 streetHint = leadPos;
	if(avoidZone != nullptr && avoidZone->active &&
	   IsPointInCoopObstructionZone(streetHint, 2.0f, *avoidZone)){
		const float sideSign = ((localPid & 1u) == 0u) ? 1.0f : -1.0f;
		const float sideDist = avoidZone->halfWidth + 8.0f;
		streetHint.x = avoidZone->center.x + avoidZone->forwardY * sideDist * sideSign;
		streetHint.y = avoidZone->center.y - avoidZone->forwardX * sideDist * sideSign;
	}
	TeleportLocalPlayerToSafeStreet(ArenaMapId::LibertyCity, localPid, &streetHint, &leadYawRad);
}

// Attempts to teleport a player's driven road vehicle (car/bike) into a verified, unoccupied,
// open-sky, above-water PATH_CAR road lane within 65 m & +-18 m Z of targetPos, strictly outside
// any closed garage or active cutscene-vehicle obstruction zone. Returns false if no road is
// close-by or no clear slot fits, so callers can cleanly fall back to on-foot teleport.
bool TryTeleportDrivenVehicleToSafeRoadNearTarget(CPlayerPed *player,
                                                  CVehicle *veh,
                                                  const Vec3 &targetPos,
                                                  float targetYawRad,
                                                  uint8_t localPid,
                                                  const CoopObstructionZone *avoidZone = nullptr)
{
	if(player == nil || !IsRoadVehicleEligibleForCoopTeleport(veh))
		return false;
	if(veh->pDriver != nil && veh->pDriver != player)
		return false;

	Re3SpawnQueryState st{};
	st.ignoreEntity = veh;
	Re3EnsureSceneLoaded(targetPos, &st);

	constexpr float kMaxRoadDist = kCoopVehicleRoadSearchRadiusMeters;
	constexpr float kMaxRoadDistSq = kMaxRoadDist * kMaxRoadDist;
	constexpr float kMaxHeightDelta = kCoopVehicleRoadMaxHeightDeltaMeters;

	// Gather unique candidate PATH_CAR nodes around targetPos, rotated deterministically by localPid
	// so multiple distant teammates arriving together pick distinct spots rather than colliding.
	std::vector<int32> candidateNodes;
	candidateNodes.reserve(24);
	auto addNodeForProbe = [&](const Vec3 &probe) {
		const int32 node = ThePaths.FindNodeClosestToCoors(
			CVector(probe.x, probe.y, probe.z), PATH_CAR, kMaxRoadDist, false, false);
		if(node < 0 || node >= ThePaths.m_numPathNodes)
			return;
		if(std::find(candidateNodes.begin(), candidateNodes.end(), node) != candidateNodes.end())
			return;
		const CVector np = ThePaths.m_pathNodes[node].GetPosition();
		const float dx = np.x - targetPos.x;
		const float dy = np.y - targetPos.y;
		if(dx * dx + dy * dy > kMaxRoadDistSq)
			return;
		if(std::fabs(np.z - targetPos.z) > kMaxHeightDelta)
			return;
		candidateNodes.push_back(node);
	};

	addNodeForProbe(targetPos);
	static constexpr float kProbeRings[] = { 18.0f, 36.0f, 54.0f };
	for(size_t ri = 0; ri < 3u; ++ri){
		const int steps = (ri == 0u) ? 6 : 8;
		const float baseAng = static_cast<float>(localPid) * (kTwoPi / static_cast<float>(steps));
		for(int k = 0; k < steps; ++k){
			const float ang = baseAng + (static_cast<float>(k) / static_cast<float>(steps)) * kTwoPi;
			addNodeForProbe({
				targetPos.x + std::cos(ang) * kProbeRings[ri],
				targetPos.y + std::sin(ang) * kProbeRings[ri],
				targetPos.z
			});
		}
	}
	if(candidateNodes.empty())
		return false;

	// Prefer closer road nodes first while preserving per-player deterministic tie order.
	std::sort(candidateNodes.begin(), candidateNodes.end(), [&](int32 a, int32 b) {
		const CVector pa = ThePaths.m_pathNodes[a].GetPosition();
		const CVector pb = ThePaths.m_pathNodes[b].GetPosition();
		const float da = (pa.x - targetPos.x) * (pa.x - targetPos.x) + (pa.y - targetPos.y) * (pa.y - targetPos.y);
		const float db = (pb.x - targetPos.x) * (pb.x - targetPos.x) + (pb.y - targetPos.y) * (pb.y - targetPos.y);
		return da < db;
	});

	auto computeRoadYaw = [&](int32 nodeIdx, const CVector &nodePos) -> float {
		static constexpr float kDirProbes[4][2] = {
			{ 14.0f, 0.0f }, { -14.0f, 0.0f }, { 0.0f, 14.0f }, { 0.0f, -14.0f }
		};
		float bestD2 = 28.0f * 28.0f;
		float bestYaw = targetYawRad;
		for(const auto &dp : kDirProbes){
			const int32 nb = ThePaths.FindNodeClosestToCoors(
				CVector(nodePos.x + dp[0], nodePos.y + dp[1], nodePos.z), PATH_CAR, 26.0f, false, false);
			if(nb < 0 || nb >= ThePaths.m_numPathNodes || nb == nodeIdx)
				continue;
			const CVector nbp = ThePaths.m_pathNodes[nb].GetPosition();
			if(std::fabs(nbp.z - nodePos.z) > 4.0f)
				continue;
			const float dx = nbp.x - nodePos.x;
			const float dy = nbp.y - nodePos.y;
			const float d2 = dx * dx + dy * dy;
			if(d2 >= 4.0f && d2 < bestD2){
				bestD2 = d2;
				bestYaw = std::atan2(-dx, dy);
			}
		}
		return bestYaw;
	};

	const float baseOffset = std::max(0.75f, veh->GetDistanceFromCentreOfMassToBaseOfModel());
	static constexpr float kLaneOffsets[][2] = {
		{  0.0f,  0.0f }, {  8.0f,  0.0f }, { -8.0f,  0.0f },
		{  0.0f,  3.2f }, {  0.0f, -3.2f },
		{ 15.0f,  0.0f }, {-15.0f,  0.0f },
		{  8.0f,  3.2f }, { -8.0f, -3.2f }
	};
	constexpr size_t kNumOffsets = sizeof(kLaneOffsets) / sizeof(kLaneOffsets[0]);
	const size_t startOffsetIdx = static_cast<size_t>(localPid % kNumOffsets);

	for(int32 nodeIdx : candidateNodes){
		const CVector nodePos = ThePaths.m_pathNodes[nodeIdx].GetPosition();
		Re3EnsureSceneLoaded({ nodePos.x, nodePos.y, nodePos.z }, &st);
		const float roadYaw = computeRoadYaw(nodeIdx, nodePos);
		const float fwdX = -std::sin(roadYaw);
		const float fwdY = std::cos(roadYaw);
		const float rightX = fwdY;
		const float rightY = -fwdX;

		for(size_t oi = 0; oi < kNumOffsets; ++oi){
			const auto &off = kLaneOffsets[(startOffsetIdx + oi) % kNumOffsets];
			const float rx = nodePos.x + fwdX * off[0] + rightX * off[1];
			const float ry = nodePos.y + fwdY * off[0] + rightY * off[1];
			const float dtx = rx - targetPos.x;
			const float dty = ry - targetPos.y;
			if(dtx * dtx + dty * dty > kMaxRoadDistSq)
				continue;

			float groundZ = nodePos.z;
			float normalZ = 1.0f;
			if(!Re3ProbeGround(rx, ry, nodePos.z, groundZ, normalZ, &st) || normalZ < 0.72f)
				continue;
			if(std::fabs(groundZ - nodePos.z) > 3.5f || std::fabs(groundZ - targetPos.z) > kMaxHeightDelta)
				continue;

			float waterZ = -1000.0f;
			if(Re3QueryWater(rx, ry, groundZ + 0.5f, waterZ, &st) && groundZ <= waterZ + 0.50f)
				continue;

			if(!Re3HasSkyClearance({ rx, ry, groundZ + 0.5f }, 4.2f, &st))
				continue;

			const CVector checkPos(rx, ry, groundZ + 1.0f);
			if(avoidZone != nullptr && IsPointInCoopObstructionZone({ rx, ry, groundZ + 1.0f }, 2.8f, *avoidZone))
				continue;
			if(IsPointInsideAnyClosedGarage(checkPos, 2.5f, true))
				continue;
			if(IsVehicleSpotOccupied(checkPos, 6.0f, veh))
				continue;
			if(Re3IsNearOtherPed({ rx, ry, groundZ + 1.0f }, 3.2f, &st))
				continue;

			CEntity *savedIgnore = CWorld::pIgnoreEntity;
			CWorld::pIgnoreEntity = veh;
			const bool clear = (CWorld::TestSphereAgainstWorld(
				CVector(rx, ry, groundZ + 1.35f), 2.25f, veh,
				/*buildings=*/true, /*vehicles=*/true, /*peds=*/false,
				/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false) == nil);
			CWorld::pIgnoreEntity = savedIgnore;
			if(!clear)
				continue;

			const CVector dest = ClampToSafeWorldSectorBounds({ rx, ry, groundZ + baseOffset + 0.08f });
			Re3EnsureSceneLoaded({ dest.x, dest.y, dest.z }, &st);
			veh->Teleport(dest);
			CWorld::Remove(veh);
			veh->SetPosition(dest);
			veh->SetOrientation(0.0f, 0.0f, roadYaw);
			veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			veh->m_vecMoveFriction = CVector(0.0f, 0.0f, 0.0f);
			veh->m_vecTurnFriction = CVector(0.0f, 0.0f, 0.0f);
			veh->GetMatrix().UpdateRW();
			veh->UpdateRwFrame();
			veh->m_pCurGroundEntity = nil;
			CWorld::Add(veh);

			if(player->bInVehicle && player->m_pMyVehicle == veh && veh->pDriver == player){
				player->SetPosition(dest);
				player->m_pCurSurface = nil;
				player->m_pCurrentPhysSurface = nil;
				player->SetMoveSpeed(0.0f, 0.0f, 0.0f);
				player->SetTurnSpeed(0.0f, 0.0f, 0.0f);
				player->SetHeading(roadYaw);
				ClaimLocalVehicleIfEligible(veh, true);
			}else{
				if(!SeatLocalPlayerInDriverSeatClean(player, veh))
					return false;
			}
			CStreaming::LoadScene(dest);
			TheCamera.Fade(0.0f, FADE_IN);
			TheCamera.RestoreWithJumpCut();
			return true;
		}
	}
	return false;
}

// Snaps a vehicle spawn anchor strictly onto a ground-level asphalt PATH_CAR road lane
// (never parks, sidewalks, or overhead El-Train / subway tracks!).
Vec3 SnapVehicleToRoadLane(const Vec3 &hint)
{
	CVector pos(hint.x, hint.y, hint.z);
	CStreaming::LoadScene(pos);
	const int32 carNode = ThePaths.FindNodeClosestToCoors(pos, PATH_CAR, 65.0f, false, false);
	if(carNode >= 0 && carNode < ThePaths.m_numPathNodes){
		pos = ThePaths.m_pathNodes[carNode].GetPosition();
	}
	pos.z = FindSafeRoadGroundZ(pos.x, pos.y, pos.z);
	return { pos.x, pos.y, pos.z };
}

// Resolves all 8 arena weapon/health/armour pickups onto verified outdoor open-sky street positions
// (NEVER inside hollow buildings!) and guarantees >= 18 m separation from ALL objective markers
// (Stash drop/briefcases, CTF bases/flags, Rat Race beacon, all 5 Domination zones) & >= 14 m from each other!
void ResolveOpenSkySeparatedPickups(ArenaMapId arena, const ObjectiveStateSnapshot *os)
{
	std::vector<Vec3> avoidZones;
	if(os != nullptr){
		switch(os->mode){
		case GameModeId::FenTy4_StashTheCash:
			avoidZones.push_back(os->stashZonePos);
			for(const Vec3 &cp : os->cashPositions) avoidZones.push_back(cp);
			break;
		case GameModeId::FenTy5_CaptureTheFlag:
			avoidZones.push_back(os->basePos[0]);
			avoidZones.push_back(os->basePos[1]);
			avoidZones.push_back(os->flagPos[0]);
			avoidZones.push_back(os->flagPos[1]);
			break;
		case GameModeId::FenTy6_RatRace:
			avoidZones.push_back(os->ratPos);
			break;
		case GameModeId::FenTy7_Domination:
			for(const Vec3 &zp : os->domZonePos) avoidZones.push_back(zp);
			break;
		default:
			break;
		}
	}

	constexpr float kMinObjectiveSepSq = 18.0f * 18.0f;
	constexpr float kMinPickupSepSq = 14.0f * 14.0f;
	std::vector<Vec3> placed;
	placed.reserve(8);

	Re3SpawnQueryState st{};
	const SpawnWorldCallbacks cb = MakeRe3SpawnCallbacks(st);
	const ArenaBounds bounds = GetArenaBounds(arena);

	auto isWellSeparated = [&](const Vec3 &p) -> bool {
		for(const Vec3 &az : avoidZones){
			const float dx = p.x - az.x;
			const float dy = p.y - az.y;
			if(dx * dx + dy * dy < kMinObjectiveSepSq)
				return false;
		}
		for(const Vec3 &pp : placed){
			const float dx = p.x - pp.x;
			const float dy = p.y - pp.y;
			if(dx * dx + dy * dy < kMinPickupSepSq)
				return false;
		}
		return true;
	};

	const auto rawSlots = gPickups.Slots();
	for(const auto &slot : rawSlots){
		Vec3 chosen = slot.position;
		bool foundIdeal = false;
		// Try the curated hint first, then spiral out across outdoor street points until open-sky & clear of all objectives!
		static constexpr float kSpiralR[] = { 0.0f, 24.0f, 40.0f, 58.0f, 82.0f };
		for(float rad : kSpiralR){
			const int steps = (rad <= 0.1f) ? 1 : 8;
			for(int k = 0; k < steps; ++k){
				const float ang = (static_cast<float>(k) / static_cast<float>(steps)) * kTwoPi +
					static_cast<float>(slot.pickupId) * 0.785398f;
				Vec3 hint{
					slot.position.x + std::cos(ang) * rad,
					slot.position.y + std::sin(ang) * rad,
					slot.position.z
				};
				if(!bounds.openWorld && !bounds.ContainsXY(hint.x, hint.y, 14.0f))
					continue;
				const SpawnResolution res = ResolveSafeStreetSpawn(arena, slot.pickupId, &hint, 1.0f, cb);
				if(!res.valid || !res.openSky)
					continue;
				const Vec3 cand{ res.pedCenterPos.x, res.pedCenterPos.y, res.groundZ };
				if(isWellSeparated(cand)){
					chosen = cand;
					foundIdeal = true;
					break;
				}
			}
			if(foundIdeal)
				break;
		}
		if(!foundIdeal){
			const SpawnResolution res = ResolveSafeStreetSpawn(arena, slot.pickupId, &slot.position, 1.0f, cb);
			if(res.valid)
				chosen = { res.pedCenterPos.x, res.pedCenterPos.y, res.groundZ };
		}
		gPickups.SetSlotPosition(slot.pickupId, chosen);
		placed.push_back(chosen);
	}
}

void EraseHostedRecordByTempId(uint32_t tempId, bool releaseOnServer);

void CleanupPreviousRoundCrewVehicle()
{
	if(gLastSpawnedCrewVehRef < 0)
		return;
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(vPool != nil){
		if(CVehicle *oldVeh = vPool->GetAt(gLastSpawnedCrewVehRef)){
			if(auto htIt = gHostedVehRefToTempId.find(gLastSpawnedCrewVehRef); htIt != gHostedVehRefToTempId.end()){
				EraseHostedRecordByTempId(htIt->second, true);
			}
			if(oldVeh->pDriver == nil && oldVeh->m_nNumPassengers == 0){
				CCarCtrl::RemoveFromInterestingVehicleList(oldVeh);
				CWorld::Remove(oldVeh);
				delete oldVeh;
			}
		}
	}
	gLastSpawnedCrewVehRef = -1;
}

void SpawnLocalPlayerForMode(GameModeId mode, ArenaMapId arena, uint8_t localPid, uint8_t localTeamId)
{
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil)
		return;

	gPendingCrewPassengerModel = 0;
	gPendingCrewPassengerSeat = 7;
	gPendingCrewPassengerUntilMs = 0;
	gRaceWreckRespawnAtMs = 0;
	gRaceFlippedSinceMs = 0;

	const bool inStagingWait = gClient &&
		(gClient->CurrentMatchState().phase == MatchPhase::WaitingForTeams);

	if(mode == GameModeId::GtaRace && gClient){
		const auto &os = gClient->CurrentObjectiveState();
		// Compact active-racer grid slot (0..N-1) so players with sparse IDs (e.g. P0 & P4) line up
		// side-by-side on Row 0 instead of leaving empty grid rows between them!
		std::vector<uint8_t> activeRacers;
		for(const auto &row : gClient->LastScoreboard())
			activeRacers.push_back(row.playerId);
		if(std::find(activeRacers.begin(), activeRacers.end(), localPid) == activeRacers.end())
			activeRacers.push_back(localPid);
		std::sort(activeRacers.begin(), activeRacers.end());
		uint8_t gridSlot = 0u;
		for(size_t i = 0; i < activeRacers.size(); ++i){
			if(activeRacers[i] == localPid){ gridSlot = static_cast<uint8_t>(i); break; }
		}
		Vec3 gridPos{};
		float gridHeading = 0.0f;
		ComputeRaceGridStart(os, gridSlot, gridPos, gridHeading);
		// Snap the race grid directly to asphalt PATH_CAR road lanes (never parks or sidewalks).
		const Vec3 cp0Road = SnapVehicleToRoadLane(os.checkpoints[0]);
		const float fwdX = -std::sin(gridHeading);
		const float fwdY = std::cos(gridHeading);
		const float rightX = fwdY;
		const float rightY = -fwdX;
		const int row = static_cast<int>(gridSlot / 2u);
		const float lane = (gridSlot % 2u == 0u) ? -2.1f : 2.1f;
		const float backDist = 10.0f + static_cast<float>(row) * 7.2f;
		Vec3 roadSlot{
			cp0Road.x - fwdX * backDist + rightX * lane,
			cp0Road.y - fwdY * backDist + rightY * lane,
			cp0Road.z
		};
		const Vec3 snappedRoad = SnapVehicleToRoadLane(roadSlot);
		// Keep lateral lane separation if multiple racers snapped onto the same road node.
		roadSlot = { snappedRoad.x + rightX * (lane * 0.65f), snappedRoad.y + rightY * (lane * 0.65f), snappedRoad.z };

		DetachLocalPlayerFromVehicle(localPed);
		CleanupPreviousRoundCrewVehicle();
		const CVector dest(roadSlot.x, roadSlot.y, roadSlot.z + 0.5f);
		CStreaming::LoadScene(dest);
		localPed->Teleport(dest);
		localPed->SetHeading(gridHeading);
		GrantModeStarterLoadout(mode, localTeamId, localPed, false);
		if(!inStagingWait){
			// 2-wide GTA Race grid lanes are spaced ~4.2 m laterally; keep 3.6 m clearance so staggered cars never stack.
			if(CAutomobile *car = SpawnModeStarterVehicleNearby(localPed, ActiveSessionRaceVehicleModel(), true, &roadSlot, &gridHeading, 3.6f))
				gLastSpawnedCrewVehRef = CPools::GetVehicleRef(car);
		}
		return;
	}

	if(mode == GameModeId::CopsAndCrooks && gClient){
		const auto &os = gClient->CurrentObjectiveState();
		const auto baseSeeds = GetArenaTeamBaseSeeds(arena, localTeamId);
		const bool isCopTeam = ((localTeamId % 2u) == 1u);
		const Vec3 scenarioSpawn = isCopTeam ? os.copsSpawnPos : os.crooksSpawnPos;
		const bool hasScenarioSpawn = (scenarioSpawn.x != 0.0f || scenarioSpawn.y != 0.0f);
		// Crooks start at Point A facing toward the midpoint/getaway; Cops start at the midpoint facing toward Point A!
		const Vec3 aimTarget = isCopTeam ? os.crooksSpawnPos : os.getawayPos;
		uint8_t crewCarIdx = 0u;
		uint8_t assignedSeat = 0u;
		bool foundAssign = false;
		for(const auto &ca : os.crewAssignments){
			if(ca.playerId == localPid){
				crewCarIdx = ca.crewCarIndex;
				assignedSeat = ca.seatIndex;
				foundAssign = true;
				break;
			}
		}
		if(!foundAssign){
			// Safe fallback if crewAssignments hasn't arrived yet: Boss & Captain ride passenger when team has 2+ players.
			const auto &ms = gClient->CurrentMatchState();
			const uint8_t myTeamCount = isCopTeam ? ms.team1Count : ms.team0Count;
			if(myTeamCount >= 2u && (localPid == os.bossPlayerId || localPid == os.captainPlayerId))
				assignedSeat = 1u;
		}
		const Vec3 teamRoad = SnapVehicleToRoadLane(hasScenarioSpawn ? scenarioSpawn : baseSeeds[0]);
		float spawnHeading = 0.0f;
		const float aimDx = aimTarget.x - teamRoad.x;
		const float aimDy = aimTarget.y - teamRoad.y;
		if(aimDx * aimDx + aimDy * aimDy > 4.0f)
			spawnHeading = std::atan2(-aimDx, aimDy);
		Vec3 crewPos = teamRoad;
		if(crewCarIdx > 0u){
			// Space overflow crew cars (>4 teammates per team) cleanly >= 20 m behind Car #0 along the road.
			const float fwdX = -std::sin(spawnHeading);
			const float fwdY = std::cos(spawnHeading);
			const float distM = static_cast<float>(crewCarIdx) * 22.0f;
			const Vec3 rawOverflow{ teamRoad.x - fwdX * distM, teamRoad.y - fwdY * distM, teamRoad.z };
			const Vec3 snappedOverflow = SnapVehicleToRoadLane(rawOverflow);
			const float sepSq = (snappedOverflow.x - teamRoad.x) * (snappedOverflow.x - teamRoad.x) +
			                    (snappedOverflow.y - teamRoad.y) * (snappedOverflow.y - teamRoad.y);
			crewPos = (sepSq >= 12.0f * 12.0f) ? snappedOverflow : rawOverflow;
		}

		if(inStagingWait){
			TeleportLocalPlayerToSafeStreet(arena, localPid, &crewPos, &spawnHeading);
			GrantModeStarterLoadout(mode, localTeamId, localPed, false);
			return;
		}

		const int32 crewModel = isCopTeam ? MI_POLICE : MI_MAFIA;
		const uint16_t curRound = std::max<uint16_t>(1u, os.roundNumber);
		DetachLocalPlayerFromVehicle(localPed);
		CleanupPreviousRoundCrewVehicle();
		if(assignedSeat == 0u){
			// Designated Crew Driver spawns the shared 4-door crew vehicle ONCE per round with >= 8.5 m clearance!
			const CVector dest(crewPos.x, crewPos.y, crewPos.z + 0.5f);
			CStreaming::LoadScene(dest);
			localPed->Teleport(dest);
			localPed->SetHeading(spawnHeading);
			GrantModeStarterLoadout(mode, localTeamId, localPed, false);
			if(gCrewCarSpawnedForRound != curRound){
				if(CAutomobile *car = SpawnModeStarterVehicleNearby(localPed, crewModel, true, &crewPos, &spawnHeading, 8.5f)){
					gLastSpawnedCrewVehRef = CPools::GetVehicleRef(car);
					gCrewCarSpawnedForRound = curRound;
					if(crewModel == MI_POLICE)
						car->m_bSirenOrAlarm = true;
				}
			}
		}else{
			// Crew Passenger (THE BOSS in Seat 1 of Crooks Car #0 / POLICE CAPTAIN in Seat 1 of Cops Car #0)
			// spawns beside their assigned crew car and automatically seats inside during Countdown!
			const Vec3 sidePos{ crewPos.x + 2.4f, crewPos.y, crewPos.z };
			TeleportLocalPlayerToSafeStreet(arena, localPid, &sidePos, nullptr);
			GrantModeStarterLoadout(mode, localTeamId, localPed, false);
			gPendingCrewPassengerModel = crewModel;
			gPendingCrewPassengerSeat = std::clamp<uint8_t>(assignedSeat, 1u, 3u);
			gPendingCrewPassengerUntilMs = SessionClockMs() + 10000u;
			gLastCrewSeatReqMs = 0u;
		}
		return;
	}

	if(mode == GameModeId::WaveSurvival){
		std::vector<Vec3> aliveTeammates;
		for(const auto &kv : gRemoteProxies){
			if((kv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0)
				aliveTeammates.push_back(kv.second.lastSampled.rootPos);
		}
		const Vec3 squadSeed = SelectWaveSurvivalSquadSpawn(
			arena, localPid, aliveTeammates, SessionClockMs() ^ (static_cast<uint32_t>(localPid) * 997u));
		TeleportLocalPlayerToSafeStreet(arena, localPid, &squadSeed, nullptr);
		GrantModeStarterLoadout(mode, localTeamId, localPed, false);
		return;
	}

	if(IsPvpCombatMode(mode) && IsTeamGameMode(mode)){
		// TDM starts teams together at opposite bases on the very first match/round spawn;
		// CTF & Domination start teams at their opposite perimeter bases.
		Vec3 teamHint{};
		if(mode == GameModeId::FenTy5_CaptureTheFlag && gClient){
			teamHint = gClient->CurrentObjectiveState().basePos[localTeamId % 2u];
		}else{
			const auto baseSeeds = GetArenaTeamBaseSeeds(arena, localTeamId);
			teamHint = baseSeeds[localPid % baseSeeds.size()];
		}
		TeleportLocalPlayerToSafeStreet(arena, localPid, &teamHint, nullptr);
		GrantModeStarterLoadout(mode, localTeamId, localPed, !inStagingWait);
		return;
	}

	if(IsPvpCombatMode(mode)){
		// Deathmatch, Stash the Cash, and Rat Race: heavily randomized open-street spawn >= 35 m from others!
		std::vector<Vec3> oppPos;
		for(const auto &kv : gRemoteProxies){
			if((kv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0)
				oppPos.push_back(kv.second.lastSampled.rootPos);
		}
		const uint32_t entropy = SessionClockMs() ^ (static_cast<uint32_t>(localPid) * 7919u) ^
			static_cast<uint32_t>(gClient ? gClient->CurrentMatchState().roundNumber * 3571u : 0u);
		const Vec3 bestSeed = SelectBestFreeForAllSpawnSeed(arena, localPid, oppPos, entropy, 35.0f);
		TeleportLocalPlayerToSafeStreet(arena, localPid, &bestSeed, nullptr);
		GrantModeStarterLoadout(mode, localTeamId, localPed, !inStagingWait);
		return;
	}

	TeleportLocalPlayerToSafeStreet(arena, localPid, nullptr, nullptr);
	GrantModeStarterLoadout(mode, localTeamId, localPed, true);
}

bool PullDrivenVehicleBackInsideArena(CPlayerPed *player,
                                      CVehicle *veh,
                                      ArenaMapId arena,
                                      const Vec3 &inwardHint)
{
	if(player == nil || veh == nil || veh->pDriver != player)
		return false;
	if((!veh->IsCar() && !veh->IsBike()) || veh->IsTrain() || veh->IsBoat() || veh->IsRealPlane())
		return false;

	const ArenaBounds bounds = GetArenaBounds(arena);
	const auto seeds = GetArenaStreetSeeds(arena);

	std::vector<Vec3> candidateSeeds;
	candidateSeeds.reserve(seeds.size() + 1);
	if(std::isfinite(inwardHint.x) && std::isfinite(inwardHint.y) && std::isfinite(inwardHint.z)){
		Vec3 clamped = inwardHint;
		if(!bounds.openWorld){
			if(bounds.useBox){
				clamped.x = std::clamp(clamped.x, bounds.minX + 24.0f, bounds.maxX - 24.0f);
				clamped.y = std::clamp(clamped.y, bounds.minY + 24.0f, bounds.maxY - 24.0f);
			}else{
				const float dx = clamped.x - bounds.centerX;
				const float dy = clamped.y - bounds.centerY;
				const float dist = std::sqrt(dx * dx + dy * dy);
				const float safeR = std::max(10.0f, bounds.radiusMeters * 0.85f);
				if(dist > safeR && dist > 1e-4f){
					const float s = safeR / dist;
					clamped.x = bounds.centerX + dx * s;
					clamped.y = bounds.centerY + dy * s;
				}
			}
		}
		candidateSeeds.push_back(clamped);
	}
	for(const Vec3 &s : seeds)
		candidateSeeds.push_back(s);

	Re3SpawnQueryState st{};
	st.ignoreEntity = veh;
	const float baseOffset = std::max(0.75f, veh->GetDistanceFromCentreOfMassToBaseOfModel());
	static constexpr float kRoadOffsets[5][2] = {
		{ 0.0f, 0.0f }, { 4.0f, 0.0f }, { -4.0f, 0.0f }, { 0.0f, 4.0f }, { 0.0f, -4.0f }
	};

	for(const Vec3 &seed : candidateSeeds){
		Re3EnsureSceneLoaded(seed, &st);
		Vec3 carNode{};
		if(!Re3FindClosestCarNode(seed, 115.0f, carNode, &st))
			continue;
		if(!bounds.openWorld && !bounds.ContainsXY(carNode.x, carNode.y, 6.0f))
			continue;
		Re3EnsureSceneLoaded(carNode, &st);

		for(const auto &off : kRoadOffsets){
			const float rx = carNode.x + off[0];
			const float ry = carNode.y + off[1];
			if(!bounds.openWorld && !bounds.ContainsXY(rx, ry, 6.0f))
				continue;
			float groundZ = carNode.z;
			float normalZ = 1.0f;
			if(!Re3ProbeGround(rx, ry, carNode.z, groundZ, normalZ, &st) || normalZ < 0.70f)
				continue;

			float waterZ = -1000.0f;
			if(Re3QueryWater(rx, ry, groundZ + 0.5f, waterZ, &st) && groundZ <= waterZ + 0.50f)
				continue;

			const Vec3 clearanceProbe{ rx, ry, groundZ + 0.5f };
			if(!Re3HasSkyClearance(clearanceProbe, 4.0f, &st))
				continue;

			CEntity *savedIgnore = CWorld::pIgnoreEntity;
			CWorld::pIgnoreEntity = veh;
			const bool clear = CWorld::TestSphereAgainstWorld(
				CVector(rx, ry, groundZ + 1.35f), 2.1f, veh,
				/*buildings=*/true, /*vehicles=*/true, /*peds=*/false,
				/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false) == nil;
			CWorld::pIgnoreEntity = savedIgnore;
			if(!clear)
				continue;

			const CVector dest(rx, ry, groundZ + baseOffset + 0.08f);
			const float inwardYaw = std::atan2(-(bounds.centerX - rx), bounds.centerY - ry);
			Re3EnsureSceneLoaded({ dest.x, dest.y, dest.z }, &st);
			veh->Teleport(dest);
			CWorld::Remove(veh);
			veh->SetPosition(dest);
			veh->SetOrientation(0.0f, 0.0f, inwardYaw);
			veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			veh->m_vecMoveFriction = CVector(0.0f, 0.0f, 0.0f);
			veh->m_vecTurnFriction = CVector(0.0f, 0.0f, 0.0f);
			veh->GetMatrix().UpdateRW();
			veh->UpdateRwFrame();
			veh->m_pCurGroundEntity = nil;
			CWorld::Add(veh);
			player->SetPosition(dest);
			player->m_pCurSurface = nil;
			player->m_pCurrentPhysSurface = nil;
			player->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			CStreaming::LoadScene(dest);
			TheCamera.RestoreWithJumpCut();
			return true;
		}
	}
	return false;
}

bool IsLawEnforcementVehicleModel(int32 model)
{
	return model == MI_POLICE || model == MI_ENFORCER || model == MI_FBICAR ||
	       model == MI_BARRACKS || model == MI_RHINO || model == MI_PREDATOR;
}

bool VehicleHasPlayerOccupant(const CVehicle *veh)
{
	if(veh == nil)
		return false;
	if(veh->pDriver != nil && veh->pDriver->IsPlayer())
		return true;
	for(int32 j = 0; j < veh->m_nNumMaxPassengers; ++j){
		if(veh->pPassengers[j] != nil && veh->pPassengers[j]->IsPlayer())
			return true;
	}
	return false;
}

void RecordPrunedAmbientPolicy(ArenaMapId arena,
                               TrafficDensityMode traffic,
                               WantedPolicy wanted,
                               HostTier lowestTier,
                               uint8_t activePlayers)
{
	gLastPrunedPolicyValid = true;
	gLastPrunedArena = arena;
	gLastPrunedTraffic = traffic;
	gLastPrunedWanted = wanted;
	gLastPrunedTier = lowestTier;
	gLastPrunedPlayerCount = activePlayers;
}

void PruneExistingAmbientWorld(ArenaMapId arena,
                               TrafficDensityMode traffic,
                               WantedPolicy wanted,
                               HostTier lowestTier,
                               uint8_t activePlayers,
                               bool clearSpawnBubble)
{
	CPedPool *pedPool = CPools::GetPedPool();
	CVehiclePool *vehPool = CPools::GetVehiclePool();
	if(pedPool == nil && vehPool == nil)
		return;

	CPlayerPed *localPed = FindPlayerPed();
	CVehicle *playerVeh = localPed != nil ? localPed->m_pMyVehicle : nil;
	Vec3 anchorPos{};
	if(localPed != nil){
		const CVector p = (localPed->InVehicle() && playerVeh != nil)
			? playerVeh->GetPosition()
			: localPed->GetPosition();
		anchorPos = { p.x, p.y, p.z };
	}else{
		const ArenaBounds b = GetArenaBounds(arena);
		anchorPos = { b.centerX, b.centerY, b.streetZ };
	}

	std::unordered_set<const CPed *> protectedPeds;
	std::unordered_set<const CVehicle *> protectedVehicles;
	if(localPed != nil)
		protectedPeds.insert(localPed);
	if(playerVeh != nil)
		protectedVehicles.insert(playerVeh);

	for(const auto &kv : gRemoteProxies){
		if(CPed *ped = ResolveAvatarProxyPedConst(kv.second))
			protectedPeds.insert(ped);
	}
	for(const auto &kv : gWorldEntities){
		if(kv.second.driverPoolRef >= 0 && pedPool != nil){
			if(CPed *dp = pedPool->GetAt(kv.second.driverPoolRef))
				protectedPeds.insert(dp);
		}
		if(kv.second.poolRef < 0)
			continue;
		if(kv.second.kind == NetEntityKind::Vehicle && vehPool != nil){
			if(CVehicle *v = vehPool->GetAt(kv.second.poolRef))
				protectedVehicles.insert(v);
		}else if(kv.second.kind == NetEntityKind::AmbientPed && pedPool != nil){
			if(CPed *p = pedPool->GetAt(kv.second.poolRef))
				protectedPeds.insert(p);
		}
	}

	std::vector<AmbientEntityCandidate> candidates;
	if(pedPool != nil){
		const int32 pedSlots = pedPool->GetSize();
		for(int32 i = 0; i < pedSlots; ++i){
			CPed *pPed = pedPool->GetSlot(i);
			if(pPed == nil || pPed->IsPlayer() || pPed->bInVehicle)
				continue;
			if(protectedPeds.find(pPed) != protectedPeds.end())
				continue;
			if(playerVeh != nil && pPed->m_pMyVehicle == playerVeh)
				continue;
			if(!pPed->CanBeDeleted())
				continue;

			const CVector pos = pPed->GetPosition();
			AmbientEntityCandidate cand{};
			cand.handle = i;
			cand.isVehicle = false;
			cand.isLawEnforcement = (pPed->m_nPedType == PEDTYPE_COP);
			cand.position = { pos.x, pos.y, pos.z };
			candidates.push_back(cand);
		}
	}

	if(vehPool != nil){
		const int32 vehSlots = vehPool->GetSize();
		for(int32 i = 0; i < vehSlots; ++i){
			CVehicle *pVeh = vehPool->GetSlot(i);
			if(pVeh == nil || pVeh->IsTrain() || pVeh->bIsLocked)
				continue;
			if(protectedVehicles.find(pVeh) != protectedVehicles.end())
				continue;
			if(VehicleHasPlayerOccupant(pVeh))
				continue;
			if(CGarages::IsPointWithinHideOutGarage(pVeh->GetPosition()))
				continue;
			if(!pVeh->CanBeDeleted())
				continue;

			bool hasCopOccupant = (pVeh->pDriver != nil && pVeh->pDriver->m_nPedType == PEDTYPE_COP);
			for(int32 j = 0; !hasCopOccupant && j < pVeh->m_nNumMaxPassengers; ++j){
				if(pVeh->pPassengers[j] != nil && pVeh->pPassengers[j]->m_nPedType == PEDTYPE_COP)
					hasCopOccupant = true;
			}
			const CVector pos = pVeh->GetPosition();
			AmbientEntityCandidate cand{};
			cand.handle = i;
			cand.isVehicle = true;
			cand.isLawEnforcement = IsLawEnforcementVehicleModel(pVeh->GetModelIndex()) || hasCopOccupant;
			cand.position = { pos.x, pos.y, pos.z };
			candidates.push_back(cand);
		}
	}

	const AmbientCullPlan plan = SelectAmbientEntitiesToCull(
		traffic, wanted, arena, anchorPos, lowestTier,
		std::max<uint8_t>(1, activePlayers), clearSpawnBubble, candidates);

	// 1. Delete culled on-foot ambient peds FIRST so no ped mid-entry references a deleted vehicle.
	if(pedPool != nil){
		for(int32_t slot : plan.pedHandlesToCull){
			if(slot < 0 || slot >= pedPool->GetSize())
				continue;
			CPed *pPed = pedPool->GetSlot(slot);
			if(pPed == nil || pPed->IsPlayer() || pPed->bInVehicle || !pPed->CanBeDeleted())
				continue;
			if(pPed->EnteringCar())
				pPed->QuitEnteringCar();
			CPopulation::RemovePed(pPed);
		}
	}

	// 2. Delete culled ambient vehicles and their non-player occupants SECOND.
	if(vehPool != nil){
		for(int32_t slot : plan.vehicleHandlesToCull){
			if(slot < 0 || slot >= vehPool->GetSize())
				continue;
			CVehicle *pVehicle = vehPool->GetSlot(slot);
			if(pVehicle == nil || pVehicle->bIsLocked || !pVehicle->CanBeDeleted() ||
			   VehicleHasPlayerOccupant(pVehicle))
				continue;
			if(pVehicle->pDriver != nil){
				if(!pVehicle->pDriver->IsPlayer())
					CPopulation::RemovePed(pVehicle->pDriver);
				pVehicle->pDriver = nil;
			}
			for(int32 j = 0; j < pVehicle->m_nNumMaxPassengers; ++j){
				if(pVehicle->pPassengers[j] != nil){
					if(!pVehicle->pPassengers[j]->IsPlayer())
						CPopulation::RemovePed(pVehicle->pPassengers[j]);
					pVehicle->pPassengers[j] = nil;
					--pVehicle->m_nNumPassengers;
				}
			}
			CCarCtrl::RemoveFromInterestingVehicleList(pVehicle);
			CWorld::Remove(pVehicle);
			delete pVehicle;
		}
	}
}

void ApplyRemoteWorldEnvironment(const NetWorldEnvironmentSnapshot &env)
{
	CClock::ms_nMillisecondsPerGameMinute = std::clamp<uint32>(env.msPerGameMinute, 100u, 60000u);
	if(CClock::ms_nGameClockHours != env.gameHour || CClock::ms_nGameClockMinutes != env.gameMinute)
		CClock::SetGameClock(env.gameHour, env.gameMinute);

	if(gClient && IsStealthRadarMode(gClient->ServerManifest().mode)){
		// Keep Stealth ruleset night+fog ambush atmosphere locked against host weather ticks.
		CClock::SetGameClock(23, 0);
		CWeather::OldWeatherType = WEATHER_FOGGY;
		CWeather::NewWeatherType = WEATHER_FOGGY;
		CWeather::ForcedWeatherType = WEATHER_FOGGY;
		CWeather::InterpolationValue = 0.0f;
	}else{
		CWeather::OldWeatherType = std::clamp<int16>(env.oldWeather, 0, 3);
		CWeather::NewWeatherType = std::clamp<int16>(env.newWeather, 0, 3);
		CWeather::ForcedWeatherType = (env.forcedWeather >= 0 && env.forcedWeather <= 3)
			? static_cast<int16>(env.forcedWeather)
			: static_cast<int16>(-1);
		CWeather::InterpolationValue = env.WeatherInterp();
	}

	// Align CTimer modulo 0x40000 (262,144 ms) without ever moving CTimer backwards.
	// Guard against >25 s forward jumps after initial sync (if a client drifts slightly ahead,
	// wait rather than jumping CTimer +260 s forward and expiring corpse/fire/wanted timers).
	const uint32_t estSrvNow = gClient ? gClient->EstimatedServerTimeMs(SessionClockMs()) : env.serverTimeMs;
	const uint32_t transitMs = (estSrvNow >= env.serverTimeMs && estSrvNow - env.serverTimeMs < 5000u)
		? (estSrvNow - env.serverTimeMs)
		: 0u;
	const uint32 curMs = CTimer::GetTimeInMilliseconds();
	const uint32 baseCycle = (env.worldCyclePhaseMs <= 0x3FFFFu)
		? env.worldCyclePhaseMs
		: (env.serverTimeMs & 0x3FFFFu);
	const uint32 targetCycle = (baseCycle + transitMs) & 0x3FFFFu;
	const uint32 localCycle = curMs & 0x3FFFFu;
	const uint32 forwardDelta = (targetCycle - localCycle) & 0x3FFFFu;
	const uint32 minCyclicErr = std::min(forwardDelta, (0x40000u - forwardDelta) & 0x3FFFFu);
	const bool safeToJump = !gTrafficLightPhaseSynced || (forwardDelta <= 25000u);
	if((!gTrafficLightPhaseSynced || minCyclicErr > 1200u) && safeToJump){
		if(forwardDelta > 0u){
			CTimer::SetTimeInMilliseconds(curMs + forwardDelta);
			CTimer::SetPreviousTimeInMilliseconds(CTimer::GetPreviousTimeInMilliseconds() + forwardDelta);
			CClock::ms_nLastClockTick += forwardDelta;
			if(CBridge::TimeOfBridgeBecomingOperational != 0u)
				CBridge::TimeOfBridgeBecomingOperational += forwardDelta;
			for(int32 i = 0; i < NUMPICKUPS; ++i){
				if(CPickups::aPickUps[i].m_bRemoved && CPickups::aPickUps[i].m_nTimer > curMs)
					CPickups::aPickUps[i].m_nTimer += forwardDelta;
			}
			CTrain::UpdateTrains();
		}
		gTrafficLightPhaseSynced = true;
	}

	// Synchronize Shoreside Vale Lift Bridge directly via CBridge::TimeOfBridgeBecomingOperational
	// so CBridge::Update() computes the exact same liftHeight, State, and traffic lights on every client.
	if(CStats::CommercialPassed && env.bridgePhaseMs != 0xFFFFu){
		const uint16_t targetBridgeElapsed = static_cast<uint16_t>((env.bridgePhaseMs + transitMs) & 0xFFFFu);
		const uint32 curGameMs = CTimer::GetTimeInMilliseconds();
		const uint16_t curBridgeElapsed = static_cast<uint16_t>((curGameMs - CBridge::TimeOfBridgeBecomingOperational) & 0xFFFFu);
		const uint16_t bFwd = static_cast<uint16_t>(targetBridgeElapsed - curBridgeElapsed);
		const uint16_t bErr = std::min<uint16_t>(bFwd, static_cast<uint16_t>(0u - bFwd));
		if(CBridge::TimeOfBridgeBecomingOperational == 0u || bErr > 400u){
			uint32 newBase = curGameMs - static_cast<uint32>(targetBridgeElapsed);
			if(newBase == 0u) newBase = 0x10000u;
			CBridge::TimeOfBridgeBecomingOperational = newBase;
			CBridge::Update();
		}
	}else if(env.bridgeState <= 5u && !CStats::CommercialPassed){
		CBridge::State = static_cast<int>(env.bridgeState);
		CBridge::OldState = CBridge::State;
	}
}

void SpawnDestructiblePropVfx(uint16_t modelId, const CVector &pos, const CVector &dir, bool glassBroken)
{
	// Authentic street-prop destruction VFX: fire hydrant water geyser, streetlight/traffic-light
	// electrical sparks + flash, and wooden/glass street-prop debris bursts.
	if(modelId == static_cast<uint16_t>(MI_FIRE_HYDRANT)){
		for(int k = 0; k < 10; ++k){
			const CVector sprayDir(
				(static_cast<float>(k % 3) - 1.0f) * 0.035f,
				(static_cast<float>((k / 3) % 3) - 1.0f) * 0.035f,
				0.30f + static_cast<float>(k) * 0.025f);
			CParticle::AddParticle(PARTICLE_WATER_HYDRANT, pos, sprayDir, nil, 0.36f);
		}
		CParticle::AddParticle(PARTICLE_WATER_HYDRANT, pos + CVector(0.0f, 0.0f, 0.5f), CVector(0.0f, 0.0f, 0.42f), nil, 0.48f);
	}else if(modelId == static_cast<uint16_t>(MI_TRAFFICLIGHTS) ||
	         modelId == static_cast<uint16_t>(MI_SINGLESTREETLIGHTS1) ||
	         modelId == static_cast<uint16_t>(MI_SINGLESTREETLIGHTS2) ||
	         modelId == static_cast<uint16_t>(MI_SINGLESTREETLIGHTS3) ||
	         modelId == static_cast<uint16_t>(MI_DOUBLESTREETLIGHTS) ||
	         modelId == static_cast<uint16_t>(MI_STREETLAMP1) ||
	         modelId == static_cast<uint16_t>(MI_STREETLAMP2)){
		for(int k = 0; k < 8; ++k){
			const float ang = static_cast<float>(k) * 0.7854f;
			const CVector sparkDir(std::cos(ang) * 0.16f, std::sin(ang) * 0.16f, 0.14f);
			CParticle::AddParticle(PARTICLE_SPARK, pos, sparkDir, nil, 0.20f);
		}
		CPointLights::AddLight(CPointLights::LIGHT_POINT,
			pos + CVector(0.0f, 0.0f, 0.6f), CVector(0.0f, 0.0f, 0.0f), 9.0f,
			1.0f, 0.85f, 0.45f, CPointLights::FOG_NONE, false);
	}else{
		for(int k = 0; k < 5; ++k){
			const float ang = static_cast<float>(k) * 1.2566f;
			const CVector burst(
				dir.x * 0.08f + std::cos(ang) * 0.10f,
				dir.y * 0.08f + std::sin(ang) * 0.10f,
				0.10f + static_cast<float>(k % 2) * 0.05f);
			CParticle::AddParticle(glassBroken ? PARTICLE_SPARK : PARTICLE_CAR_DEBRIS,
				pos + CVector(0.0f, 0.0f, 0.4f), burst, nil, glassBroken ? 0.14f : 0.22f);
		}
		CParticle::AddParticle(PARTICLE_SMOKE, pos + CVector(0.0f, 0.0f, 0.35f), CVector(0.0f, 0.0f, 0.05f), nil, 0.45f);
	}
}

void StepSinglePlayerPropVfx(CPlayerPed *localPed, uint32_t nowMs)
{
	if(localPed == nil || nowMs - gSpLastPropVfxScanMs < 80u)
		return;
	gSpLastPropVfxScanMs = nowMs;

	CObjectPool *oPool = CPools::GetObjectPool();
	if(oPool == nil)
		return;
	const CVector anchor = (localPed->InVehicle() && localPed->m_pMyVehicle != nil)
		? localPed->m_pMyVehicle->GetPosition()
		: localPed->GetPosition();
	if(gSpPropVfxRefs.size() > 512u)
		gSpPropVfxRefs.clear();

	int triggered = 0;
	for(int32 i = 0; i < oPool->GetSize() && triggered < 4; ++i){
		CObject *obj = oPool->GetSlot(i);
		if(obj == nil || obj->bIsPickup || obj->ObjectCreatedBy == TEMP_OBJECT)
			continue;
		const CVector op = obj->GetPosition();
		const float dx = op.x - anchor.x;
		const float dy = op.y - anchor.y;
		if(dx * dx + dy * dy > 26.0f * 26.0f)
			continue;
		const bool uprootedOrDamaged =
			obj->bHasBeenDamaged ||
			obj->bGlassBroken ||
			(!obj->GetIsStatic() && obj->m_fUprootLimit > 0.0f &&
			 (obj->GetUp().z < 0.78f || obj->GetMoveSpeed().MagnitudeSqr() > 0.008f));
		if(!uprootedOrDamaged)
			continue;
		const int32 oRef = CPools::GetObjectRef(obj);
		if(oRef < 0 || !gSpPropVfxRefs.insert(oRef).second)
			continue;

		CVector dir = obj->GetMoveSpeed();
		if(dir.MagnitudeSqr() < 1e-4f)
			dir = CVector(dx, dy, 0.0f);
		if(dir.MagnitudeSqr() > 1e-4f)
			dir.Normalise();
		SpawnDestructiblePropVfx(static_cast<uint16_t>(obj->GetModelIndex()), op, dir, obj->bGlassBroken != 0);
		++triggered;
	}
}

void ApplyRemoteWorldEffect(const WorldEffectNotification &ev)
{
	const CVector pos = ClampToSafeWorldSectorBounds(ev.position);
	const uint32_t nowMs = SessionClockMs();
	if(ev.kind == WorldEffectKind::Explosion){
		const eExplosionType et = (ev.subType <= static_cast<uint8_t>(EXPLOSION_HELI_BOMB))
			? static_cast<eExplosionType>(ev.subType)
			: EXPLOSION_GRENADE;
		if(et == EXPLOSION_CAR || et == EXPLOSION_CAR_QUICK){
			if(HasRecentCarExplosionNear(pos, nowMs))
				return;
			if(CVehiclePool *vPool = CPools::GetVehiclePool()){
				CVehicle *bestVeh = nil;
				float bestDistSq = 3.5f * 3.5f;
				for(auto &kv : gWorldEntities){
					if(kv.second.kind != NetEntityKind::Vehicle || kv.second.poolRef < 0)
						continue;
					if(CVehicle *v = vPool->GetAt(kv.second.poolRef)){
						const CVector vp = v->GetPosition();
						const float dx = vp.x - pos.x;
						const float dy = vp.y - pos.y;
						const float dz = vp.z - pos.z;
						const float d2 = dx * dx + dy * dy + dz * dz;
						if(d2 < bestDistSq){
							bestDistSq = d2;
							bestVeh = v;
						}
					}
				}
				if(bestVeh != nil && (!bestVeh->bRenderScorched || bestVeh->GetStatus() != STATUS_WRECKED)){
					TriggerFullVehicleBlowUp(bestVeh, nil, nowMs);
					return;
				}
			}
		}
		CExplosion::AddExplosion(nil, nil, et, pos, 0);
	}else if(ev.kind == WorldEffectKind::Fire){
		gFireManager.StartFire(pos, std::clamp(ev.magnitude, 0.6f, 2.8f), false);
	}else if(ev.kind == WorldEffectKind::ProjectileLaunch){
		const eWeaponType wt = static_cast<eWeaponType>(ev.subType);
		if(wt == WEAPONTYPE_ROCKETLAUNCHER || wt == WEAPONTYPE_GRENADE || wt == WEAPONTYPE_MOLOTOV){
			CPed *shooter = nil;
			auto rIt = gRemoteProxies.find(ev.instigatorPlayerId);
			if(rIt != gRemoteProxies.end())
				shooter = ResolveAvatarProxyPed(rIt->second);
			if(shooter == nil)
				shooter = FindPlayerPed();
			if(shooter != nil){
				CVector dir(ev.direction.x, ev.direction.y, ev.direction.z);
				if(dir.MagnitudeSqr() < 1e-6f) dir = CVector(0.0f, 1.0f, 0.0f);
				else dir.Normalise();
				const float speedScale = (wt == WEAPONTYPE_ROCKETLAUNCHER)
					? 1.25f
					: std::clamp(ev.magnitude * 0.35f, 0.18f, 0.75f);
				const CVector launchVel = dir * speedScale;
				CProjectileInfo::AddProjectile(shooter, wt, pos, std::clamp(ev.magnitude, 0.2f, 2.0f), &launchVel);
			}
		}
	}else if(ev.kind == WorldEffectKind::PropBreak){
		if(CObjectPool *oPool = CPools::GetObjectPool()){
			CObject *bestObj = nil;
			float bestDistSq = 3.5f * 3.5f;
			for(int32 i = 0; i < oPool->GetSize(); ++i){
				CObject *obj = oPool->GetSlot(i);
				if(obj == nil || obj->bIsPickup)
					continue;
				if(ev.modelId != 0 && static_cast<uint16_t>(obj->GetModelIndex()) != ev.modelId)
					continue;
				const CVector op = obj->GetPosition();
				const float dx = op.x - pos.x;
				const float dy = op.y - pos.y;
				const float dz = op.z - pos.z;
				const float d2 = dx * dx + dy * dy + dz * dz;
				if(d2 < bestDistSq){
					bestDistSq = d2;
					bestObj = obj;
				}
			}
			if(bestObj != nil){
				const int32 oRef = CPools::GetObjectRef(bestObj);
				if(oRef >= 0)
					gReportedBrokenPropRefs.insert(oRef);
				bestObj->SetIsStatic(false);
				bestObj->AddToMovingList();
				bestObj->bHasBeenDamaged = true;
				const float push = std::clamp(ev.magnitude * 0.025f, 0.06f, 0.28f);
				bestObj->m_vecMoveSpeed.x += ev.direction.x * push;
				bestObj->m_vecMoveSpeed.y += ev.direction.y * push;
				bestObj->m_vecMoveSpeed.z += 0.08f;
				bestObj->m_vecTurnSpeed.x += -ev.direction.y * 0.09f;
				bestObj->m_vecTurnSpeed.y += ev.direction.x * 0.09f;
				if(bestObj->m_nCollisionDamageEffect != DAMAGE_EFFECT_NONE)
					bestObj->ObjectDamage(1000.0f);
			}
		}
		// Phase V3-10: Authentic street-prop destruction VFX (fire hydrant geyser, electrical sparks & debris).
		SpawnDestructiblePropVfx(ev.modelId, pos, CVector(ev.direction.x, ev.direction.y, ev.direction.z), false);
	}else if(ev.kind == WorldEffectKind::PedSpeech){
		if(ev.subType < SOUND_PED_DEATH || ev.subType > SOUND_INJURED_PED_MALE_PRISON || !DMAudio.IsAudioInitialised())
			return;
		CPedPool *pPool = CPools::GetPedPool();
		if(pPool == nil)
			return;
		CPed *speaker = nil;
		uint32_t *cooldownMs = nullptr;
		auto wIt = gWorldEntities.find(ev.modelId);
		if(wIt != gWorldEntities.end()){
			if(wIt->second.kind == NetEntityKind::AmbientPed && wIt->second.poolRef >= 0){
				speaker = pPool->GetAt(wIt->second.poolRef);
				cooldownMs = &wIt->second.lastSpeechMs;
			}else if(wIt->second.kind == NetEntityKind::Vehicle && wIt->second.driverPoolRef >= 0){
				speaker = pPool->GetAt(wIt->second.driverPoolRef);
				cooldownMs = &wIt->second.lastSpeechMs;
			}
		}
		if(speaker != nil && speaker->m_audioEntityId >= 0){
			if(cooldownMs != nullptr && (nowMs - *cooldownMs) < 350u)
				return;
			if(cooldownMs != nullptr)
				*cooldownMs = nowMs;
			DMAudio.SetEntityStatus(speaker->m_audioEntityId, TRUE);
			DMAudio.PlayOneShot(speaker->m_audioEntityId, ev.subType, 1.0f);
		}
	}else if(ev.kind == WorldEffectKind::WaterCannon){
		CVector nozzle = pos;
		CVector sprayDir(ev.direction.x, ev.direction.y, ev.direction.z);
		if(sprayDir.MagnitudeSqr() < 1e-6f) sprayDir = CVector(0.0f, 1.0f, 0.0f);
		else sprayDir.Normalise();
		CVector sprayVel = sprayDir * 0.55f;
		CWaterCannons::UpdateOne(static_cast<uint32>(ev.modelId ? ev.modelId : 1u), &nozzle, &sprayVel);
		CParticle::AddParticle(PARTICLE_WATER_HYDRANT, nozzle + sprayDir * 1.4f, sprayDir * 0.25f);
		// Extinguish local ground fires along the firetruck water stream.
		const CVector sprayHit = nozzle + sprayDir * 10.0f;
		for(int i = 0; i < NUM_FIRES; ++i){
			CFire &f = gFireManager.m_aFires[i];
			if(!f.m_bIsOngoing)
				continue;
			const float dx = f.m_vecPos.x - sprayHit.x;
			const float dy = f.m_vecPos.y - sprayHit.y;
			if(dx * dx + dy * dy <= 14.0f * 14.0f)
				f.Extinguish();
		}
	}else if(ev.kind == WorldEffectKind::HeliTracer){
		CVector dir(ev.direction.x, ev.direction.y, ev.direction.z);
		if(dir.MagnitudeSqr() < 1e-6f) dir = CVector(0.0f, 0.0f, -1.0f);
		else dir.Normalise();
		const float span = std::clamp(ev.magnitude, 8.0f, 75.0f);
		const CVector endPt = pos + dir * span;
		CParticle::AddParticle(PARTICLE_HELI_ATTACK, pos, (endPt - pos) * 0.15f);
		CPointLights::AddLight(CPointLights::LIGHT_POINT,
			pos, CVector(0.0f, 0.0f, 0.0f), 8.0f,
			1.0f, 0.85f, 0.35f, CPointLights::FOG_NONE, false);
	}
}

void ScanLocalBrokenProps(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	if(nowMs - gLastPropScanMs < 100u)
		return;
	gLastPropScanMs = nowMs;

	CPlayerPed *localPed = FindPlayerPed();
	CObjectPool *oPool = CPools::GetObjectPool();
	if(localPed == nil || oPool == nil)
		return;
	const CVector anchor = (localPed->InVehicle() && localPed->m_pMyVehicle != nil)
		? localPed->m_pMyVehicle->GetPosition()
		: localPed->GetPosition();
	if(gReportedBrokenPropRefs.size() > 512u)
		gReportedBrokenPropRefs.clear();
	gRecentCarExplosions.clear();

	int sentThisScan = 0;
	for(int32 i = 0; i < oPool->GetSize() && sentThisScan < 4; ++i){
		CObject *obj = oPool->GetSlot(i);
		if(obj == nil || obj->bIsPickup || obj->ObjectCreatedBy == TEMP_OBJECT)
			continue;
		const CVector op = obj->GetPosition();
		const float dx = op.x - anchor.x;
		const float dy = op.y - anchor.y;
		if(dx * dx + dy * dy > 24.0f * 24.0f)
			continue;
		const bool uprootedOrDamaged =
			obj->bHasBeenDamaged ||
			obj->bGlassBroken ||
			(!obj->GetIsStatic() && obj->m_fUprootLimit > 0.0f &&
			 (obj->GetUp().z < 0.78f || obj->GetMoveSpeed().MagnitudeSqr() > 0.008f));
		if(!uprootedOrDamaged)
			continue;
		const int32 oRef = CPools::GetObjectRef(obj);
		if(oRef < 0 || gReportedBrokenPropRefs.count(oRef))
			continue;
		gReportedBrokenPropRefs.insert(oRef);

		const CVector mv = obj->GetMoveSpeed();
		const float spd = std::hypot(mv.x * 50.0f, mv.y * 50.0f);
		Vec3 dir{ dx, dy, 0.0f };
		if(spd > 0.4f)
			dir = { mv.x, mv.y, mv.z };
		const float dlen = std::max(0.01f, std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z));
		dir = { dir.x / dlen, dir.y / dlen, dir.z / dlen };
		gClient->SendWorldEffect(
			WorldEffectKind::PropBreak, 0u,
			static_cast<uint16_t>(obj->GetModelIndex()),
			{ op.x, op.y, op.z }, dir, std::max(1.5f, spd));
		++sentThisScan;
	}
}

void ApplyRemoteProjectileEvent(const NetProjectileEvent &ev)
{
	const ProjectileSpec spec = GetProjectileSpec(ev.type);
	const eWeaponType wt = static_cast<eWeaponType>(spec.weaponType);
	const CVector pos = ClampToSafeWorldSectorBounds(ev.position);
	const CVector velRe3(ev.velocity.x / 50.0f, ev.velocity.y / 50.0f, ev.velocity.z / 50.0f);

	CPed *shooter = nil;
	auto rIt = gRemoteProxies.find(ev.instigatorPlayerId);
	if(rIt != gRemoteProxies.end())
		shooter = ResolveAvatarProxyPed(rIt->second);
	if(shooter == nil)
		shooter = FindPlayerPed();

	if(ev.op == NetProjectileOp::Launch){
		if(shooter == nil)
			return;
		int32 modelId = MI_GRENADE;
		if(ev.type == NetProjectileType::Molotov) modelId = MI_MOLOTOV;
		else if(ev.type == NetProjectileType::Rocket) modelId = MI_MISSILE;
		if(!CStreaming::HasModelLoaded(modelId)){
			CStreaming::RequestModel(modelId, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
		}
		int freeSlot = -1;
		for(size_t i = 0; i < kMaxTrackedProjectileSlots; ++i){
			if(!gaProjectileInfo[i].m_bInUse){
				freeSlot = static_cast<int>(i);
				break;
			}
		}
		if(freeSlot < 0)
			return;
		const float speedNorm = std::clamp(std::sqrt(ev.velocity.x * ev.velocity.x + ev.velocity.y * ev.velocity.y + ev.velocity.z * ev.velocity.z) / 25.0f, 0.2f, 2.0f);
		if(CProjectileInfo::AddProjectile(shooter, wt, pos, speedNorm, &velRe3)){
			int slot = (gaProjectileInfo[freeSlot].m_bInUse && CProjectileInfo::ms_apProjectile[freeSlot] != nil)
				? freeSlot : -1;
			if(slot < 0){
				for(size_t i = 0; i < kMaxTrackedProjectileSlots; ++i){
					if(gaProjectileInfo[i].m_bInUse && !gRemoteOwnedProjectileSlot[i] &&
					   !gLocalTrackedProjectiles[i].active && gaProjectileInfo[i].m_pSource == shooter){
						slot = static_cast<int>(i);
						break;
					}
				}
			}
			if(slot >= 0){
				gRemoteOwnedProjectileSlot[static_cast<size_t>(slot)] = true;
				gRemoteProjectileIdToSlot[ev.projectileId] = slot;
				// Add +450 ms fuse grace so the authoritative Detonate event triggers one exact blast.
				gaProjectileInfo[slot].m_nExplosionTime = CTimer::GetTimeInMilliseconds() +
					static_cast<uint32>(std::clamp<uint16_t>(ev.fuseRemainingMs, 150u, 5000u)) + 450u;
				if(CProjectile *proj = CProjectileInfo::ms_apProjectile[slot]){
					proj->SetPosition(pos);
					proj->SetMoveSpeed(velRe3);
					proj->RemoveAndAdd();
				}
			}
		}
		return;
	}

	if(ev.op == NetProjectileOp::StateSync){
		auto it = gRemoteProjectileIdToSlot.find(ev.projectileId);
		if(it == gRemoteProjectileIdToSlot.end())
			return;
		const int slot = it->second;
		if(slot < 0 || static_cast<size_t>(slot) >= kMaxTrackedProjectileSlots || !gaProjectileInfo[slot].m_bInUse){
			gRemoteProjectileIdToSlot.erase(it);
			return;
		}
		if(CProjectile *proj = CProjectileInfo::ms_apProjectile[slot]){
			proj->SetPosition(pos);
			proj->SetMoveSpeed(velRe3);
			proj->GetMatrix().UpdateRW();
			proj->UpdateRwFrame();
			proj->RemoveAndAdd();
			gaProjectileInfo[slot].m_vecPos = pos;
		}
		if(ev.fuseRemainingMs > 0u){
			gaProjectileInfo[slot].m_nExplosionTime = CTimer::GetTimeInMilliseconds() +
				static_cast<uint32>(std::clamp<uint16_t>(ev.fuseRemainingMs, 100u, 5000u)) + 450u;
		}
		return;
	}

	if(ev.op == NetProjectileOp::Detonate){
		auto it = gRemoteProjectileIdToSlot.find(ev.projectileId);
		if(it != gRemoteProjectileIdToSlot.end()){
			const int slot = it->second;
			if(slot >= 0 && static_cast<size_t>(slot) < kMaxTrackedProjectileSlots){
				gRemoteOwnedProjectileSlot[static_cast<size_t>(slot)] = false;
				if(gaProjectileInfo[slot].m_bInUse){
					gaProjectileInfo[slot].m_bInUse = false;
					if(CProjectile *proj = CProjectileInfo::ms_apProjectile[slot]){
						CWorld::Remove(proj);
						delete proj;
						CProjectileInfo::ms_apProjectile[slot] = nil;
					}
				}
			}
			gRemoteProjectileIdToSlot.erase(it);
		}
		const eExplosionType et = static_cast<eExplosionType>(spec.explosionType);
		CExplosion::AddExplosion(nil, shooter, et, pos, 0);
	}
}

void PollLocalProjectilesAndFires(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil)
		return;
	const uint32 gameMs = CTimer::GetTimeInMilliseconds();

	// Clean stale remote slot flags if a remote projectile expired locally.
	for(auto it = gRemoteProjectileIdToSlot.begin(); it != gRemoteProjectileIdToSlot.end(); ){
		const int slot = it->second;
		if(slot < 0 || static_cast<size_t>(slot) >= kMaxTrackedProjectileSlots || !gaProjectileInfo[slot].m_bInUse){
			if(slot >= 0 && static_cast<size_t>(slot) < kMaxTrackedProjectileSlots)
				gRemoteOwnedProjectileSlot[static_cast<size_t>(slot)] = false;
			it = gRemoteProjectileIdToSlot.erase(it);
		}else{
			++it;
		}
	}

	// Track every local player-launched projectile (VR tracked throws, RPGs, desktop throws).
	for(size_t i = 0; i < kMaxTrackedProjectileSlots; ++i){
		if(gRemoteOwnedProjectileSlot[i])
			continue;
		CProjectileInfo &info = gaProjectileInfo[i];
		CProjectile *proj = CProjectileInfo::ms_apProjectile[i];
		LocalTrackedProjectile &tr = gLocalTrackedProjectiles[i];

		if(info.m_bInUse && proj != nil && info.m_pSource == localPed){
			NetProjectileType pType = NetProjectileType::Grenade;
			if(!WeaponTypeToProjectileType(static_cast<uint8_t>(info.m_eWeaponType), pType))
				continue;
			const CVector p = proj->GetPosition();
			const CVector mv = proj->GetMoveSpeed();
			const Vec3 pos{ p.x, p.y, p.z };
			const Vec3 vel{ mv.x * 50.0f, mv.y * 50.0f, mv.z * 50.0f };
			const uint16_t remFuse = (info.m_nExplosionTime > gameMs)
				? static_cast<uint16_t>(std::min<uint32>(5000u, info.m_nExplosionTime - gameMs))
				: 0u;

			if(!tr.active){
				tr.active = true;
				tr.clientSeq = gNextLocalProjectileSeq++;
				if(tr.clientSeq == 0u) tr.clientSeq = gNextLocalProjectileSeq++;
				tr.type = pType;
				tr.lastPos = pos;
				tr.lastSentVel = vel;
				tr.lastSyncMs = nowMs;

				NetProjectileEvent launch{};
				launch.op = NetProjectileOp::Launch;
				launch.type = pType;
				launch.clientSeq = tr.clientSeq;
				launch.fuseRemainingMs = remFuse > 0u ? remFuse : GetProjectileSpec(pType).defaultFuseMs;
				launch.position = pos;
				launch.velocity = vel;
				gClient->SendProjectileEvent(launch);
			}else{
				const float dvx = vel.x - tr.lastSentVel.x;
				const float dvy = vel.y - tr.lastSentVel.y;
				const float dvz = vel.z - tr.lastSentVel.z;
				const bool bounced = (dvx * dvx + dvy * dvy + dvz * dvz) > (2.8f * 2.8f);
				const bool periodicSync = (pType == NetProjectileType::Grenade) && (nowMs - tr.lastSyncMs >= 100u);
				if(bounced || periodicSync){
					tr.lastSentVel = vel;
					tr.lastSyncMs = nowMs;
					NetProjectileEvent sync{};
					sync.op = NetProjectileOp::StateSync;
					sync.type = pType;
					sync.clientSeq = tr.clientSeq;
					sync.fuseRemainingMs = remFuse;
					sync.position = pos;
					sync.velocity = vel;
					gClient->SendProjectileEvent(sync);
				}
				tr.lastPos = pos;
			}
		}else if(tr.active){
			// Local projectile just detonated via collision or fuse expiry!
			NetProjectileEvent det{};
			det.op = NetProjectileOp::Detonate;
			det.type = tr.type;
			det.clientSeq = tr.clientSeq;
			det.fuseRemainingMs = 0u;
			det.position = tr.lastPos;
			det.velocity = { 0.0f, 0.0f, 0.0f };
			gClient->SendProjectileEvent(det);
			tr = {};
		}
	}

	// Replicate newly ignited local ground fires (e.g. flamethrower ground burns) every 250 ms.
	if(nowMs - gLastLocalFireScanMs >= 250u){
		gLastLocalFireScanMs = nowMs;
		int sentFires = 0;
		for(int i = 0; i < NUM_FIRES && sentFires < 2; ++i){
			CFire &f = gFireManager.m_aFires[i];
			if(!f.m_bIsOngoing || f.m_pEntity != nil || f.m_pSource != localPed)
				continue;
			auto it = gReportedLocalFireStartTimes.find(i);
			if(it != gReportedLocalFireStartTimes.end() && it->second == f.m_nStartTime)
				continue;
			gReportedLocalFireStartTimes[i] = f.m_nStartTime;
			gClient->SendWorldEffect(
				WorldEffectKind::Fire,
				static_cast<uint8_t>(std::clamp(f.m_fStrength * 10.0f, 6.0f, 28.0f)),
				0u,
				{ f.m_vecPos.x, f.m_vecPos.y, f.m_vecPos.z },
				{ 0.0f, 0.0f, 1.0f },
				std::clamp(f.m_fStrength, 0.6f, 2.8f));
			++sentFires;
		}
	}
}

bool IsLocalAmbientAuthority()
{
	return gRole == SessionRole::HostListenServer && gHostCoordinator != nullptr;
}

void ScrubUnsyncedClientEntities()
{
	CVehiclePool *vehPool = CPools::GetVehiclePool();
	CPedPool *pedPool = CPools::GetPedPool();
	CPlayerPed *localPed = FindPlayerPed();
	CVehicle *localVeh = (localPed != nil && localPed->InVehicle()) ? localPed->m_pMyVehicle : nil;

	std::unordered_set<const CPed *> keepPeds;
	std::unordered_set<const CVehicle *> keepVehs;
	if(localPed != nil)
		keepPeds.insert(localPed);
	if(localVeh != nil)
		keepVehs.insert(localVeh);
	for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
		if(CHeli *h = GetRemotePoliceHeli(slot))
			keepVehs.insert(h);
	}
	for(const auto &kv : gRemoteProxies){
		if(CPed *ped = ResolveAvatarProxyPedConst(kv.second))
			keepPeds.insert(ped);
	}
	for(const auto &kv : gWorldEntities){
		if(kv.second.driverPoolRef >= 0 && pedPool != nil){
			if(CPed *dp = pedPool->GetAt(kv.second.driverPoolRef))
				keepPeds.insert(dp);
		}
		if(kv.second.poolRef < 0)
			continue;
		if(kv.second.kind == NetEntityKind::Vehicle && vehPool != nil){
			if(CVehicle *v = vehPool->GetAt(kv.second.poolRef))
				keepVehs.insert(v);
		}else if(kv.second.kind == NetEntityKind::AmbientPed && pedPool != nil){
			if(CPed *p = pedPool->GetAt(kv.second.poolRef))
				keepPeds.insert(p);
		}
	}
	for(const auto &kv : gHostedByTempId){
		if(kv.second.poolRef < 0)
			continue;
		if(kv.second.kind == NetEntityKind::Vehicle && vehPool != nil){
			if(CVehicle *v = vehPool->GetAt(kv.second.poolRef))
				keepVehs.insert(v);
		}else if(kv.second.kind == NetEntityKind::AmbientPed && pedPool != nil){
			if(CPed *p = pedPool->GetAt(kv.second.poolRef))
				keepPeds.insert(p);
		}
	}

	if(pedPool != nil){
		for(int32 i = 0; i < pedPool->GetSize(); ++i){
			CPed *p = pedPool->GetSlot(i);
			if(p == nil || p->IsPlayer() || p->bInVehicle || keepPeds.count(p))
				continue;
			if(p->EnteringCar())
				p->QuitEnteringCar();
			CPopulation::RemovePed(p);
		}
	}
	if(vehPool != nil){
		for(int32 i = 0; i < vehPool->GetSize(); ++i){
			CVehicle *v = vehPool->GetSlot(i);
			if(v == nil || v->IsTrain() || v->IsHeli() || v->IsPlane() || keepVehs.count(v) || VehicleHasPlayerOccupant(v))
				continue;
			if(v->pDriver != nil){
				if(!v->pDriver->IsPlayer())
					CPopulation::RemovePed(v->pDriver);
				v->pDriver = nil;
			}
			for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
				if(v->pPassengers[j] != nil){
					if(!v->pPassengers[j]->IsPlayer())
						CPopulation::RemovePed(v->pPassengers[j]);
					v->pPassengers[j] = nil;
					if(v->m_nNumPassengers > 0)
						--v->m_nNumPassengers;
				}
			}
			CCarCtrl::RemoveFromInterestingVehicleList(v);
			CWorld::Remove(v);
			delete v;
		}
	}
}

void BridgeHostAmbientWorld(uint32_t nowMs)
{
	if(!IsLocalAmbientAuthority() || !gHostCoordinator)
		return;
	const SessionManifest &m = gHostCoordinator->Manifest();
	CVehiclePool *vPool = CPools::GetVehiclePool();
	CPedPool *pPool = CPools::GetPedPool();

	auto broadcastHostPedSpeech = [&](uint16_t entityId, CPed *p, uint16_t soundId) {
		if(p == nil || soundId < SOUND_PED_DEATH || soundId > SOUND_INJURED_PED_MALE_PRISON)
			return;
		const CVector pos = p->GetPosition();
		WorldEffectNotification sp{};
		sp.kind = WorldEffectKind::PedSpeech;
		sp.subType = static_cast<uint8_t>(soundId);
		sp.modelId = entityId;
		sp.position = { pos.x, pos.y, pos.z };
		sp.direction = { 0.0f, 1.0f, 0.0f };
		sp.magnitude = 1.0f;
		gHostCoordinator->ServerBroadcastWorldEffect(sp);
	};

	// 1. Apply incoming damage/kill & interaction events from remote clients onto the Host's live GTA III entities.
	WorldEntityDamageEvent dmgEv{};
	while(gHostCoordinator->PopServerEntityDamageEvent(dmgEv)){
		auto pIt = gBridgedHostNetToPedRef.find(dmgEv.entityId);
		if(pIt != gBridgedHostNetToPedRef.end() && pPool != nil){
			if(CPed *p = pPool->GetAt(pIt->second)){
				p->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
				if(dmgEv.destroyed && !p->DyingOrDead()){
					broadcastHostPedSpeech(dmgEv.entityId, p, SOUND_PED_DEATH);
					const AnimationId dieAnim = (dmgEv.weaponType <= WEAPONTYPE_BASEBALLBAT)
						? ANIM_STD_KO_FRONT
						: ANIM_STD_KO_SHOT_FACE;
					p->SetDie(dieAnim, 4.0f, 1.0f);
					gHostCoordinator->Ownership().PromoteEntity(dmgEv.entityId);
				}else if(!dmgEv.destroyed && !p->DyingOrDead()){
					EntityInteractionNotification fallback{};
					fallback.entityId = dmgEv.entityId;
					fallback.instigatorPlayerId = dmgEv.attackerPlayerId;
					fallback.kind = (dmgEv.weaponType <= WEAPONTYPE_BASEBALLBAT)
						? EntityInteractionKind::MeleeHit
						: EntityInteractionKind::BulletHit;
					NetVrRigSnapshot atkRig{};
					if(gHostCoordinator->GetLatestPlayerRig(dmgEv.attackerPlayerId, atkRig)){
						fallback.sourcePos = atkRig.rootPos;
						const CVector pp = p->GetPosition();
						const float dx = pp.x - atkRig.rootPos.x;
						const float dy = pp.y - atkRig.rootPos.y;
						const float len = std::max(0.01f, std::hypot(dx, dy));
						fallback.impulseDir = { dx / len, dy / len, 0.0f };
					}else{
						const CVector pp = p->GetPosition();
						fallback.sourcePos = { pp.x, pp.y, pp.z };
						fallback.impulseDir = { 0.0f, 1.0f, 0.0f };
					}
					ApplyAuthoritativePedInteraction(p, fallback);
					gBridgedHostPedHitUntilMs[dmgEv.entityId] = nowMs + 420u;
					if(fallback.kind == EntityInteractionKind::MeleeHit &&
					   dmgEv.attackerPlayerId != kInvalidPlayerId &&
					   !gHostRetaliatingDrivers.count(dmgEv.entityId)){
						const bool isGang = (p->m_nPedType >= PEDTYPE_GANG1 && p->m_nPedType <= PEDTYPE_GANG9);
						const bool aggressive = isGang || (p->m_pedStats != nil && p->m_pedStats->m_temper > p->m_pedStats->m_fear);
						if(aggressive){
							HostRetaliatingDriver rd{};
							rd.pedNetId = dmgEv.entityId;
							rd.vehNetId = kInvalidEntityId;
							rd.targetPlayerId = dmgEv.attackerPlayerId;
							rd.aggressive = true;
							rd.wantsReclaimCar = false;
							rd.engaged = false;
							rd.spawnedMs = nowMs;
							gHostRetaliatingDrivers[dmgEv.entityId] = rd;
						}
					}
				}
			}
			continue;
		}
		auto vIt = gBridgedHostNetToVehRef.find(dmgEv.entityId);
		if(vIt != gBridgedHostNetToVehRef.end() && vPool != nil){
			if(CVehicle *v = vPool->GetAt(vIt->second)){
				const bool wasWrecked = (v->GetStatus() == STATUS_WRECKED || v->bRenderScorched);
				v->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
				if(!dmgEv.destroyed && v->m_fHealth < 400.0f && v->GetStatus() == STATUS_SIMPLE){
					v->SetStatus(STATUS_PHYSICS);
					CCarCtrl::SwitchVehicleToRealPhysics(v);
				}
				if(dmgEv.destroyed){
					if(!wasWrecked){
						TriggerFullVehicleBlowUp(v, nil, nowMs);
						const CVector vp = v->GetPosition();
						WorldEffectNotification blast{};
						blast.kind = WorldEffectKind::Explosion;
						blast.subType = static_cast<uint8_t>(EXPLOSION_CAR);
						blast.position = { vp.x, vp.y, vp.z };
						blast.direction = { 0.0f, 0.0f, 1.0f };
						blast.magnitude = 1.0f;
						gHostCoordinator->ServerBroadcastWorldEffect(blast);
					}else{
						v->m_fHealth = 0.0f;
						v->SetStatus(STATUS_WRECKED);
					}
				}
			}
		}
	}

	EntityInteractionNotification interEv{};
	while(gHostCoordinator->PopServerEntityInteractionEvent(interEv)){
		auto pIt = gBridgedHostNetToPedRef.find(interEv.entityId);
		if(pIt != gBridgedHostNetToPedRef.end() && pPool != nil){
			if(CPed *p = pPool->GetAt(pIt->second)){
				ApplyAuthoritativePedInteraction(p, interEv);
				if(interEv.kind == EntityInteractionKind::MeleeHit ||
				   interEv.kind == EntityInteractionKind::BulletHit ||
				   (interEv.kind == EntityInteractionKind::VehicleBump && interEv.intensity < 3.2f)){
					gBridgedHostPedHitUntilMs[interEv.entityId] = nowMs + 420u;
				}
			}
		}
	}

	// 2. Reconcile bridged host vehicles.
	for(auto it = gBridgedHostNetToVehRef.begin(); it != gBridgedHostNetToVehRef.end(); ){
		const uint16_t netId = it->first;
		const int32 ref = it->second;
		const ManagedNetEntity *me = gHostCoordinator->Ownership().Find(netId);
		CVehicle *v = (vPool != nil && ref >= 0) ? vPool->GetAt(ref) : nil;

		if(me == nullptr){
			gBridgedHostVehRefToNet.erase(ref);
			gVehRefToNetId.erase(ref);
			if(v != nil && !v->IsTrain() && !VehicleHasPlayerOccupant(v)){
				if(v->pDriver != nil){ CPopulation::RemovePed(v->pDriver); v->pDriver = nil; }
				for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
					if(v->pPassengers[j] != nil){
						CPopulation::RemovePed(v->pPassengers[j]);
						v->pPassengers[j] = nil;
						if(v->m_nNumPassengers > 0) --v->m_nNumPassengers;
					}
				}
				CCarCtrl::RemoveFromInterestingVehicleList(v);
				CWorld::Remove(v);
				delete v;
			}
			it = gBridgedHostNetToVehRef.erase(it);
			continue;
		}
		if(v == nil || !IsInsideSafeWorldSectorBounds(v->GetPosition())){
			gBridgedHostVehRefToNet.erase(ref);
			gVehRefToNetId.erase(ref);
			gHostCoordinator->ServerDespawnWorldEntity(netId);
			it = gBridgedHostNetToVehRef.erase(it);
			continue;
		}
		if(me->ownerPlayerId == kServerWorldOwnerId && me->seatOccupants[0] == kInvalidPlayerId &&
		   v->IsCar() && !v->IsTrain() && v->pDriver != nil){
			const bool hasHumanPassenger =
				me->seatOccupants[1] != kInvalidPlayerId ||
				me->seatOccupants[2] != kInvalidPlayerId ||
				me->seatOccupants[3] != kInvalidPlayerId;
			if(hasHumanPassenger){
				const ArenaBounds bounds = GetArenaBounds(gHostCoordinator->Manifest().arena);
				if(!bounds.openWorld){
					const CVector vp = v->GetPosition();
					const float edgeDist = bounds.SignedDistanceToEdgeXY(vp.x, vp.y);
					if(edgeDist <= 38.0f){
						v->AutoPilot.m_vecDestinationCoors = CVector(bounds.centerX, bounds.centerY, bounds.streetZ);
						v->AutoPilot.m_nCarMission = MISSION_GOTOCOORDS;
						v->AutoPilot.m_nCruiseSpeed = std::max<uint8>(12, v->AutoPilot.m_nCruiseSpeed);
						if(edgeDist <= 8.0f){
							v->m_vecMoveSpeed *= 0.78f;
							v->AutoPilot.m_nCruiseSpeed = 0;
						}
					}else if(edgeDist >= 95.0f &&
					         v->AutoPilot.m_nCarMission == MISSION_GOTOCOORDS){
						v->AutoPilot.m_nCarMission = MISSION_CRUISE;
						if(v->AutoPilot.m_nCruiseSpeed < 10)
							v->AutoPilot.m_nCruiseSpeed = 14;
					}
				}
			}
		}
		if(me->ownerPlayerId != kServerWorldOwnerId){
			// A player claimed the driver seat: stop car velocity, dump AI driver safely clear of the
			// doorway onto the street like singleplayer GTA III, then let personality decide retaliation/flee.
			const uint8_t hijackerPid = me->ownerPlayerId;
			v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			if(v->pDriver != nil && !v->pDriver->IsPlayer()){
				CPed *ejected = v->pDriver;
				v->RemoveDriver();
				ejected->bInVehicle = false;
				ejected->m_pMyVehicle = nil;
				ejected->m_pCollidingEntity = nil;
				ejected->RemoveInCarAnims();
				if(ejected->m_pVehicleAnim != nil){
					ejected->m_pVehicleAnim->blendDelta = -1000.0f;
					ejected->m_pVehicleAnim = nil;
				}
				CVector exitPos = v->GetMatrix() * CVector(-2.35f, -0.35f, 0.25f);
				exitPos = ClampToSafeWorldSectorBounds({ exitPos.x, exitPos.y, exitPos.z });
				float gz = exitPos.z, nz = 1.0f;
				if(Re3ProbeGround(exitPos.x, exitPos.y, exitPos.z, gz, nz, nullptr) && nz >= 0.55f)
					exitPos.z = gz + 1.02f;
				ejected->SetPosition(exitPos);
				ejected->bUsesCollision = true;
				ejected->bIsVisible = true;
				ejected->SetIsStatic(false);
				CWorld::Remove(ejected);
				CWorld::Add(ejected);
				ejected->ClearObjective();
				ejected->SetIdle();
				ejected->Say(SOUND_PED_CAR_JACKED);
				const CVector outPush = -v->GetRight() * 0.055f;
				ejected->SetMoveSpeed(outPush.x, outPush.y, 0.03f);
				ejected->SetFall(1100, ANIM_STD_HIGHIMPACT_FRONT, 1);

				const int32 ejRef = CPools::GetPedRef(ejected);
				if(ejRef >= 0 && !gBridgedHostPedRefToNet.count(ejRef)){
					const uint16_t ejNetId = gHostCoordinator->ServerSpawnWorldEntity(
						NetEntityKind::AmbientPed,
						static_cast<uint16_t>(ejected->GetModelIndex()),
						{ exitPos.x, exitPos.y, exitPos.z },
						OwnershipTier::PromotedActive);
					if(ejNetId != kInvalidEntityId){
						gBridgedHostNetToPedRef[ejNetId] = ejRef;
						gBridgedHostPedRefToNet[ejRef] = ejNetId;
						gBridgedHostPedLastSoundStart[ejNetId] = ejected->m_lastSoundStart;
						broadcastHostPedSpeech(ejNetId, ejected, SOUND_PED_CAR_JACKED);

						const bool isGang = (ejected->m_nPedType >= PEDTYPE_GANG1 && ejected->m_nPedType <= PEDTYPE_GANG9);
						const bool aggressive = isGang || (ejected->m_pedStats != nil && ejected->m_pedStats->m_temper > ejected->m_pedStats->m_fear);
						HostRetaliatingDriver rd{};
						rd.pedNetId = ejNetId;
						rd.vehNetId = netId;
						rd.targetPlayerId = hijackerPid;
						rd.aggressive = aggressive;
						rd.wantsReclaimCar = aggressive && ((ejNetId & 1u) != 0u);
						rd.engaged = false;
						rd.spawnedMs = nowMs;
						gHostRetaliatingDrivers[ejNetId] = rd;
					}
				}
			}
			gWorldEntities[netId] = { netId, NetEntityKind::Vehicle, ref, std::clamp(v->m_fHealth, 0.0f, 1000.0f), false, -1, -1, 0, -1, false, ExtractVehicleDamageMask(v), 0, 0, 0, 0 };
			gVehRefToNetId[ref] = netId;
			gBridgedHostCarDriverLastSoundStart.erase(netId);
			gBridgedHostVehRefToNet.erase(ref);
			it = gBridgedHostNetToVehRef.erase(it);
			continue;
		}
		++it;
	}

	// 3. Reconcile bridged host ambient peds & police officers.
	for(auto it = gBridgedHostNetToPedRef.begin(); it != gBridgedHostNetToPedRef.end(); ){
		const uint16_t netId = it->first;
		const int32 ref = it->second;
		const ManagedNetEntity *me = gHostCoordinator->Ownership().Find(netId);
		CPed *p = (pPool != nil && ref >= 0) ? pPool->GetAt(ref) : nil;

		if(me == nullptr){
			gBridgedHostPedRefToNet.erase(ref);
			gBridgedHostPedHitUntilMs.erase(netId);
			gBridgedHostPedLastSoundStart.erase(netId);
			gHostRetaliatingDrivers.erase(netId);
			if(p != nil && !p->IsPlayer() && !p->bInVehicle)
				CPopulation::RemovePed(p);
			it = gBridgedHostNetToPedRef.erase(it);
			continue;
		}
		if(p == nil || p->IsPlayer() || p->bInVehicle || !IsInsideSafeWorldSectorBounds(p->GetPosition())){
			gBridgedHostPedRefToNet.erase(ref);
			gBridgedHostPedHitUntilMs.erase(netId);
			gBridgedHostPedLastSoundStart.erase(netId);
			gHostRetaliatingDrivers.erase(netId);
			gHostCoordinator->ServerDespawnWorldEntity(netId);
			it = gBridgedHostNetToPedRef.erase(it);
			continue;
		}
		++it;
	}

	// 3b. Step listen-host post-carjack / aggravated ped AI (flee vs retaliate / reclaim car).
	for(auto it = gHostRetaliatingDrivers.begin(); it != gHostRetaliatingDrivers.end(); ){
		HostRetaliatingDriver &rd = it->second;
		auto pIt = gBridgedHostNetToPedRef.find(rd.pedNetId);
		CPed *p = (pIt != gBridgedHostNetToPedRef.end() && pPool != nil) ? pPool->GetAt(pIt->second) : nil;
		if(p == nil || p->DyingOrDead() || p->bInVehicle || (nowMs - rd.spawnedMs) > 35000u){
			it = gHostRetaliatingDrivers.erase(it);
			continue;
		}
		if(p->m_nPedState == PED_FALL || p->m_nPedState == PED_GETUP){
			++it;
			continue;
		}
		NetVrRigSnapshot targetRig{};
		if(!gHostCoordinator->GetLatestPlayerRig(rd.targetPlayerId, targetRig) ||
		   (targetRig.postureFlags & VR_POSTURE_ALIVE) == 0){
			it = gHostRetaliatingDrivers.erase(it);
			continue;
		}
		const CVector pp = p->GetPosition();
		const float distToTarget = std::hypot(targetRig.rootPos.x - pp.x, targetRig.rootPos.y - pp.y);
		if(distToTarget > 55.0f){
			it = gHostRetaliatingDrivers.erase(it);
			continue;
		}
		if(!rd.aggressive){
			p->Say(SOUND_PED_FLEE_RUN);
			p->SetFlee(CVector2D(targetRig.rootPos.x, targetRig.rootPos.y), 15000);
			p->SetMoveState(PEDMOVE_RUN);
			p->SetMoveAnim();
			it = gHostRetaliatingDrivers.erase(it);
			continue;
		}

		CPed *targetPed = nil;
		if(gClient && rd.targetPlayerId == gClient->LocalPlayerId())
			targetPed = FindPlayerPed();
		else if(auto rIt = gRemoteProxies.find(rd.targetPlayerId); rIt != gRemoteProxies.end())
			targetPed = ResolveAvatarProxyPed(rIt->second);

		const ManagedNetEntity *vehMe = (rd.vehNetId != kInvalidEntityId)
			? gHostCoordinator->Ownership().Find(rd.vehNetId)
			: nullptr;
		const bool targetStillDrivingCar = rd.wantsReclaimCar && vehMe != nullptr && !vehMe->destroyed &&
			vehMe->ownerPlayerId == rd.targetPlayerId && targetRig.inVehicle && targetRig.vehicleNetId == rd.vehNetId;
		if(targetStillDrivingCar){
			auto wIt = gWorldEntities.find(rd.vehNetId);
			CVehicle *veh = (wIt != gWorldEntities.end() && wIt->second.poolRef >= 0 && vPool != nil)
				? vPool->GetAt(wIt->second.poolRef)
				: nil;
			if(veh != nil){
				const CVector vp = veh->GetPosition();
				const float distToCar = std::hypot(vp.x - pp.x, vp.y - pp.y);
				const float carSpeed = std::hypot(targetRig.velocity.x, targetRig.velocity.y);
				if(!rd.engaged){
					rd.engaged = true;
					p->Say(SOUND_PED_ATTACK);
					rd.lastSpeechMs = nowMs;
				}
				if(distToCar <= 2.9f && carSpeed < 2.2f){
					if(gHostCoordinator->ServerNpcReclaimVehicle(rd.vehNetId, rd.targetPlayerId)){
						p->Say(SOUND_PED_CAR_JACKING);
						broadcastHostPedSpeech(rd.pedNetId, p, SOUND_PED_CAR_JACKING);
						const int32 vRef = wIt->second.poolRef;
						if(veh->pDriver != nil && veh->pDriver->IsPlayer())
							DetachLocalPlayerFromVehicle(FindPlayerPed());
						gWorldEntities.erase(wIt);
						gBridgedHostNetToVehRef[rd.vehNetId] = vRef;
						gBridgedHostVehRefToNet[vRef] = rd.vehNetId;
						gVehRefToNetId[vRef] = rd.vehNetId;
						veh->SetIsStatic(false);
						veh->AddToMovingList();
						veh->SetStatus(STATUS_PHYSICS);
						veh->SetDriver(p);
						p->bInVehicle = true;
						p->m_pMyVehicle = veh;
						veh->AutoPilot.m_nCarMission = MISSION_CRUISE;
						veh->AutoPilot.m_nCruiseSpeed = 16;
						it = gHostRetaliatingDrivers.erase(it);
						continue;
					}
				}else{
					p->SetSeek(vp, 1.8f);
					p->SetMoveState(PEDMOVE_RUN);
					p->SetMoveAnim();
				}
				++it;
				continue;
			}
		}

		if(targetPed != nil){
			const float faceYaw = std::atan2(-(targetRig.rootPos.x - pp.x), targetRig.rootPos.y - pp.y);
			if(distToTarget <= 1.85f){
				p->ClearObjective();
				p->SetIdle();
				p->SetMoveState(PEDMOVE_STILL);
				p->SetMoveSpeed(0.0f, 0.0f, p->GetMoveSpeed().z);
				p->m_fRotationDest = faceYaw;
				if(distToTarget < 1.05f && distToTarget > 0.05f){
					const float pushOut = (1.05f - distToTarget) * 0.5f;
					const float ux = (pp.x - targetRig.rootPos.x) / distToTarget;
					const float uy = (pp.y - targetRig.rootPos.y) / distToTarget;
					p->SetPosition(ClampToSafeWorldSectorBounds({ pp.x + ux * pushOut, pp.y + uy * pushOut, pp.z }));
				}
				if((nowMs - rd.lastAttackMs) >= 1150u){
					rd.lastAttackMs = nowMs;
					if(RpClump *clump = SafeGetClump(p); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
						if(CAnimBlendAssociation *pa = CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, ANIM_STD_PUNCH, 8.0f))
							pa->speed = 1.0f;
					}
					if(!gClient || rd.targetPlayerId != gClient->LocalPlayerId())
						gHostCoordinator->ServerApplyNpcDamageToPlayer(rd.targetPlayerId, 12u, nowMs);
					else if(CPlayerPed *lp = FindPlayerPed(); lp != nil && !lp->DyingOrDead())
						lp->m_fHealth = std::max(0.0f, lp->m_fHealth - 12.0f);
					if(nowMs - rd.lastSpeechMs >= 2600u){
						p->Say(SOUND_PED_ATTACK);
						rd.lastSpeechMs = nowMs;
					}
				}
			}else{
				if(!rd.engaged){
					rd.engaged = true;
					if(nowMs - rd.lastSpeechMs >= 3500u){
						p->Say(SOUND_PED_ATTACK);
						rd.lastSpeechMs = nowMs;
					}
				}
				p->SetSeek(CVector(targetRig.rootPos.x, targetRig.rootPos.y, targetRig.rootPos.z), 1.45f);
				p->SetMoveState(PEDMOVE_RUN);
				p->SetMoveAnim();
			}
		}
		++it;
	}

	// 3c. Stream listen-host bridged ped & car-driver vocal audio (SOUND_PED_*) to nearby remote clients.
	if(pPool != nil){
		for(const auto &kv : gBridgedHostNetToPedRef){
			CPed *p = pPool->GetAt(kv.second);
			if(p == nil) continue;
			const uint32_t sndStart = p->m_lastSoundStart;
			auto &prevStart = gBridgedHostPedLastSoundStart[kv.first];
			if(sndStart != 0u && sndStart != prevStart){
				prevStart = sndStart;
				broadcastHostPedSpeech(kv.first, p, p->m_lastQueuedSound);
			}
		}
	}
	if(vPool != nil){
		for(const auto &kv : gBridgedHostNetToVehRef){
			CVehicle *v = vPool->GetAt(kv.second);
			if(v == nil || v->pDriver == nil || v->pDriver->IsPlayer()) continue;
			const uint32_t sndStart = v->pDriver->m_lastSoundStart;
			auto &prevStart = gBridgedHostCarDriverLastSoundStart[kv.first];
			if(sndStart != 0u && sndStart != prevStart){
				prevStart = sndStart;
				broadcastHostPedSpeech(kv.first, v->pDriver, v->pDriver->m_lastQueuedSound);
			}
		}
	}

	// 4. Register nearby host ambient vehicles & peds (including police when wanted enabled).
	if(m.traffic != TrafficDensityMode::Off || m.wanted != WantedPolicy::Disabled){
		std::vector<Vec3> anchors;
		if(CPlayerPed *lp = FindPlayerPed()){
			const CVector p = lp->GetPosition();
			anchors.push_back({ p.x, p.y, p.z });
		}
		for(const auto &row : gHostCoordinator->GetScoreboard()){
			NetVrRigSnapshot rig{};
			if(gHostCoordinator->GetLatestPlayerRig(row.playerId, rig))
				anchors.push_back(rig.rootPos);
		}
		auto nearAnyAnchor = [&](const CVector &pos, float maxDist) -> bool {
			const float d2Max = maxDist * maxDist;
			for(const auto &a : anchors){
				const float dx = pos.x - a.x;
				const float dy = pos.y - a.y;
				if(dx * dx + dy * dy <= d2Max)
					return true;
			}
			return false;
		};

		std::unordered_set<const CVehicle *> skipVehs;
		std::unordered_set<const CPed *> skipPeds;
		if(CPlayerPed *lp = FindPlayerPed())
			skipPeds.insert(lp);
		for(const auto &kv : gRemoteProxies){
			if(CPed *ped = ResolveAvatarProxyPedConst(kv.second)) skipPeds.insert(ped);
		}
		for(const auto &kv : gWorldEntities){
			if(kv.second.driverPoolRef >= 0 && pPool != nil){
				if(CPed *dp = pPool->GetAt(kv.second.driverPoolRef)) skipPeds.insert(dp);
			}
			if(kv.second.poolRef < 0) continue;
			if(kv.second.kind == NetEntityKind::Vehicle && vPool != nil){
				if(CVehicle *v = vPool->GetAt(kv.second.poolRef)) skipVehs.insert(v);
			}else if(kv.second.kind == NetEntityKind::AmbientPed && pPool != nil){
				if(CPed *p = pPool->GetAt(kv.second.poolRef)) skipPeds.insert(p);
			}
		}

		const uint8_t activePlayers = static_cast<uint8_t>(std::max<size_t>(1, gHostCoordinator->ConnectedPlayerCount()));
		const auto quota = ComputeClusterSpawnQuota(gHostCoordinator->LowestConnectedTier(),
			m.traffic == TrafficDensityMode::Off ? TrafficDensityMode::Low : m.traffic, activePlayers);
		const size_t maxVehs = std::clamp<size_t>(size_t(quota.perClientVehicles) * 2u, 4u, 20u);
		const size_t maxPeds = std::clamp<size_t>(size_t(quota.perClientPeds), 4u, 14u);

		if(pPool != nil && !anchors.empty()){
			const Vec3 primaryAnchor = anchors[0];
			int nearAnchorCount = 0;
			for(int32 i = 0; i < pPool->GetSize(); ++i){
				CPed *p = pPool->GetSlot(i);
				if(p == nil || p->IsPlayer() || p->bInVehicle || p->m_nPedType == PEDTYPE_COP || p->DyingOrDead() || skipPeds.count(p))
					continue;
				const CVector pos = p->GetPosition();
				const float dx = pos.x - primaryAnchor.x;
				const float dy = pos.y - primaryAnchor.y;
				if(dx * dx + dy * dy <= 18.0f * 18.0f){
					++nearAnchorCount;
					const int32 ref = CPools::GetPedRef(p);
					if(nearAnchorCount > 5 && !gBridgedHostPedRefToNet.count(ref) && p->CanBeDeleted())
						CPopulation::RemovePed(p);
				}
			}
		}

		if(vPool != nil && gBridgedHostNetToVehRef.size() < maxVehs){
			for(int32 i = 0; i < vPool->GetSize() && gBridgedHostNetToVehRef.size() < maxVehs; ++i){
				CVehicle *v = vPool->GetSlot(i);
				if(v == nil || v->IsTrain() || skipVehs.count(v))
					continue;
				const bool isLaw = IsLawEnforcementVehicleModel(v->GetModelIndex());
				if(m.traffic == TrafficDensityMode::Off && !isLaw)
					continue;
				const int32 ref = CPools::GetVehicleRef(v);
				if(gBridgedHostVehRefToNet.count(ref))
					continue;
				const CVector pos = v->GetPosition();
				if(!IsInsideSafeWorldSectorBounds(pos) || !nearAnyAnchor(pos, 185.0f))
					continue;
				const uint16_t netId = gHostCoordinator->ServerSpawnWorldEntity(
					NetEntityKind::Vehicle,
					static_cast<uint16_t>(v->GetModelIndex()),
					{ pos.x, pos.y, pos.z },
					isLaw ? OwnershipTier::PromotedActive : OwnershipTier::CruiseOwned,
					v->m_currentColour1, v->m_currentColour2,
					v->m_aExtras[0], v->m_aExtras[1]);
				if(netId != kInvalidEntityId){
					gBridgedHostNetToVehRef[netId] = ref;
					gBridgedHostVehRefToNet[ref] = netId;
					gVehRefToNetId[ref] = netId;
				}
			}
		}

		if(pPool != nil && gBridgedHostNetToPedRef.size() < maxPeds){
			for(int32 i = 0; i < pPool->GetSize() && gBridgedHostNetToPedRef.size() < maxPeds; ++i){
				CPed *p = pPool->GetSlot(i);
				if(p == nil || p->IsPlayer() || p->bInVehicle || p->DyingOrDead() || skipPeds.count(p))
					continue;
				const bool isCop = (p->m_nPedType == PEDTYPE_COP);
				if(m.traffic == TrafficDensityMode::Off && !isCop)
					continue;
				const int32 ref = CPools::GetPedRef(p);
				if(gBridgedHostPedRefToNet.count(ref))
					continue;
				const CVector pos = p->GetPosition();
				if(!IsInsideSafeWorldSectorBounds(pos) || !nearAnyAnchor(pos, 165.0f))
					continue;
				const uint16_t netId = gHostCoordinator->ServerSpawnWorldEntity(
					NetEntityKind::AmbientPed,
					static_cast<uint16_t>(p->GetModelIndex()),
					{ pos.x, pos.y, pos.z },
					isCop ? OwnershipTier::PromotedActive : OwnershipTier::CruiseOwned);
				if(netId != kInvalidEntityId){
					gBridgedHostNetToPedRef[netId] = ref;
					gBridgedHostPedRefToNet[ref] = netId;
				}
			}
		}
	}

	// 5. Stream host world snapshots: 15 Hz (66 ms) baseline + 30 Hz (33 ms) boost for interacted/promoted peds.
	const bool fullTick = (nowMs - gLastHostBridgeMs >= 66u);
	const bool promotedTick = !fullTick && (nowMs - gLastHostPromotedBridgeMs >= 33u);
	if(!fullTick && !promotedTick)
		return;
	if(fullTick){
		gLastHostBridgeMs = nowMs;
		gLastHostPromotedBridgeMs = nowMs;
	}else{
		gLastHostPromotedBridgeMs = nowMs;
	}

	std::vector<NetVehicleSnapshot> carSnaps;
	std::vector<NetAmbientPedSnapshot> pedSnaps;
	carSnaps.reserve(gBridgedHostNetToVehRef.size());
	pedSnaps.reserve(gBridgedHostNetToPedRef.size());

	if(vPool != nil){
		for(const auto &kv : gBridgedHostNetToVehRef){
			const ManagedNetEntity *me = gHostCoordinator->Ownership().Find(kv.first);
			CVehicle *v = vPool->GetAt(kv.second);
			if(me == nullptr || v == nil) continue;
			const CVector vpCur = v->GetPosition();
			const bool isBoosted = (me->tier == OwnershipTier::PromotedActive) ||
			                       gHostCoordinator->IsEntityTemporarilyPromoted(kv.first, nowMs) ||
			                       gHostCoordinator->IsEntityNearAnyPlayer({ vpCur.x, vpCur.y, vpCur.z }, 35.0f) ||
			                       (v->m_fHealth > 0.0f && v->m_fHealth < 250.0f);
			if(!fullTick && !isBoosted)
				continue;
			const bool wreckedNow = (v->GetStatus() == STATUS_WRECKED || v->bRenderScorched || v->m_fHealth <= 0.0f);
			if(wreckedNow && !me->destroyed){
				gHostCoordinator->Ownership().PromoteEntity(kv.first);
				gHostCoordinator->ServerApplyWorldEntityDamage(kv.first, 2000u, 0u, kServerWorldOwnerId, nowMs);
				const CVector vp = v->GetPosition();
				WorldEffectNotification blast{};
				blast.kind = WorldEffectKind::Explosion;
				blast.subType = static_cast<uint8_t>(EXPLOSION_CAR);
				blast.position = { vp.x, vp.y, vp.z };
				blast.direction = { 0.0f, 0.0f, 1.0f };
				blast.magnitude = 1.0f;
				gHostCoordinator->ServerBroadcastWorldEffect(blast);
			}
			const CVector p = v->GetPosition();
			const CVector vel = v->GetMoveSpeed();
			const CVector ang = v->GetTurnSpeed();
			NetVehicleSnapshot vs{};
			vs.entityId = kv.first;
			vs.leaseEpoch = me->leaseEpoch;
			vs.modelId = static_cast<uint16_t>(v->GetModelIndex());
			vs.position = { p.x, p.y, p.z };
			vs.orientation = MatrixToQuat(v->GetMatrix());
			vs.linearVel = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
			vs.angularVel = { ang.x * 50.0f, ang.y * 50.0f, ang.z * 50.0f };
			vs.health = (me->destroyed || v->GetStatus() == STATUS_WRECKED)
				? 0u
				: static_cast<uint16_t>(std::clamp(v->m_fHealth, 0.0f, 1000.0f));
			vs.steerAngle = std::clamp(v->m_fSteerAngle, -1.0f, 1.0f);
			vs.throttleBrake = std::clamp(v->m_fGasPedal - v->m_fBrakePedal, -1.0f, 1.0f);
			const uint16_t drvModel = (v->pDriver != nil && !v->pDriver->IsPlayer())
				? static_cast<uint16_t>(v->pDriver->GetModelIndex())
				: 0u;
			const bool drvDead = (v->pDriver != nil && v->pDriver->DyingOrDead());
			vs.flags = NetVehicleSnapshot::PackFlags(
				drvModel, v->m_bSirenOrAlarm != 0, drvDead, v->bLightsOn != 0, v->bEngineOn != 0,
				v->m_nCarHornTimer != 0, v->m_fBrakePedal > 0.1f || v->bIsHandbrakeOn != 0);
			vs.damageMask = ExtractVehicleDamageMask(v);
			carSnaps.push_back(vs);
		}
	}
	if(pPool != nil){
		for(const auto &kv : gBridgedHostNetToPedRef){
			const ManagedNetEntity *me = gHostCoordinator->Ownership().Find(kv.first);
			CPed *p = pPool->GetAt(kv.second);
			if(me == nullptr || p == nil) continue;
			const CVector pos = p->GetPosition();
			const bool isBoosted = (me->tier == OwnershipTier::PromotedActive) ||
			                       gHostCoordinator->IsEntityTemporarilyPromoted(kv.first, nowMs) ||
			                       gHostCoordinator->IsEntityNearAnyPlayer({ pos.x, pos.y, pos.z }, 35.0f);
			if(!fullTick && !isBoosted)
				continue;
			const CVector vel = p->GetMoveSpeed();
			auto hIt = gBridgedHostPedHitUntilMs.find(kv.first);
			const bool hitActive = (hIt != gBridgedHostPedHitUntilMs.end() && nowMs < hIt->second);
			NetAmbientPedSnapshot ps{};
			ps.entityId = kv.first;
			ps.leaseEpoch = me->leaseEpoch;
			ps.modelId = static_cast<uint16_t>(p->GetModelIndex());
			ps.position = { pos.x, pos.y, pos.z };
			ps.velocity = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
			ps.headingRad = p->m_fRotationCur;
			ps.animState = ClassifyPedAnimState(p, hitActive);
			ps.health = (me->destroyed || p->DyingOrDead())
				? 0u
				: static_cast<uint8_t>(std::clamp(p->m_fHealth, 0.0f, 255.0f));
			anim_sync::CaptureLivePedAnimStack(p, ps);
			pedSnaps.push_back(ps);
		}
	}
	if(!pedSnaps.empty() || !carSnaps.empty())
		gHostCoordinator->ServerStreamWorldEntities(nowMs, pedSnaps, carSnaps);

	// 6. Broadcast listen-server authoritative clock, weather, and traffic light phase at 1 Hz.
	if(gLastHostEnvSyncMs == 0 || (nowMs - gLastHostEnvSyncMs >= 1000u)){
		gLastHostEnvSyncMs = nowMs;
		NetWorldEnvironmentSnapshot env{};
		env.gameHour = CClock::ms_nGameClockHours % 24u;
		env.gameMinute = CClock::ms_nGameClockMinutes % 60u;
		env.msPerGameMinute = static_cast<uint16_t>(std::clamp<uint32>(CClock::ms_nMillisecondsPerGameMinute, 100u, 60000u));
		env.oldWeather = static_cast<int8_t>(std::clamp<int>(CWeather::OldWeatherType, 0, 3));
		env.newWeather = static_cast<int8_t>(std::clamp<int>(CWeather::NewWeatherType, 0, 3));
		env.forcedWeather = (CWeather::ForcedWeatherType >= 0 && CWeather::ForcedWeatherType <= 3)
			? static_cast<int8_t>(CWeather::ForcedWeatherType)
			: static_cast<int8_t>(-1);
		env.SetWeatherInterp(CWeather::InterpolationValue);
		env.trafficLightPhaseMs = static_cast<uint16_t>(CTimer::GetTimeInMilliseconds() & 16383u);
		env.bridgeState = static_cast<uint8_t>(std::clamp(CBridge::State, 0, 5));
		env.SetBridgeLiftRatio(std::clamp(CBridge::OldLift / 25.0f, 0.0f, 1.0f));
		if(CVehiclePool *vPool = CPools::GetVehiclePool()){
			size_t leadIdx = 0u;
			for(int32 i = 0; i < vPool->GetSize() && leadIdx < 4u; ++i){
				CVehicle *v = vPool->GetSlot(i);
				if(v == nil || !v->IsTrain())
					continue;
				CTrain *tr = static_cast<CTrain *>(v);
				if(!tr->m_bIsFirstWagon)
					continue;
				const long q = std::clamp<long>(std::lround(tr->m_fWagonPosition * 4.0f), 0l, 65534l);
				env.trainTrackPosQ[leadIdx++] = static_cast<uint16_t>(q);
			}
		}
		gHostCoordinator->ServerUpdateWorldEnvironment(env, nowMs);
	}
}

// ============================================================================
// V3 Distributed Client-Authoritative Ambient Population & Streaming
// ============================================================================

AmbientPedKind ClassifyAmbientPedKind(const CPed *p)
{
	if(p == nil)
		return AmbientPedKind::Civilian;
	if(p->m_nPedType == PEDTYPE_COP)
		return AmbientPedKind::Cop;
	if(p->m_nPedType == PEDTYPE_EMERGENCY)
		return AmbientPedKind::Medic;
	if(p->m_nPedType == PEDTYPE_FIREMAN)
		return AmbientPedKind::Fireman;
	return AmbientPedKind::Civilian;
}

eCopType CopTypeFromModelId(uint16_t modelId)
{
	switch(modelId){
	case MI_SWAT: return COP_SWAT;
	case MI_FBI:  return COP_FBI;
	case MI_ARMY: return COP_ARMY;
	default:      return COP_STREET;
	}
}

void EraseHostedRecordByTempId(uint32_t tempId, bool releaseOnServer)
{
	auto it = gHostedByTempId.find(tempId);
	if(it == gHostedByTempId.end())
		return;
	const HostedAmbientEntity rec = it->second;
	if(rec.kind == NetEntityKind::Vehicle){
		auto vrIt = gHostedVehRefToTempId.find(rec.poolRef);
		if(vrIt != gHostedVehRefToTempId.end() && vrIt->second == tempId)
			gHostedVehRefToTempId.erase(vrIt);
		if(rec.netId != kInvalidEntityId){
			auto vnIt = gVehRefToNetId.find(rec.poolRef);
			if(vnIt != gVehRefToNetId.end() && vnIt->second == rec.netId)
				gVehRefToNetId.erase(vnIt);
		}
	}else{
		auto prIt = gHostedPedRefToTempId.find(rec.poolRef);
		if(prIt != gHostedPedRefToTempId.end() && prIt->second == tempId)
			gHostedPedRefToTempId.erase(prIt);
	}
	if(rec.netId != kInvalidEntityId){
		gHostedNetToTempId.erase(rec.netId);
		if(releaseOnServer && gClient && gClient->GetState() == NetClientSession::State::Connected)
			gClient->ReleaseAmbientEntity(rec.netId);
	}
	gHostedByTempId.erase(it);
}

bool IsRemoteAvatarPedRef(int32 pedRef);
bool IsRemoteWorldReplicaPedRef(int32 pedRef, uint8_t *outAnimState = nullptr);

bool ClaimLocalVehicleIfEligible(CVehicle *v, bool bypassTrafficGate)
{
	if(gReplicaConstructGuard > 0 || v == nil || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	const bool isStoryMissionVeh =
		(gClient->ServerManifest().mode == GameModeId::StoryCoop &&
		 gClient->IsLocalScriptLead() &&
		 v->VehicleCreatedBy == MISSION_VEHICLE);
	// Never claim transient ambient vehicles while the intro sequence or a cutscene is running/loading;
	// DO allow Story Co-op Lead to claim MISSION_VEHICLEs (e.g. JB police convoy & bridge wreckage) so
	// joined players see every scripted convoy car and burning wreck in sync!
	const bool inIntroOrCutscene =
		CGame::playingIntro || CCutsceneMgr::IsRunning() ||
		CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded() ||
		(gClient->ServerManifest().mode == GameModeId::StoryCoop &&
		 (gClient->CurrentStoryCoopMissionState().phase == CoopMissionPhase::CutscenePlaying ||
		  gClient->CurrentStoryCoopMissionState().leadPlayingIntro));
	if(!isStoryMissionVeh && inIntroOrCutscene)
		return false;
	if(!isStoryMissionVeh && !bypassTrafficGate && gClient->ServerManifest().traffic == TrafficDensityMode::Off)
		return false;
	const bool allowedMissionAir = isStoryMissionVeh && (v->IsHeli() || v->IsRealPlane());
	if((!v->IsCar() && !v->IsBoat() && !allowedMissionAir) || v->IsTrain())
		return false;
	if(!isStoryMissionVeh && (v->VehicleCreatedBy != RANDOM_VEHICLE || v->bIsLocked))
		return false;
	if(!IsInsideSafeWorldSectorBounds(v->GetPosition()))
		return false;
	const int32 ref = CPools::GetVehicleRef(v);
	if(ref < 0 || gVehRefToNetId.count(ref) || gHostedVehRefToTempId.count(ref))
		return false;
	for(const auto &wkv : gWorldEntities){
		if(wkv.second.kind == NetEntityKind::Vehicle && wkv.second.poolRef == ref)
			return false;
	}

	const uint32_t tempId = gNextAmbientTempId++;
	const CVector vp = v->GetPosition();
	const uint16_t modelId = static_cast<uint16_t>(v->GetModelIndex());
	const uint8_t c1 = v->m_currentColour1;
	const uint8_t c2 = v->m_currentColour2;
	const int8_t e0 = static_cast<int8_t>(v->m_aExtras[0]);
	const int8_t e1 = static_cast<int8_t>(v->m_aExtras[1]);
	if(!gClient->ClaimLocalAmbientEntity(
			tempId, NetEntityKind::Vehicle, modelId,
			{ vp.x, vp.y, vp.z }, 0u, c1, c2, e0, e1, isStoryMissionVeh))
		return false;

	HostedAmbientEntity h{};
	h.tempId = tempId;
	h.kind = NetEntityKind::Vehicle;
	h.poolRef = ref;
	h.modelId = modelId;
	h.lastHealth = static_cast<uint16_t>(std::clamp(v->m_fHealth, 0.0f, 1000.0f));
	h.lastDeadOrWrecked = (v->GetStatus() == STATUS_WRECKED || v->bRenderScorched || v->m_fHealth <= 0.0f);
	h.lastSiren = (v->m_bSirenOrAlarm != 0);
	h.lastHorn = (v->m_nCarHornTimer != 0);
	h.lastDamageMask = ExtractVehicleDamageMask(v);
	gHostedByTempId[tempId] = h;
	gHostedVehRefToTempId[ref] = tempId;
	return true;
}

bool ClaimLocalPedIfEligible(CPed *p)
{
	if(gReplicaConstructGuard > 0 || p == nil || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	// Never claim player peds, in-vehicle peds, or peds while the intro or a cutscene is loading/running
	// (prevents claiming transient intro/cutscene actors or creating leftover non-colliding clones).
	if(p->IsPlayer() || p->bInVehicle || CGame::playingIntro ||
	   CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded() ||
	   (gClient->ServerManifest().mode == GameModeId::StoryCoop &&
	    (gClient->CurrentStoryCoopMissionState().phase == CoopMissionPhase::CutscenePlaying ||
	     gClient->CurrentStoryCoopMissionState().leadPlayingIntro)))
		return false;
	const int32 ref = CPools::GetPedRef(p);
	if(ref < 0 || gHostedPedRefToTempId.count(ref))
		return false;
	// Never claim remote player avatar proxies (which use MISSION_CHAR) or remote world replicas!
	// Claiming them would bounce a player's own avatar back as an NPC ("Stand") or clone peers' peds.
	if(IsRemoteAvatarPedRef(ref) || IsRemoteWorldReplicaPedRef(ref))
		return false;
	const int32 pedMid = p->GetModelIndex();
	const bool isSpecialStoryPed = (p->m_nPedType == PEDTYPE_SPECIAL ||
	                                (pedMid >= MI_SPECIAL01 && pedMid <= MI_SPECIAL04));
	const bool isStoryMissionPed =
		(gClient->ServerManifest().mode == GameModeId::StoryCoop &&
		 gClient->IsLocalScriptLead() &&
		 (p->CharCreatedBy == MISSION_CHAR || isSpecialStoryPed));
	if(!isStoryMissionPed && gClient->ServerManifest().traffic == TrafficDensityMode::Off)
		return false;
	if(!isStoryMissionPed && p->CharCreatedBy != RANDOM_CHAR)
		return false;
	// On non-lead Story Co-op clients, never claim special/story character models (e.g. 8-Ball M:26
	// or MI_SPECIAL01..04) so non-host clients can never spawn duplicate story characters.
	if(gClient->ServerManifest().mode == GameModeId::StoryCoop && !gClient->IsLocalScriptLead()){
		if(isSpecialStoryPed || pedMid == MI_CRIMINAL01)
			return false;
	}
	if(!IsInsideSafeWorldSectorBounds(p->GetPosition()))
		return false;

	// Phase V3-11: Apply Dynamic Difficulty scaling once to hostile MISSION_CHAR peds on Lead.
	if(isStoryMissionPed && !gScaledMissionPedRefs.count(ref)){
		CPlayerPed *lp = FindPlayerPed();
		const bool isGangOrCrim = (p->m_nPedType >= PEDTYPE_GANG1 && p->m_nPedType <= PEDTYPE_GANG9) ||
		                          p->m_nPedType == PEDTYPE_CRIMINAL;
		const bool armedWithFirearm = (p->GetWeapon() != nil &&
		                               p->GetWeapon()->m_eWeaponType >= WEAPONTYPE_COLT45 &&
		                               p->GetWeapon()->m_eWeaponType <= WEAPONTYPE_FLAMETHROWER);
		const bool threatensPlayer =
			(lp != nil && (p->m_pSeekTarget == lp || p->m_threatEntity == lp ||
			               p->m_pedInObjective == lp || p->m_pPointGunAt == lp)) ||
			p->m_objective == OBJECTIVE_KILL_CHAR_ON_FOOT ||
			p->m_objective == OBJECTIVE_KILL_CHAR_ANY_MEANS ||
			(armedWithFirearm && (isGangOrCrim || p->m_nPedType == PEDTYPE_SPECIAL));
		const bool friendlyOrEscort = (p->m_nPedType == PEDTYPE_SPECIAL || p->m_nPedType == PEDTYPE_CIVFEMALE ||
		                               p->m_nPedType == PEDTYPE_CIVMALE || p->m_nPedType == PEDTYPE_PROSTITUTE) &&
		                              !threatensPlayer;
		if(ShouldScaleMissionPedForDifficulty(true, false, friendlyOrEscort, threatensPlayer, isGangOrCrim)){
			gScaledMissionPedRefs.insert(ref);
			const uint8_t activeCrew = static_cast<uint8_t>(std::clamp<size_t>(gRemoteProxies.size() + 1u, 1u, 4u));
			const auto diff = ComputeCoopDifficultyScaling(gClient->ServerManifest().coopDifficulty, activeCrew);
			p->m_fHealth = ScaleMissionPedHealth(p->m_fHealth, diff);
			if(diff.enemyArmourFlat > 0.0f && p->m_fArmour < diff.enemyArmourFlat)
				p->m_fArmour = diff.enemyArmourFlat;
			p->m_wepAccuracy = ScaleMissionPedAccuracy(p->m_wepAccuracy, diff);
		}
	}

	const uint32_t tempId = gNextAmbientTempId++;
	const CVector pp = p->GetPosition();
	const uint16_t modelId = static_cast<uint16_t>(p->GetModelIndex());
	const uint8_t pedType = static_cast<uint8_t>(ClassifyAmbientPedKind(p));
	if(!gClient->ClaimLocalAmbientEntity(
			tempId, NetEntityKind::AmbientPed, modelId,
			{ pp.x, pp.y, pp.z }, pedType, 0xFFu, 0xFFu, -2, -2, isStoryMissionPed))
		return false;

	HostedAmbientEntity h{};
	h.tempId = tempId;
	h.kind = NetEntityKind::AmbientPed;
	h.poolRef = ref;
	h.modelId = modelId;
	h.pedType = pedType;
	h.lastHealth = static_cast<uint16_t>(std::clamp(p->m_fHealth, 0.0f, 600.0f));
	h.lastDeadOrWrecked = p->DyingOrDead() || p->m_fHealth <= 0.0f;
	gHostedByTempId[tempId] = h;
	gHostedPedRefToTempId[ref] = tempId;
	return true;
}

void OnDistributedWorldEntityAdded(CEntity *ent)
{
	if(gReplicaConstructGuard > 0 || ent == nil || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return;
	// Defer claim to StepDistributedAmbientWorld() at end of tick so CCarCtrl::GenerateOneRandomCar()
	// and CPopulation::AddPedInCar() finish setting bInVehicle / driver / colours before we inspect them.
	if(ent->IsVehicle()){
		const int32 ref = CPools::GetVehicleRef(static_cast<CVehicle *>(ent));
		if(ref >= 0 && gPendingClaimVehRefs.size() < 64u)
			gPendingClaimVehRefs.push_back(ref);
	}else if(ent->IsPed()){
		const int32 ref = CPools::GetPedRef(static_cast<CPed *>(ent));
		if(ref >= 0 && gPendingClaimPedRefs.size() < 128u)
			gPendingClaimPedRefs.push_back(ref);
	}
}

void OnDistributedWorldEntityRemoved(CEntity *ent)
{
	// Do NOT release hosted entities synchronously inside CWorld::Remove(ent)!
	// GTA III calls CWorld::Remove() + CWorld::Add() on every RemoveAndAdd(), Teleport(),
	// SetPosition(), and WarpPedIntoCar() while the entity is still alive in CPools.
	// StepDistributedAmbientWorld()'s end-of-tick liveness sweep (checking GetAt(poolRef) == nil)
	// cleanly releases genuinely deleted entities without duplicating teleported mission cars/peds.
	(void)ent;
}

void OnDistributedPedSay(CPed *ped, uint16_t soundId)
{
	if(gSpeechReplayGuard > 0 || ped == nil || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return;
	if(gRemoteProxies.empty())
		return;
	const uint32_t nowMs = SessionClockMs();
	if(nowMs - gSpeechWindowStartMs >= 1000u){
		gSpeechWindowStartMs = nowMs;
		gSpeechSentThisWindow = 0u;
	}
	if(gSpeechSentThisWindow >= 8u)
		return;

	const CVector sp = ped->GetPosition();
	bool peerNearby = false;
	for(const auto &kv : gRemoteProxies){
		const Vec3 &rp = kv.second.lastSampled.rootPos;
		const float dx = sp.x - rp.x;
		const float dy = sp.y - rp.y;
		if(dx * dx + dy * dy <= 60.0f * 60.0f){
			peerNearby = true;
			break;
		}
	}
	if(!peerNearby)
		return;

	if(ped == FindPlayerPed()){
		if(gClient->SendPedSpeech(kInvalidEntityId, soundId))
			++gSpeechSentThisWindow;
		return;
	}
	const int32 ref = CPools::GetPedRef(ped);
	auto it = gHostedPedRefToTempId.find(ref);
	if(it == gHostedPedRefToTempId.end())
		return;
	auto hIt = gHostedByTempId.find(it->second);
	if(hIt == gHostedByTempId.end() || hIt->second.netId == kInvalidEntityId)
		return;
	if(gClient->SendPedSpeech(hIt->second.netId, soundId))
		++gSpeechSentThisWindow;
}

int32_t GetDistributedBuiltCopReplicaCount()
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return 0;
	int32_t count = 0;
	const uint8_t localPid = gClient->LocalPlayerId();
	for(const auto &kv : gWorldEntities){
		if(kv.second.kind != NetEntityKind::AmbientPed || kv.second.poolRef < 0)
			continue;
		const ManagedNetEntity *me = gClient->FindEntity(kv.first);
		if(me != nullptr && me->ownerPlayerId != localPid &&
		   me->pedType == static_cast<uint8_t>(AmbientPedKind::Cop))
			++count;
	}
	return count;
}

bool GetDistributedTrafficPoliceRoom(int32_t &outRandomDelta, int32_t &outLawDelta)
{
	outRandomDelta = 0;
	outLawDelta = 0;
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	CPlayerPed *lp = FindPlayerPed();
	if(lp == nil || lp->m_pWanted == nil)
		return false;
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(vPool == nil)
		return false;

	int32_t replicaRandomCars = 0;
	int32_t replicaLawCars = 0;
	const uint8_t localPid = gClient->LocalPlayerId();
	for(const auto &kv : gWorldEntities){
		if(kv.second.kind != NetEntityKind::Vehicle || kv.second.poolRef < 0)
			continue;
		const ManagedNetEntity *me = gClient->FindEntity(kv.first);
		if(me == nullptr || me->ownerPlayerId == localPid)
			continue;
		if(CVehicle *v = vPool->GetAt(kv.second.poolRef)){
			if(v->bIsLawEnforcer)
				++replicaLawCars;
			else if(v->VehicleCreatedBy == RANDOM_VEHICLE)
				++replicaRandomCars;
		}
	}
	const auto adj = ComputeTrafficRoomForPolice(
		replicaRandomCars, replicaLawCars,
		CCarCtrl::NumRandomCars, CCarCtrl::NumLawEnforcerCars,
		lp->m_pWanted->GetWantedLevel(),
		lp->m_pWanted->m_MaximumLawEnforcerVehicles,
		lp->m_pWanted->m_CurrentCops,
		lp->m_pWanted->m_MaxCops,
		CTimer::GetTimeInMilliseconds(),
		CCarCtrl::LastTimeLawEnforcerCreated);
	outRandomDelta = adj.randomDelta;
	outLawDelta = adj.lawDelta;
	return adj.Any();
}

bool IsDistributedSpawnSpotBlockedByUnbuilt(float x, float y, float z, float radius,
                                            bool checkVehicles, bool checkPeds)
{
	return SpotTakenByUnbuilt(
		{ x, y, z }, radius, checkVehicles, checkPeds,
		gUnbuiltCarSpots.data(), gUnbuiltCarSpots.size(),
		gUnbuiltPedSpots.data(), gUnbuiltPedSpots.size());
}

bool IsLocalPlayerInvulnerable(const CPlayerPed *player)
{
	if(player == nil)
		return false;
	if(gLocalSpawnShieldApplied)
		return !player->m_bCanBeDamaged;
	return !player->m_bCanBeDamaged ||
		(player->bBulletProof && player->bFireProof && player->bExplosionProof && player->bCollisionProof);
}

bool IsLocalPlayerOrVehicleEntity(const CEntity *ent)
{
	if(ent == nil)
		return false;
	CPlayerPed *lp = FindPlayerPed();
	if(lp == nil)
		return false;
	if(ent == lp)
		return true;
	if(lp->m_pMyVehicle != nil && ent == lp->m_pMyVehicle && (lp->bInVehicle || lp->m_nPedState == PED_DRIVING))
		return true;
	return false;
}

bool FindRemoteVehicleReplicaNetId(const CVehicle *veh, uint16_t *outNetId = nullptr)
{
	if(veh == nil || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	const int32 ref = CPools::GetVehicleRef(const_cast<CVehicle *>(veh));
	if(ref < 0)
		return false;
	auto it = gVehRefToNetId.find(ref);
	if(it == gVehRefToNetId.end())
		return false;
	const uint16_t netId = it->second;
	const ManagedNetEntity *me = gClient->FindEntity(netId);
	if(me == nullptr || me->ownerPlayerId == gClient->LocalPlayerId())
		return false;
	CPlayerPed *lp = FindPlayerPed();
	const uint32_t nowMs = SessionClockMs();
	const bool optimisticHijack = (gOptimisticHijackVehId == netId && nowMs < gOptimisticHijackUntilMs);
	const bool localDrives = optimisticHijack ||
		(lp != nil && !IsLocalPlayerPassenger() &&
		 (veh->pDriver == lp || ((lp->bInVehicle || lp->EnteringCar()) && lp->m_pMyVehicle == veh)));
	if(localDrives)
		return false;
	if(outNetId != nullptr)
		*outNetId = netId;
	return true;
}

bool FindRemotePedReplicaInfo(const CPed *ped, uint16_t *outNetId = nullptr, bool *outIsRemotePlayer = nullptr, uint8_t *outRemotePlayerId = nullptr)
{
	if(outNetId != nullptr) *outNetId = kInvalidEntityId;
	if(outIsRemotePlayer != nullptr) *outIsRemotePlayer = false;
	if(outRemotePlayerId != nullptr) *outRemotePlayerId = kInvalidPlayerId;
	if(ped == nil || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	const int32 ref = CPools::GetPedRef(const_cast<CPed *>(ped));
	if(ref < 0)
		return false;
	for(const auto &kv : gRemoteProxies){
		if(kv.second.pedPoolRef == ref){
			if(outIsRemotePlayer != nullptr) *outIsRemotePlayer = true;
			if(outRemotePlayerId != nullptr) *outRemotePlayerId = kv.first;
			return true;
		}
	}
	const uint8_t localPid = gClient->LocalPlayerId();
	for(const auto &kv : gWorldEntities){
		const SyncedWorldEntityProxy &sp = kv.second;
		if(sp.kind == NetEntityKind::AmbientPed && sp.poolRef == ref){
			const ManagedNetEntity *me = gClient->FindEntity(sp.entityId);
			if(me != nullptr && me->ownerPlayerId != localPid){
				if(outNetId != nullptr) *outNetId = sp.entityId;
				return true;
			}
			return false;
		}
		if(sp.kind == NetEntityKind::Vehicle && sp.driverPoolRef == ref){
			const ManagedNetEntity *me = gClient->FindEntity(sp.entityId);
			if(me != nullptr && me->ownerPlayerId != localPid){
				if(outNetId != nullptr) *outNetId = sp.entityId;
				return true;
			}
			return false;
		}
	}
	return false;
}

bool OnDistributedCanRunCarAi(const CVehicle *veh)
{
	if(veh == nil || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return true;
	const int32 ref = CPools::GetVehicleRef(const_cast<CVehicle *>(veh));
	if(ref < 0)
		return true;
	auto it = gVehRefToNetId.find(ref);
	if(it == gVehRefToNetId.end())
		return true;
	const uint16_t netId = it->second;
	const ManagedNetEntity *me = gClient->FindEntity(netId);
	if(me == nullptr)
		return true;
	const bool isRemoteCopy = (me->ownerPlayerId != gClient->LocalPlayerId());
	CPlayerPed *lp = FindPlayerPed();
	const uint32_t nowMs = SessionClockMs();
	const bool localPlayerDrives =
		(gOptimisticHijackVehId == netId && nowMs < gOptimisticHijackUntilMs) ||
		(lp != nil && veh->pDriver == lp);
	return CarAiMayRun(veh->GetStatus(), isRemoteCopy, localPlayerDrives);
}

bool ShouldPreserveLocalVehicleAutopilot(const CVehicle *veh, bool isMissionEntity)
{
	if(veh == nil)
		return false;
	const bool isMissionVeh = isMissionEntity || (veh->VehicleCreatedBy == MISSION_VEHICLE);
	const bool playerControlDisabled =
		(CPad::GetPad(0) != nil && CPad::GetPad(0)->DisablePlayerControls != 0);
	const bool widescreenOrCutscene =
		TheCamera.m_WideScreenOn || CCutsceneMgr::IsRunning() ||
		CCutsceneMgr::IsCutsceneProcessing() || CGame::playingIntro;
	return ShouldPreserveLocalScriptedAutopilot(
		static_cast<uint8_t>(veh->GetStatus()),
		static_cast<uint8_t>(veh->AutoPilot.m_nCarMission),
		static_cast<uint8_t>(veh->AutoPilot.m_nTempAction),
		isMissionVeh,
		playerControlDisabled,
		widescreenOrCutscene);
}

void OnDistributedPostWorldPhysics()
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(vPool == nil)
		return;
	CPlayerPed *localPed = FindPlayerPed();
	const uint8_t localPid = gClient->LocalPlayerId();
	const uint32_t nowMs = SessionClockMs();

	for(auto &kv : gWorldEntities){
		SyncedWorldEntityProxy &proxy = kv.second;
		if(proxy.kind != NetEntityKind::Vehicle || !proxy.hasPendingPostPhysicsPose || proxy.poolRef < 0)
			continue;
		CVehicle *veh = vPool->GetAt(proxy.poolRef);
		if(veh == nil){
			proxy.hasPendingPostPhysicsPose = false;
			continue;
		}
		const ManagedNetEntity *me = gClient->FindEntity(proxy.entityId);
		if(me == nullptr || me->ownerPlayerId == localPid){
			proxy.hasPendingPostPhysicsPose = false;
			continue;
		}
		const bool optimisticHijack = (gOptimisticHijackVehId == proxy.entityId && nowMs < gOptimisticHijackUntilMs);
		const bool localDrives = optimisticHijack ||
			(localPed != nil && !IsLocalPlayerPassenger() &&
			 (veh->pDriver == localPed || ((localPed->bInVehicle || localPed->EnteringCar()) && localPed->m_pMyVehicle == veh)));
		if(localDrives){
			proxy.hasPendingPostPhysicsPose = false;
			continue;
		}
		if(proxy.destroyed || veh->GetStatus() == STATUS_WRECKED || veh->bRenderScorched){
			proxy.hasPendingPostPhysicsPose = false;
			continue;
		}

		const NetVehicleSnapshot &snap = proxy.pendingPostPhysicsSnap;
		veh->SetPosition(ClampToSafeWorldSectorBounds(snap.position));
		veh->m_pCurGroundEntity = nil;
		VrRemoteBodyIK::Vec3 r{}, f{}, u{};
		VrRemoteBodyIK::QuatToBasis(NormalizeQuat(snap.orientation), r, f, u);
		veh->GetMatrix().GetRight() = CVector(r.x, r.y, r.z);
		veh->GetMatrix().GetForward() = CVector(f.x, f.y, f.z);
		veh->GetMatrix().GetUp() = CVector(u.x, u.y, u.z);

		if(proxy.postPhysicsRestMode){
			// RestRemoteVehicle: keep parked/unheld cars rock-solid with zero velocity/pedal creep.
			veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			veh->m_fSteerAngle = 0.0f;
			veh->m_fGasPedal = 0.0f;
			veh->m_fBrakePedal = 0.0f;
			if(veh->GetStatus() != STATUS_ABANDONED)
				veh->SetStatus(STATUS_ABANDONED);
			veh->m_nCarHornTimer = 0;
		}else{
			// CorrectRemoteVehicle: pin native STATUS_PHYSICS replica after physics & before DMAudio.Service().
			veh->SetMoveSpeed(CVector(snap.linearVel.x / 50.0f,
			                          snap.linearVel.y / 50.0f,
			                          snap.linearVel.z / 50.0f));
			veh->SetTurnSpeed(snap.angularVel.x / 50.0f,
			                  snap.angularVel.y / 50.0f,
			                  snap.angularVel.z / 50.0f);
			veh->m_fSteerAngle = std::clamp(snap.steerAngle, -0.8f, 0.8f);
			veh->m_fGasPedal = std::max(0.0f, snap.throttleBrake);
			veh->m_fBrakePedal = snap.Braking() ? 1.0f : std::max(0.0f, -snap.throttleBrake);
			if(veh->GetStatus() != STATUS_PHYSICS)
				veh->SetStatus(STATUS_PHYSICS);
			// Non-player horn rhythm checks column 42 right before DMAudio.Service() runs!
			veh->m_nCarHornTimer = snap.HornOn() ? 42 : 0;
		}
		veh->GetMatrix().UpdateRW();
		veh->UpdateRwFrame();
		veh->RemoveAndAdd();
	}
}

bool OnDistributedShouldBlockPedDamage(CPed *ped, CEntity *attacker, int32_t weaponType, float damage)
{
	if(gAllowReplicaDamageGuard > 0 || ped == nil || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return false;
	CPlayerPed *localPed = FindPlayerPed();
	if(ped == localPed){
		if(gClient->ServerManifest().allowCheats && IsLocalPlayerInvulnerable(localPed))
			return true;
		// Phase V3-11: Story Co-op dynamic incoming NPC damage scaling + Downed/Bleedout gate
		// (prevents instant Player-0 deatharrest mission failure while crew can still revive!).
		if(gClient->ServerManifest().mode == GameModeId::StoryCoop &&
		   gClient->CurrentStoryCoopMissionState().phase == CoopMissionPhase::MissionActive){
			if(gLocalCoopDowned || gLocalCoopSpectating)
				return true;
			// Only apply incoming NPC difficulty scaling to actual NPC/enemy attackers
			// (never multiplying fall damage, drowning, self-grenades, environmental fire, or parked car crashes!).
			bool attackerIsHostileNpc = false;
			if(attacker != nil && attacker != localPed){
				if(attacker->IsPed()){
					CPed *aped = static_cast<CPed *>(attacker);
					bool isRemotePlayer = false;
					FindRemotePedReplicaInfo(aped, nullptr, &isRemotePlayer, nullptr);
					attackerIsHostileNpc = !aped->IsPlayer() && !isRemotePlayer;
				}else if(attacker->IsVehicle()){
					CVehicle *aveh = static_cast<CVehicle *>(attacker);
					if(aveh->pDriver != nil){
						bool isRemotePlayer = false;
						FindRemotePedReplicaInfo(aveh->pDriver, nullptr, &isRemotePlayer, nullptr);
						attackerIsHostileNpc = !aveh->pDriver->IsPlayer() && !isRemotePlayer;
					}
				}
			}
			if(attackerIsHostileNpc){
				const uint8_t activeCrew = static_cast<uint8_t>(std::clamp<size_t>(gRemoteProxies.size() + 1u, 1u, 4u));
				const auto diff = ComputeCoopDifficultyScaling(gClient->ServerManifest().coopDifficulty, activeCrew);
				const float scaledDmg = ScaleIncomingNpcDamage(damage, diff);
				const float extraDmg = std::max(0.0f, scaledDmg - damage);
				if(extraDmg > 0.0f){
					if(localPed->m_fArmour >= extraDmg)
						localPed->m_fArmour -= extraDmg;
					else{
						const float rem = extraDmg - localPed->m_fArmour;
						localPed->m_fArmour = 0.0f;
						localPed->m_fHealth = std::max(1.0f, localPed->m_fHealth - rem);
					}
				}
			}
			const float effectivePool = localPed->m_fHealth + localPed->m_fArmour;
			const bool canUseDownedOrLives =
				!gClient->IsStoryCoopTeamWiped() &&
				(!gRemoteProxies.empty() || gClient->CurrentStoryCoopMissionState().sharedLivesRemaining > 0u);
			if(effectivePool - damage <= 1.0f && canUseDownedOrLives){
				localPed->m_fArmour = 0.0f;
				localPed->m_fHealth = 1.0f;
				gLocalCoopDowned = true;
				const CVector lp = localPed->GetPosition();
				CoopObjectiveTriggerEvent dev{};
				dev.kind = CoopObjectiveTriggerKind::DownedReported;
				dev.pos = { lp.x, lp.y, lp.z };
				gClient->SendCoopObjectiveTrigger(dev);
				ShowModeHudBanner(gRemoteProxies.empty()
					? "DOWNED! USING SHARED LIFE..."
					: "DOWNED! WAIT FOR TEAMMATE VR REVIVE", 3000u, SOUND_FRONTEND_FAIL);
				return true;
			}
		}
		return false;
	}
	uint16_t netId = kInvalidEntityId;
	bool isRemotePlayer = false;
	uint8_t remotePid = kInvalidPlayerId;
	if(!FindRemotePedReplicaInfo(ped, &netId, &isRemotePlayer, &remotePid))
		return false;
	if(isRemotePlayer){
		// Forward direct GTA III hits on remote players (fists, baseball bat, shotgun pellets,
		// 3rd-person gunfire, car rams) as authoritative server-validated DamageClaims so Cops & Crooks
		// and all PvP modes register every melee & gun hit reliably!
		if(remotePid != kInvalidPlayerId && IsLocalPlayerOrVehicleEntity(attacker) && damage > 0.0f){
			const auto &manifest = gClient->ServerManifest();
			if(IsPvpDamageAllowed(manifest.mode, manifest.friendlyFire)){
				const uint32_t nowMs = SessionClockMs();
				uint32_t &lastClaimMs = gLastDirectPvpClaimMs[remotePid];
				if(nowMs - lastClaimMs >= 65u){
					lastClaimMs = nowMs;
					auto rIt = gRemoteProxies.find(remotePid);
					const Vec3 tgtCenter = (rIt != gRemoteProxies.end())
						? Vec3{ rIt->second.lastSampled.rootPos.x, rIt->second.lastSampled.rootPos.y, rIt->second.lastSampled.rootPos.z + 0.14f }
						: Vec3{ ped->GetPosition().x, ped->GetPosition().y, ped->GetPosition().z + 0.14f };
					const CVector ap = attacker->GetPosition();
					const Vec3 srcPos{ ap.x, ap.y, ap.z + (attacker->IsVehicle() ? 0.50f : 0.55f) };
					const Vec3 delta{ tgtCenter.x - srcPos.x, tgtCenter.y - srcPos.y, tgtCenter.z - srcPos.z };
					const float dist = std::max(0.05f, std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z));
					const Vec3 rayDir{ delta.x / dist, delta.y / dist, delta.z / dist };
					const uint8_t wepOut = attacker->IsVehicle()
						? 1u
						: static_cast<uint8_t>(std::clamp<int32_t>(weaponType, 0, 255));
					const uint32_t estSrvMs = gClient->EstimatedServerTimeMs(nowMs);
					const uint32_t rewindMs = (estSrvMs > AmbientPedSnapshotBuffer::kDefaultInterpDelayMs)
						? (estSrvMs - AmbientPedSnapshotBuffer::kDefaultInterpDelayMs)
						: estSrvMs;
					DamageClaim claim{};
					claim.targetPlayerId = remotePid;
					claim.clientShotServerTimeMs = rewindMs;
					claim.rayOrigin = srcPos;
					claim.rayDir = rayDir;
					claim.maxRangeMeters = std::min(120.0f, dist + 2.5f);
					claim.weaponType = wepOut;
					claim.baseDamage = attacker->IsVehicle()
						? static_cast<uint8_t>(std::clamp(damage, 12.0f, 75.0f))
						: PvpWeaponBaseDamage(wepOut, false);
					gClient->SendDamageClaim(claim);
				}
			}
		}
		return true; // Remote player health is server/victim-authoritative (+ DamageClaim).
	}

	if(netId != kInvalidEntityId && IsLocalPlayerOrVehicleEntity(attacker) && damage > 0.0f){
		const uint32_t nowMs = SessionClockMs();
		uint32_t &lastMs = gLastReplicaDmgForwardMs[netId];
		if(nowMs - lastMs >= 60u){
			lastMs = nowMs;
			const uint16_t dmgOut = static_cast<uint16_t>(std::clamp(damage, 1.0f, 250.0f));
			const uint8_t wepOut = static_cast<uint8_t>(std::clamp<int32_t>(weaponType, 0, 255));
			gClient->SendWorldEntityDamage(netId, dmgOut, wepOut);

			const CVector pp = ped->GetPosition();
			const CVector ap = attacker->GetPosition();
			const float dx = pp.x - ap.x;
			const float dy = pp.y - ap.y;
			const float len = std::max(0.01f, std::hypot(dx, dy));
			const Vec3 dir{ dx / len, dy / len, 0.0f };
			const EntityInteractionKind ik = attacker->IsVehicle()
				? EntityInteractionKind::VehicleBump
				: (weaponType <= WEAPONTYPE_BASEBALLBAT
					? EntityInteractionKind::MeleeHit
					: EntityInteractionKind::BulletHit);
			float intensity = 1.0f;
			if(attacker->IsVehicle()){
				const CVector vv = static_cast<CVehicle *>(attacker)->GetMoveSpeed() * 50.0f;
				intensity = std::clamp(std::hypot(vv.x, vv.y), 1.5f, 15.0f);
			}
			gClient->SendEntityInteraction(netId, ik, { ap.x, ap.y, ap.z }, dir, intensity);
		}
	}
	return true; // Remote ped replica is proofed against local physics/AI out-of-sync damage.
}

bool OnShouldSuppressStoryCoopDeathArrest()
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop)
		return false;
	if(!CTheScripts::IsPlayerOnAMission())
		return false;
	if(gClient->IsStoryCoopTeamWiped())
		return false;
	return !gRemoteProxies.empty() || gClient->CurrentStoryCoopMissionState().sharedLivesRemaining > 0u;
}

bool OnDistributedShouldBlockPedSetDie(CPed *ped)
{
	if(gAllowReplicaDamageGuard > 0 || ped == nil || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return false;
	CPlayerPed *localPed = FindPlayerPed();
	if(ped == localPed){
		if(gClient->ServerManifest().allowCheats && IsLocalPlayerInvulnerable(localPed))
			return true;
		// In Story Co-op during an active mission, intercept lethal non-InflictDamage deaths
		// (drowning, car explosions, script/fall kills) into the Downed/Shared-Lives gate instead
		// of instantly killing Lead and failing the mission while teammates/lives remain!
		if(gClient->ServerManifest().mode == GameModeId::StoryCoop &&
		   gClient->CurrentStoryCoopMissionState().phase == CoopMissionPhase::MissionActive){
			if(gLocalCoopDowned || gLocalCoopSpectating)
				return true;
			if(!gClient->IsStoryCoopTeamWiped() &&
			   (!gRemoteProxies.empty() || gClient->CurrentStoryCoopMissionState().sharedLivesRemaining > 0u)){
				localPed->m_fArmour = 0.0f;
				localPed->m_fHealth = 1.0f;
				gLocalCoopDowned = true;
				const CVector lp = localPed->GetPosition();
				CoopObjectiveTriggerEvent dev{};
				dev.kind = CoopObjectiveTriggerKind::DownedReported;
				dev.pos = { lp.x, lp.y, lp.z };
				gClient->SendCoopObjectiveTrigger(dev);
				ShowModeHudBanner(gRemoteProxies.empty()
					? "DOWNED! USING SHARED LIFE..."
					: "DOWNED! WAIT FOR TEAMMATE VR REVIVE", 3000u, SOUND_FRONTEND_FAIL);
				return true;
			}
		}
		return false;
	}
	return FindRemotePedReplicaInfo(ped);
}

bool OnDistributedShouldBlockVehicleDamage(CVehicle *veh, CEntity *attacker, int32_t weaponType, float damage)
{
	if(gAllowReplicaDamageGuard > 0 || veh == nil || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return false;
	// Drive-by bullet/melee collision bypass: neither driver nor passenger may damage their
	// own currently occupied vehicle (whether locally owned or remote replica) with guns/melee,
	// while grenades, molotovs, explosions, and crashes still affect the vehicle normally.
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed != nil && attacker == localPed){
		const bool isDriveByGunOrMelee =
			weaponType >= WEAPONTYPE_UNARMED && weaponType <= WEAPONTYPE_SNIPERRIFLE;
		if(isDriveByGunOrMelee){
			CVehicle *ownVeh = (localPed->bInVehicle && localPed->m_pMyVehicle != nil)
				? localPed->m_pMyVehicle
				: nil;
			if(ownVeh == nil)
				GetLocalPassengerVehicleAndSeat(&ownVeh, nullptr);
			if(ownVeh == veh)
				return true;
		}
	}
	uint16_t netId = kInvalidEntityId;
	if(!FindRemoteVehicleReplicaNetId(veh, &netId))
		return false;
	if(IsLocalPlayerOrVehicleEntity(attacker) && damage > 0.0f){
		const uint32_t nowMs = SessionClockMs();
		const bool isHitscan = (weaponType >= WEAPONTYPE_COLT45 && weaponType <= WEAPONTYPE_SNIPERRIFLE) &&
			(nowMs - gLastLocalHitscanFireMs <= 180u);
		if(!isHitscan){
			uint32_t &lastMs = gLastReplicaDmgForwardMs[netId];
			if(nowMs - lastMs >= 90u){
				lastMs = nowMs;
				const uint16_t dmgOut = static_cast<uint16_t>(std::clamp(damage, 1.0f, 2000.0f));
				const uint8_t wepOut = static_cast<uint8_t>(std::clamp<int32_t>(weaponType, 0, 255));
				gClient->SendWorldEntityDamage(netId, dmgOut, wepOut);
			}
		}
	}
	return true; // Remote vehicle replica damage is owner-authoritative.
}

bool OnDistributedShouldBlockVehicleCollisionDamage(const CVehicle *veh)
{
	if(gAllowReplicaDamageGuard > 0 || veh == nil || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return false;
	return FindRemoteVehicleReplicaNetId(veh);
}

bool OnDistributedShouldBlockVehicleBlowUp(CVehicle *veh, CEntity *culprit)
{
	if(gAllowReplicaDamageGuard > 0 || veh == nil || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return false;
	uint16_t netId = kInvalidEntityId;
	if(!FindRemoteVehicleReplicaNetId(veh, &netId))
		return false;
	if(IsLocalPlayerPassenger() && netId == gClient->LocalVehicleId())
		return true;
	if(IsLocalPlayerOrVehicleEntity(culprit)){
		const uint32_t nowMs = SessionClockMs();
		uint32_t &lastMs = gLastReplicaDmgForwardMs[netId];
		if(nowMs - lastMs >= 250u){
			lastMs = nowMs;
			gClient->SendWorldEntityDamage(netId, 2000u, 0u);
		}
	}
	return true;
}

void ArmAllWantedPeerHolds(uint8_t newLocalTargetStars, uint32_t nowMs)
{
	for(const auto &kv : gRemoteProxies){
		const uint8_t peerStars = kv.second.lastSampled.WantedStars();
		if(peerStars > newLocalTargetStars)
			HoldWantedPeer(gWantedPeerHolds[kv.first], peerStars, newLocalTargetStars, nowMs);
	}
	if(gClient && gClient->GetState() == NetClientSession::State::Connected){
		const uint8_t srvStars = gClient->EffectiveWantedStars();
		if(srvStars > newLocalTargetStars)
			HoldWantedPeer(gServerWantedHold, srvStars, newLocalTargetStars, nowMs);
	}
}

void OnDistributedVehicleResprayed(CVehicle *veh, uint8_t colour1, uint8_t colour2)
{
	if(veh == nil || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	const int32 ref = CPools::GetVehicleRef(veh);
	auto it = gVehRefToNetId.find(ref);
	if(it != gVehRefToNetId.end())
		gClient->SendRespray(it->second, colour1, colour2);
	ArmAllWantedPeerHolds(0u, SessionClockMs());
}

void OnDistributedPickupTaken(int16_t modelIndex, float x, float y, float z)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	const bool isStoryCoop = (gClient->ServerManifest().mode == GameModeId::StoryCoop);
	SharedPickupKind kind{};
	bool syncable = false;
	if(modelIndex == MI_PICKUP_BRIBE){
		kind = SharedPickupKind::PoliceBribe;
		syncable = true;
		CPlayerPed *lp = FindPlayerPed();
		const uint8_t newStars = (lp != nil && lp->m_pWanted != nil)
			? static_cast<uint8_t>(std::clamp<int>(lp->m_pWanted->GetWantedLevel(), 0, 6))
			: 0u;
		ArmAllWantedPeerHolds(newStars, SessionClockMs());
	}else if(modelIndex == MI_COLLECTABLE1){
		kind = SharedPickupKind::HiddenPackage;
		syncable = true;
		if(isStoryCoop){
			if(gClient->IsLocalScriptLead()){
				// Share $1,000 Hidden Package discovery bonus with all joined non-lead crew members.
				CoopMoneyNotification mv{};
				mv.deltaOrAmount = 1000;
				mv.reason = CoopMoneyReason::HiddenPackage;
				mv.targetPlayerId = kInvalidPlayerId;
				mv.label = "HIDDEN PACKAGE";
				gClient->SendCoopMoneyEvent(mv);
			}else{
				CoopObjectiveTriggerEvent ev{};
				ev.kind = CoopObjectiveTriggerKind::MissionPickupCollected;
				ev.modelIndex = static_cast<uint16_t>(MI_COLLECTABLE1);
				ev.pos = { x, y, z };
				gClient->SendCoopObjectiveTrigger(ev);
			}
		}
	}else if(modelIndex == MI_PICKUP_HEALTH){
		kind = SharedPickupKind::Health;
		// Hybrid Co-op Pickups: Health/Armour/Weapons are per-player instanced in Story Co-op!
		syncable = !isStoryCoop;
	}else if(modelIndex == MI_PICKUP_BODYARMOUR){
		kind = SharedPickupKind::Armour;
		syncable = !isStoryCoop;
	}else if(CPickups::WeaponForModel(modelIndex) != WEAPONTYPE_UNARMED){
		kind = SharedPickupKind::Weapon;
		syncable = !isStoryCoop;
	}else if(isStoryCoop && !gClient->IsLocalScriptLead() &&
	         gClient->CurrentStoryCoopMissionState().phase == CoopMissionPhase::MissionActive){
		// Non-weapon scripted mission objective pickup (e.g. Evidence / Packages) -> forward to Lead!
		CoopObjectiveTriggerEvent ev{};
		ev.kind = CoopObjectiveTriggerKind::MissionPickupCollected;
		ev.modelIndex = static_cast<uint16_t>(std::max<int16_t>(0, modelIndex));
		ev.pos = { x, y, z };
		gClient->SendCoopObjectiveTrigger(ev);
	}
	if(syncable)
		gClient->SendPickupTaken(kind, { x, y, z }, 0xFFu, static_cast<uint16_t>(std::max<int16_t>(0, modelIndex)), 0u);
}

void DisengageLocalPolicePursuit(CPlayerPed *localPed);

bool IsLocalPlayerDeadOrBusted(CPlayerPed *localPed)
{
	if(localPed == nil)
		return false;
	return localPed->DyingOrDead() ||
	       localPed->m_nPedState == PED_ARRESTED ||
	       CWorld::Players[CWorld::PlayerInFocus].m_WBState != WBSTATE_PLAYING;
}

bool IsRemoteAvatarPedRef(int32 pedRef)
{
	if(pedRef < 0)
		return false;
	for(const auto &kv : gRemoteProxies){
		if(kv.second.pedPoolRef == pedRef)
			return true;
	}
	return false;
}

bool IsRemoteWorldReplicaPedRef(int32 pedRef, uint8_t *outAnimState)
{
	if(pedRef < 0)
		return false;
	for(const auto &kv : gWorldEntities){
		if(kv.second.kind == NetEntityKind::AmbientPed && kv.second.poolRef == pedRef){
			if(outAnimState != nullptr)
				*outAnimState = kv.second.lastAnimState;
			return true;
		}
		if(kv.second.kind == NetEntityKind::Vehicle){
			if(kv.second.driverPoolRef == pedRef)
				return true;
			for(int32 pref : kv.second.passengerPoolRefs){
				if(pref == pedRef)
					return true;
			}
		}
	}
	return false;
}

// Retail GTA III main.scm registers Hospital & Police Station restart points after its initial
// WAIT/intro sequence, which missionless multiplayer halts. Without them, CRestart falls back
// to the nearest sidewalk path node — respawning the player right where they died/were busted.
// Scan the loaded CTheScripts::ScriptSpace for COMMAND_ADD_HOSPITAL_RESTART (0x016C) and
// COMMAND_ADD_POLICE_RESTART (0x016D) to recover the exact authentic coordinates & headings for
// all 3 islands (with clean GTA III fallbacks), and clear story island-level overrides so
// players always respawn in front of their CURRENT island's Hospital or Police Station.
void EnsureMultiplayerRestartPoints()
{
	CRestart::CancelOverrideRestart();
	CRestart::OverrideHospitalLevel = LEVEL_GENERIC;
	CRestart::OverridePoliceStationLevel = LEVEL_GENERIC;
	CRestart::bFadeInAfterNextDeath = true;
	CRestart::bFadeInAfterNextArrest = true;

	const bool needHosp = (CRestart::NumberOfHospitalRestarts == 0);
	const bool needPol = (CRestart::NumberOfPoliceRestarts == 0);
	if(!needHosp && !needPol)
		return;

	auto alreadyRegistered = [](const CVector *arr, uint16 count, const CVector &p) -> bool {
		for(uint16 i = 0; i < count; ++i){
			const float dx = arr[i].x - p.x;
			const float dy = arr[i].y - p.y;
			if(dx * dx + dy * dy < 4.0f)
				return true;
		}
		return false;
	};

	const uint32 scanLimit = std::min<uint32>(CTheScripts::MainScriptSize, SIZE_MAIN_SCRIPT);
	if(scanLimit >= 14u){
		auto readI16 = [](const uint8 *p) -> int16 {
			return static_cast<int16>(uint16(p[0]) | (uint16(p[1]) << 8));
		};
		for(uint32 ip = 0; ip + 14u <= scanLimit; ++ip){
			const uint16 op = static_cast<uint16>(
				uint16(CTheScripts::ScriptSpace[ip]) |
				(uint16(CTheScripts::ScriptSpace[ip + 1]) << 8));
			if(op != COMMAND_ADD_HOSPITAL_RESTART && op != COMMAND_ADD_POLICE_RESTART)
				continue;
			if(CTheScripts::ScriptSpace[ip + 2] != ARGUMENT_FLOAT ||
			   CTheScripts::ScriptSpace[ip + 5] != ARGUMENT_FLOAT ||
			   CTheScripts::ScriptSpace[ip + 8] != ARGUMENT_FLOAT ||
			   CTheScripts::ScriptSpace[ip + 11] != ARGUMENT_FLOAT)
				continue;

			const float x = readI16(&CTheScripts::ScriptSpace[ip + 3]) / 16.0f;
			const float y = readI16(&CTheScripts::ScriptSpace[ip + 6]) / 16.0f;
			float z = readI16(&CTheScripts::ScriptSpace[ip + 9]) / 16.0f;
			const float angle = readI16(&CTheScripts::ScriptSpace[ip + 12]) / 16.0f;
			if(std::fabs(x) > 2000.0f || std::fabs(y) > 2000.0f ||
			   z < -150.0f || z > 250.0f ||
			   angle < -360.0f || angle > 360.0f)
				continue;
			if(z <= MAP_Z_LOW_LIMIT)
				z = CWorld::FindGroundZForCoord(x, y);
			const CVector pos(x, y, z);
			if(CTheZones::FindZoneForPoint(pos) == LEVEL_GENERIC)
				continue;

			if(op == COMMAND_ADD_HOSPITAL_RESTART && needHosp &&
			   CRestart::NumberOfHospitalRestarts < NUM_RESTART_POINTS &&
			   !alreadyRegistered(CRestart::HospitalRestartPoints, CRestart::NumberOfHospitalRestarts, pos)){
				CRestart::AddHospitalRestartPoint(pos, angle);
			}else if(op == COMMAND_ADD_POLICE_RESTART && needPol &&
			         CRestart::NumberOfPoliceRestarts < NUM_RESTART_POINTS &&
			         !alreadyRegistered(CRestart::PoliceRestartPoints, CRestart::NumberOfPoliceRestarts, pos)){
				CRestart::AddPoliceRestartPoint(pos, angle);
			}
			ip += 13u;
		}
	}

	// Clean fallback in case a custom/stripped main.scm didn't expose literal float opcodes.
	if(CRestart::NumberOfHospitalRestarts == 0){
		CRestart::AddHospitalRestartPoint(CVector(1144.4f, -596.9f, 14.9f), 90.0f);   // Portland (Sweeney General)
		CRestart::AddHospitalRestartPoint(CVector(183.5f, -17.5f, 16.2f), 180.0f);    // Staunton (Carson General)
		CRestart::AddHospitalRestartPoint(CVector(-1255.6f, -43.2f, 58.8f), 90.0f);   // Shoreside (Hope Medical)
	}
	if(CRestart::NumberOfPoliceRestarts == 0){
		CRestart::AddPoliceRestartPoint(CVector(1142.8f, -675.2f, 14.9f), 90.0f);     // Portland View Police
		CRestart::AddPoliceRestartPoint(CVector(340.5f, -1123.5f, 25.9f), 180.0f);    // Torrington Police (Staunton)
		CRestart::AddPoliceRestartPoint(CVector(-1255.0f, -135.5f, 58.8f), 270.0f);   // Pike Creek Police (Shoreside)
	}
	std::fprintf(stderr, "[NetSession] Restart points ready: hospitals=%u police=%u\n",
		static_cast<unsigned>(CRestart::NumberOfHospitalRestarts),
		static_cast<unsigned>(CRestart::NumberOfPoliceRestarts));
}

void RevivePedCleanlyForMultiplayer(CPed *p, float restoredHp, bool isOwner)
{
	if(p == nil)
		return;
	p->m_fHealth = std::clamp(restoredHp, 1.0f, 255.0f);
	p->bUsesCollision = true;
	p->bIsPedDieAnimPlaying = false;
	p->bKnockedUpIntoAir = false;
	p->bFadeOut = false;
	p->m_pCollidingEntity = nil;
	if(RpClump *clump = SafeGetClump(p); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
		if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
			CAnimBlendLink *link = clumpData->link.next;
			while(link != nil){
				CAnimBlendLink *nextLink = link->next;
				CAnimBlendAssociation *a = CAnimBlendAssociation::FromLink(link);
				if(a != nil && anim_sync::IsDeathOrFloorAnimId(a->animId))
					delete a;
				link = nextLink;
			}
		}
		if(isOwner){
			p->SetPedState(PED_NONE);
			p->m_nLastPedState = PED_WANDER_PATH;
			p->SetGetUp();
			p->SetMoveState(PEDMOVE_WALK);
			p->RestartNonPartialAnims();
		}else{
			p->SetPedState(PED_IDLE);
			p->SetMoveState(PEDMOVE_STILL);
			CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, ANIM_STD_GET_UP, 8.0f);
		}
		RpAnimBlendClumpUpdateAnimations(clump, 0.001f);
	}
}

CPed *FindNpcInVehiclePassengerSeat(CVehicle *veh, uint8_t seat)
{
	if(veh == nil || seat < 1u || seat > 3u)
		return nil;
	const uint8_t pIdx = static_cast<uint8_t>(seat - 1u);
	if(pIdx >= ARRAY_SIZE(veh->pPassengers))
		return nil;
	CPed *pax = veh->pPassengers[pIdx];
	if(pax == nil || pax->IsPlayer())
		return nil;
	if(IsRemoteAvatarPedRef(CPools::GetPedRef(pax)))
		return nil;
	return pax;
}

void ForceClearRemainingNpcInPassengerSeat(CVehicle *veh, uint8_t seat, CPlayerPed *localPed)
{
	CPed *npcPax = FindNpcInVehiclePassengerSeat(veh, seat);
	if(npcPax == nil || npcPax->m_nPedState == PED_DRAG_FROM_CAR)
		return;
	const CVector dropPos = (localPed != nil)
		? ComputeSafeDoorExitWorldPos(veh, seat, localPed)
		: (veh->GetPosition() + veh->GetRight() * ((seat == 1 || seat == 3) ? 1.8f : -1.8f));
	veh->RemovePassenger(npcPax);
	npcPax->bInVehicle = false;
	npcPax->bUsesCollision = !npcPax->DyingOrDead();
	npcPax->Teleport(dropPos);
	npcPax->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	if(!npcPax->DyingOrDead()){
		npcPax->SetPedState(PED_IDLE);
		npcPax->SetMoveState(PEDMOVE_STILL);
	}
}

void DragNpcOutOfPassengerSeat(CVehicle *veh, uint8_t seat, CPlayerPed *localPed)
{
	CPed *npcPax = FindNpcInVehiclePassengerSeat(veh, seat);
	if(npcPax == nil)
		return;
	if(npcPax->DyingOrDead() || !npcPax->bInVehicle){
		ForceClearRemainingNpcInPassengerSeat(veh, seat, localPed);
		return;
	}
	int32 doorNode = CAR_DOOR_RF;
	eDoors door = DOOR_FRONT_RIGHT;
	ResolveSeatDoorNodeAndDoor(veh, seat, doorNode, door);
	npcPax->SetBeingDraggedFromCar(veh, static_cast<uint32>(doorNode), false);
	if(localPed != nil){
		if(npcPax->m_nPedType == PEDTYPE_COP){
			localPed->SetWantedLevelNoDrop(1);
			npcPax->bGonnaKillTheCarJacker = true;
			npcPax->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, localPed);
		}else if(npcPax->m_pedStats != nil && npcPax->m_pedStats->m_temper > npcPax->m_pedStats->m_fear){
			npcPax->bGonnaKillTheCarJacker = true;
			npcPax->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, localPed);
		}else{
			npcPax->bFleeAfterExitingCar = true;
			npcPax->SetObjective(OBJECTIVE_FLEE_CHAR_ON_FOOT_TILL_SAFE, localPed);
		}
	}
}

void ReleaseDraggedOutPuller(int32 pullerRef)
{
	if(pullerRef < 0)
		return;
	CPedPool *pPool = CPools::GetPedPool();
	CPed *puller = (pPool != nil) ? pPool->GetAt(pullerRef) : nil;
	if(puller == nil || IsRemoteWorldReplicaPedRef(pullerRef))
		return;
	if(!puller->DyingOrDead())
		puller->bUsesCollision = true;
	if(RpClump *clump = SafeGetClump(puller); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
		if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
			CAnimBlendLink *link = clumpData->link.next;
			while(link != nil){
				CAnimBlendLink *nextLink = link->next;
				CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
				if(assoc != nil && (assoc->animId == ANIM_STD_CAR_OPEN_DOOR_LHS ||
				                    assoc->animId == ANIM_STD_CAR_OPEN_DOOR_RHS ||
				                    assoc->animId == ANIM_STD_CAR_PULL_OUT_PED_LHS ||
				                    assoc->animId == ANIM_STD_CAR_PULL_OUT_PED_LO_LHS ||
				                    assoc->animId == ANIM_STD_CAR_PULL_OUT_PED_RHS ||
				                    assoc->animId == ANIM_STD_CAR_PULL_OUT_PED_LO_RHS)){
					if(puller->m_pVehicleAnim == assoc)
						puller->m_pVehicleAnim = nil;
					delete assoc;
				}
				link = nextLink;
			}
		}
		if(!puller->DyingOrDead()){
			CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, ANIM_STD_IDLE, 8.0f);
			RpAnimBlendClumpUpdateAnimations(clump, 0.001f);
		}
	}
}

static void DriveDraggedOutPuller(CPed *puller, int32 pullerRef, CVehicle *veh, uint8_t seat,
                                  AnimationId targetAnim, float stageElapsedSec, float alignAlpha,
                                  bool holdIdleFacingTarget, const CVector &faceTargetWorld)
{
	if(puller == nil || veh == nil || puller->DyingOrDead() || IsRemoteWorldReplicaPedRef(pullerRef))
		return;

	// Suspend combat/seek AI so CPed::ProcessControl() cannot interrupt the door-open &
	// pull-out sequence with premature punches or movement.
	puller->ClearAttack();
	puller->ClearAimFlag();
	puller->ClearObjective();
	puller->SetObjective(OBJECTIVE_NONE);
	puller->SetPedState(PED_IDLE);
	puller->SetMoveState(PEDMOVE_STILL);
	puller->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	puller->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	puller->SetAttackTimer(2000);
	puller->SetShootTimer(2000);
	puller->bUsesCollision = false;

	int32 doorNode = CAR_DOOR_RF;
	eDoors door = DOOR_FRONT_RIGHT;
	ResolveSeatDoorNodeAndDoor(veh, seat, doorNode, door);
	CVector doorSpot = veh->IsCar()
		? CPed::GetPositionToOpenCarDoor(veh, static_cast<uint32>(doorNode), 1.0f)
		: puller->GetPosition();
	bool groundFound = false;
	const float gz = CWorld::FindGroundZFor3DCoord(doorSpot.x, doorSpot.y, doorSpot.z + 1.2f, &groundFound);
	if(groundFound && std::fabs(gz - doorSpot.z) < 4.5f)
		doorSpot.z = gz + std::max(0.85f, puller->GetDistanceFromCentreOfMassToBaseOfModel());
	const float a = std::clamp(alignAlpha, 0.0f, 1.0f);
	const CVector blendedPos = gPaxDragPullerStartPos + (doorSpot - gPaxDragPullerStartPos) * a;
	puller->SetPosition(ClampToSafeWorldSectorBounds({ blendedPos.x, blendedPos.y, blendedPos.z }));
	puller->m_pCurSurface = nil;
	puller->m_pCurrentPhysSurface = nil;

	// Match CPed::LineUpPedWithCar() (PedAI.cpp:3056-3071): CAR_OPEN_DOOR_* and CAR_PULL_OUT_PED_*
	// are authored facing parallel to the car's forward axis; once the pull animation finishes,
	// turn toward the ejected player on the pavement.
	float targetHeading = veh->GetForward().Heading();
	if(holdIdleFacingTarget){
		const CVector toTarget = faceTargetWorld - blendedPos;
		if(toTarget.MagnitudeSqr2D() > 1e-4f)
			targetHeading = std::atan2(-toTarget.x, toTarget.y);
	}
	puller->m_fRotationCur = targetHeading;
	puller->m_fRotationDest = targetHeading;
	puller->SetHeading(targetHeading);
	puller->GetMatrix().UpdateRW();
	puller->UpdateRwFrame();
	puller->RemoveAndAdd();

	RpClump *clump = SafeGetClump(puller);
	if(clump == nil || !RpAnimBlendClumpIsInitialized(clump))
		return;
	if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
		CAnimBlendLink *link = clumpData->link.next;
		while(link != nil){
			CAnimBlendLink *nextLink = link->next;
			CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
			if(assoc != nil && assoc->animId != targetAnim){
				if(puller->m_pVehicleAnim == assoc)
					puller->m_pVehicleAnim = nil;
				delete assoc;
			}
			link = nextLink;
		}
	}
	const bool animChanged = (static_cast<int32>(targetAnim) != gPaxDragPullerAnimId);
	CAnimBlendAssociation *active = RpAnimBlendClumpGetAssociation(clump, targetAnim);
	if(animChanged || active == nil){
		active = CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, targetAnim, 100.0f);
		gPaxDragPullerAnimId = static_cast<int32>(targetAnim);
		if(auto hpIt = gHostedPedRefToTempId.find(pullerRef); hpIt != gHostedPedRefToTempId.end()){
			if(auto htIt = gHostedByTempId.find(hpIt->second); htIt != gHostedByTempId.end())
				htIt->second.urgent = true;
		}
	}
	if(active != nil){
		active->blendAmount = 1.0f;
		active->blendDelta = 0.0f;
		active->flags &= ~(ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE);
		if(holdIdleFacingTarget){
			active->speed = 1.0f;
			active->flags |= (ASSOC_RUNNING | ASSOC_REPEAT);
		}else{
			const float totalLen = (active->hierarchy != nil && active->hierarchy->totalLength > 0.05f)
				? active->hierarchy->totalLength
				: 1.0f;
			active->speed = 1.0f;
			active->flags |= ASSOC_RUNNING;
			active->flags &= ~ASSOC_REPEAT;
			active->SetCurrentTime(std::clamp(stageElapsedSec, 0.0f, totalLen));
		}
	}
	RpAnimBlendClumpUpdateAnimations(clump, 0.001f);
}

void StepLocalPassengerPostDragPullerHold(uint32_t nowMs)
{
	if(gPaxDragPostHoldPullerRef < 0)
		return;
	CPedPool *pPool = CPools::GetPedPool();
	CPed *puller = (pPool != nil) ? pPool->GetAt(gPaxDragPostHoldPullerRef) : nil;
	CPlayerPed *localPed = FindPlayerPed();
	if(puller == nil || puller->DyingOrDead() || IsRemoteWorldReplicaPedRef(gPaxDragPostHoldPullerRef) ||
	   localPed == nil || IsLocalPlayerDeadOrBusted(localPed)){
		gPaxDragPostHoldPullerRef = -1;
		gPaxDragPostHoldUntilMs = 0;
		return;
	}
	if(localPed->m_nPedState == PED_GETUP && nowMs < gPaxDragPostHoldUntilMs){
		puller->ClearAttack();
		puller->ClearAimFlag();
		puller->ClearObjective();
		puller->SetObjective(OBJECTIVE_NONE);
		puller->SetPedState(PED_IDLE);
		puller->SetMoveState(PEDMOVE_STILL);
		puller->SetMoveSpeed(0.0f, 0.0f, 0.0f);
		puller->SetAttackTimer(500);
		puller->SetShootTimer(500);
		const CVector toPlayer = localPed->GetPosition() - puller->GetPosition();
		if(toPlayer.MagnitudeSqr2D() > 1e-4f)
			puller->m_fRotationDest = std::atan2(-toPlayer.x, toPlayer.y);
		return;
	}
	gPaxDragPostHoldPullerRef = -1;
	gPaxDragPostHoldUntilMs = 0;
	if(puller->IsPedInControl()){
		puller->SetAttackTimer(0);
		puller->SetShootTimer(0);
		puller->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, localPed);
		puller->SetObjectiveTimer(20000);
	}
}

void StartLocalPassengerDragOut(CVehicle *veh, uint16_t paxVehId, uint8_t seat,
                                CPed *puller, bool isPoliceArrest, uint32_t nowMs)
{
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil || veh == nil)
		return;
	const bool rightSide = (seat == 1 || seat == 3);
	int32 doorNode = CAR_DOOR_RF;
	eDoors door = DOOR_FRONT_RIGHT;
	ResolveSeatDoorNodeAndDoor(veh, seat, doorNode, door);
	const bool doorAlreadyOpen =
		!veh->IsCar() || veh->IsDoorMissing(door) || veh->IsDoorFullyOpen(door);
	float openDoorSec = 0.0f;
	if(!doorAlreadyOpen){
		openDoorSec = 0.55f;
		const AnimationId openAnim = rightSide ? ANIM_STD_CAR_OPEN_DOOR_RHS : ANIM_STD_CAR_OPEN_DOOR_LHS;
		if(CAnimBlendAssociation *tmpl = CAnimManager::GetAnimAssociation(ASSOCGRP_STD, openAnim)){
			if(tmpl->hierarchy != nil && tmpl->hierarchy->totalLength > 0.25f)
				openDoorSec = std::clamp(tmpl->hierarchy->totalLength, 0.40f, 0.75f);
		}
	}

	const int32 pullerRef = (puller != nil) ? CPools::GetPedRef(puller) : -1;
	if(puller != nil){
		if(isPoliceArrest && puller->m_nPedType == PEDTYPE_COP){
			switch(static_cast<CCopPed *>(puller)->m_nCopType){
			case COP_FBI:  puller->Say(SOUND_PED_ARREST_FBI); break;
			case COP_SWAT: puller->Say(SOUND_PED_ARREST_SWAT); break;
			default:       puller->Say(SOUND_PED_ARREST_COP); break;
			}
		}else{
			puller->Say(SOUND_PED_CAR_JACKING);
		}
		gPaxDragPullerStartPos = puller->GetPosition();
		if(!IsRemoteWorldReplicaPedRef(pullerRef)){
			puller->ClearAttack();
			puller->ClearAimFlag();
			puller->ClearObjective();
			puller->SetObjective(OBJECTIVE_NONE);
			puller->SetPedState(PED_IDLE);
			puller->SetMoveState(PEDMOVE_STILL);
			puller->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			puller->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			puller->SetAttackTimer(3000);
			puller->SetShootTimer(3000);
			puller->bUsesCollision = false;
		}
	}
	localPed->Say(SOUND_PED_CAR_JACKED);
	if(isPoliceArrest){
		if(IsActive()){
			EnsureMultiplayerRestartPoints();
			ArmAllWantedPeerHolds(0u, nowMs);
		}
		localPed->m_bCanBeDamaged = false;
	}
	gPassengerPhase = PassengerTransitionPhase::DraggedOut;
	gPaxTransStartMs = nowMs;
	gPaxExitVehId = paxVehId;
	gPaxExitSeat = seat;
	gPaxDragIsArrest = isPoliceArrest;
	gPaxDragPullerRef = pullerRef;
	gPaxDragPullerAnimId = -1;
	gPaxDragOpenDoorSec = openDoorSec;
	gPaxDragPostHoldPullerRef = -1;
	gPaxDragPostHoldUntilMs = 0;
	gLocalPassengerAnimId = -1;
}

bool OnDistributedTryArrestLocalPassenger(CVehicle *veh, CCopPed *cop)
{
	if(veh == nil || cop == nil)
		return false;
	const uint16_t activeVehId = (IsActive() && gClient) ? gClient->LocalVehicleId() : kSpPassengerSentinelVehId;
	if(!IsLocalPlayerPassenger() || activeVehId == kInvalidEntityId)
		return false;
	if(gPassengerPhase == PassengerTransitionPhase::DraggedOut)
		return true;
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil || IsLocalPlayerDeadOrBusted(localPed) ||
	   localPed->m_pWanted == nil || localPed->m_pWanted->GetWantedLevel() <= 0)
		return false;
	const uint32_t nowMs = SessionClockMs();
	if(nowMs - gLastPassengerArrestMs < 3000u)
		return true;
	const float carSpdMps = veh->GetMoveSpeed().Magnitude() * 50.0f;
	if(carSpdMps > 2.8f)
		return true; // Moving too fast for a cop to open the passenger door cleanly.

	gLastPassengerArrestMs = nowMs;
	uint8_t curSeat = 1u;
	GetLocalPassengerVehicleAndSeat(nullptr, &curSeat);
	StartLocalPassengerDragOut(veh, activeVehId, curSeat, cop, true, nowMs);
	return true;
}

void StepLocalPassengerThreatAndArrest(uint32_t nowMs)
{
	if(!IsLocalPlayerPassenger() || gPassengerPhase != PassengerTransitionPhase::Seated)
		return;
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil || IsLocalPlayerDeadOrBusted(localPed))
		return;

	CVehicle *paxVeh = nil;
	uint8_t pSeat = 7;
	if(!GetLocalPassengerVehicleAndSeat(&paxVeh, &pSeat) || paxVeh == nil)
		return;
	const uint16_t paxVehId = (IsActive() && gClient) ? gClient->LocalVehicleId() : kSpPassengerSentinelVehId;
	if(paxVehId == kInvalidEntityId)
		return;

	const float carSpdMps = paxVeh->GetMoveSpeed().Magnitude() * 50.0f;
	if(carSpdMps > 3.8f)
		return; // Too fast for on-foot cops or peds to grab the passenger door.

	const CVector doorWorldPos = ComputeSafeDoorExitWorldPos(paxVeh, pSeat, localPed);
	const CVector paxPos = localPed->GetPosition();
	const bool rightSide = (pSeat == 1 || pSeat == 3);
	CWanted *wanted = localPed->m_pWanted;
	const int wantedLevel = (wanted != nil && !wanted->m_bIgnoredByCops && !wanted->m_bIgnoredByEveryone)
		? wanted->GetWantedLevel()
		: 0;

	CPedPool *pPool = CPools::GetPedPool();
	if(pPool == nil)
		return;

	for(int32 i = 0; i < pPool->GetSize(); ++i){
		CPed *p = pPool->GetSlot(i);
		if(p == nil || p == localPed || p->IsPlayer() || p->DyingOrDead() || p->bInVehicle || p->bRemoveFromWorld)
			continue;
		const int32 pedRef = CPools::GetPedRef(p);
		if(IsRemoteAvatarPedRef(pedRef))
			continue;

		const CVector pPos = p->GetPosition();
		const float dz = std::fabs(pPos.z - doorWorldPos.z);
		if(dz > 2.2f)
			continue;
		const float dDoor = std::hypot(pPos.x - doorWorldPos.x, pPos.y - doorWorldPos.y);
		if(dDoor > 15.0f)
			continue;
		const float dPax = std::hypot(pPos.x - paxPos.x, pPos.y - paxPos.y);

		uint8_t remoteAnimState = 0;
		const bool isRemoteReplica = IsRemoteWorldReplicaPedRef(pedRef, &remoteAnimState);
		const bool standingInControl =
			p->m_nPedState != PED_FALL &&
			p->m_nPedState != PED_GETUP &&
			p->m_nPedState != PED_STAGGER &&
			p->m_nPedState != PED_DIE &&
			p->m_nPedState != PED_DEAD;

		// 1. Police arresting a wanted local passenger (since localPed->bInVehicle is false,
		//    CCopPed's stock FindPlayerVehicle() path cannot reach a passenger seat directly).
		if(p->m_nPedType == PEDTYPE_COP){
			if(wantedLevel <= 0)
				continue;
			CCopPed *cop = static_cast<CCopPed *>(p);
			if(carSpdMps <= 2.8f && standingInControl &&
			   (dDoor <= 2.6f || dPax <= 3.2f) &&
			   (nowMs - gLastPassengerArrestMs >= 3000u)){
				if(OnDistributedTryArrestLocalPassenger(paxVeh, cop))
					return;
			}
			// Guide nearby locally-owned pursuing cops cleanly to the passenger's actual door
			// rather than letting them bump into the car's solid chassis center.
			if(!isRemoteReplica && cop->IsPedInControl() && cop->m_nPedState != PED_ARREST_PLAYER &&
			   (cop->m_bIsInPursuit || dDoor <= 10.0f)){
				const float guideRadius = (wantedLevel == 1) ? 14.0f : 8.5f;
				const bool activelyShootingFar =
					(wantedLevel >= 2) &&
					(cop->m_nPedState == PED_ATTACK || cop->m_nPedState == PED_AIM_GUN) &&
					(dDoor > 6.0f);
				if(!activelyShootingFar && dDoor > 2.0f && dDoor <= guideRadius){
					const bool alreadySeekingDoor =
						(cop->m_nPedState == PED_SEEK_POS) &&
						((cop->m_vecSeekPos - doorWorldPos).MagnitudeSqr2D() <= 1.44f);
					if(!alreadySeekingDoor){
						cop->SetSeek(doorWorldPos, 1.2f);
						cop->SetMoveState(PEDMOVE_RUN);
					}
				}
			}
			continue;
		}

		// 2. Hostile / retaliating non-cop peds pulling the local player out of a passenger seat.
		const bool targetsLocal = (p->m_pedInObjective == localPed) || (p->m_threatEntity == localPed);
		const bool aggressiveLocalState =
			p->m_nPedState == PED_ATTACK ||
			p->m_nPedState == PED_FIGHT ||
			p->m_nPedState == PED_SEEK_ENTITY ||
			p->m_nPedState == PED_SEEK_POS ||
			p->m_objective == OBJECTIVE_KILL_CHAR_ON_FOOT ||
			p->m_objective == OBJECTIVE_KILL_CHAR_ANY_MEANS;
		const bool carjackingThisCar =
			(p->m_nPedState == PED_CARJACK || p->m_nPedState == PED_SEEK_CAR || p->m_nPedState == PED_OPEN_DOOR) &&
			(p->m_pSeekTarget == paxVeh || p->m_carInObjective == paxVeh) &&
			(p->m_threatEntity == localPed || p->bGonnaKillTheCarJacker);
		const bool remoteHostileAtDoor =
			isRemoteReplica &&
			(remoteAnimState == static_cast<uint8_t>(NetPedAnimState::MeleeAttack) ||
			 remoteAnimState == static_cast<uint8_t>(NetPedAnimState::Carjacking));
		const bool hostileToLocal = (targetsLocal && aggressiveLocalState) || carjackingThisCar || remoteHostileAtDoor;
		if(!hostileToLocal)
			continue;

		if(carSpdMps <= 2.8f && standingInControl &&
		   (nowMs - gLastPassengerPullOutMs >= 2500u) &&
		   (dDoor <= 2.4f || dPax <= 2.9f)){
			gLastPassengerPullOutMs = nowMs;
			StartLocalPassengerDragOut(paxVeh, paxVehId, pSeat, p, false, nowMs);
			return;
		}

		// Guide nearby unarmed/melee hostile peds around the bumper directly to the passenger door.
		if(!isRemoteReplica && dDoor > 2.0f && dDoor <= 9.0f &&
		   p->IsPedInControl() && p->GetWeapon()->m_eWeaponType <= WEAPONTYPE_BASEBALLBAT){
			const bool alreadySeekingDoor =
				(p->m_nPedState == PED_SEEK_POS) &&
				((p->m_vecSeekPos - doorWorldPos).MagnitudeSqr2D() <= 1.44f);
			if(!alreadySeekingDoor){
				p->SetSeek(doorWorldPos, 1.2f);
				p->SetMoveState(PEDMOVE_RUN);
			}
		}
	}
}

// ============================================================================
// Phase V3-11: Story / Mission Co-op Runtime (Lead Script Authority, Multi-Player
// Objective Opcodes, Synced Cutscenes, Downed/Revive, Shared Garages & Save Mirror)
// ============================================================================

std::string GetActiveSavePrefixString()
{
	std::string prefix;
	if(DefaultPCSaveFileName[0] != '\0'){
		prefix = DefaultPCSaveFileName;
	}else{
		const char *root = platform::storageRoot();
		if(root != nullptr && root[0] != '\0')
			prefix = std::string(root) + "/";
	}
	for(char &c : prefix){
		if(c == '\\') c = '/';
	}
	return prefix;
}

void ClearSyncedCoopMissionBlips()
{
	for(int32 b : gSyncedCoopMissionBlips){
		if(b != 0)
			CRadar::ClearBlip(b);
	}
	gSyncedCoopMissionBlips.clear();
}

void RestoreHiddenCutsceneStaticDoors()
{
	if(gHiddenCutsceneStaticDoorRefs.empty())
		return;
	if(CObjectPool *oPool = CPools::GetObjectPool()){
		for(int32 oref : gHiddenCutsceneStaticDoorRefs){
			if(CObject *obj = oPool->GetAt(oref))
				obj->bIsVisible = true;
		}
	}
	gHiddenCutsceneStaticDoorRefs.clear();
}

void ClearSyncedCoopMissionObjects()
{
	if(!gSyncedCoopMissionObjectRefs.empty()){
		if(CObjectPool *oPool = CPools::GetObjectPool()){
			ScopedReplicaGuard guard;
			for(int32 oref : gSyncedCoopMissionObjectRefs){
				if(CObject *obj = oPool->GetAt(oref)){
					CWorld::Remove(obj);
					delete obj;
				}
			}
		}
		gSyncedCoopMissionObjectRefs.clear();
	}
	if(!gHiddenByMissionObjectObjRefs.empty()){
		if(CObjectPool *oPool = CPools::GetObjectPool()){
			for(int32 oref : gHiddenByMissionObjectObjRefs){
				if(CObject *obj = oPool->GetAt(oref)){
					obj->bIsVisible = true;
					obj->bUsesCollision = true;
				}
			}
		}
		gHiddenByMissionObjectObjRefs.clear();
	}
	if(!gHiddenByMissionObjectBldgRefs.empty()){
		if(CBuildingPool *bPool = CPools::GetBuildingPool()){
			for(int32 bref : gHiddenByMissionObjectBldgRefs){
				if(CBuilding *b = bPool->GetAt(bref)){
					b->bIsVisible = true;
					b->bUsesCollision = true;
				}
			}
		}
		gHiddenByMissionObjectBldgRefs.clear();
	}
	if(!gHiddenByMissionObjectDummyRefs.empty()){
		if(CDummyPool *dPool = CPools::GetDummyPool()){
			for(int32 dref : gHiddenByMissionObjectDummyRefs){
				if(CDummy *d = dPool->GetAt(dref)){
					d->bIsVisible = true;
					d->bUsesCollision = true;
				}
			}
		}
		gHiddenByMissionObjectDummyRefs.clear();
	}
}

bool gCoopDownedLockedControls = false;
bool gCoopSpectateCamActive = false;
uint8_t gCoopSpectateTargetPid = kInvalidPlayerId;
bool gCoopSpectatePrevLatch = false;
bool gCoopSpectateNextLatch = false;
bool gPrevCoopTeamWipedSeen = false;
bool gWasLocalScriptLeadPrev = false;
std::string gLastLeadSyncedSubtitle;
std::string gLastLeadSyncedBigTitle;
std::string gLastLeadSyncedPagerText;
uint16_t gLastLeadSyncedPagerSeq = 0u;
uint32_t gLastLeadNativePagerSeq = 0u;
uint16_t gLeadActivePagerSeq = 0u;
uint32_t gLeadPagerBroadcastUntilMs = 0u;
std::string gActiveLeadNativePagerText;
std::string gLastNonLeadAppliedSubtitle;
bool gNonLeadAppliedCutsceneSubtitle = false;
std::string gLastNonLeadAppliedBigTitle;
std::string gLastNonLeadAppliedPagerText;
uint16_t gLastNonLeadAppliedPagerSeq = 0u;
uint32_t gLastCrewWarpSentMs = 0u;
uint32_t gLastNonLeadMissionObjDmgMs = 0u;
uint32_t gLastNonLeadIeGarageMs = 0u;
struct SyncedCoopMissionPickup {
	uint16_t modelId = 0;
	Vec3 pos{};
	int32 objRef = -1;
};
struct LocallyCollectedCoopPickup {
	uint16_t modelId = 0;
	Vec3 pos{};
	uint32_t suppressUntilMs = 0;
};
std::vector<SyncedCoopMissionPickup> gSyncedCoopMissionPickups;
std::vector<LocallyCollectedCoopPickup> gLocallyCollectedCoopPickups;
uint32_t gLastAppliedMissionPickupsHash = 0u;
uint32_t gLastMissionPickupForwardMs = 0;
std::unordered_set<uint8_t> gRestoredCoopCrewPeers;

void ClearSyncedCoopMissionPickups()
{
	if(!gSyncedCoopMissionPickups.empty()){
		if(CObjectPool *oPool = CPools::GetObjectPool()){
			ScopedReplicaGuard guard;
			for(const auto &sp : gSyncedCoopMissionPickups){
				if(sp.objRef >= 0){
					if(CObject *obj = oPool->GetAt(sp.objRef)){
						CWorld::Remove(obj);
						delete obj;
					}
				}
			}
		}
		gSyncedCoopMissionPickups.clear();
	}
	gLastAppliedMissionPickupsHash = 0u;
}

std::string WideToCleanAsciiCoop(const wchar *w, size_t maxLen)
{
	if(w == nil)
		return {};
	std::string out;
	out.reserve(std::min<size_t>(maxLen, 64u));
	while(*w != 0 && out.size() < maxLen){
		const uint16 ch = static_cast<uint16>(*w++);
		if(ch == '~'){
			const uint16 tagCh = static_cast<uint16>(*w);
			const bool isNewline = (tagCh == 'n' || tagCh == 'N') && w[1] == '~';
			while(*w != 0 && *w != '~')
				++w;
			if(*w == '~')
				++w;
			if(isNewline && !out.empty() && out.back() != ' ')
				out.push_back(' ');
			continue;
		}
		if(ch == '\r' || ch == '\n' || ch == '\t'){
			if(!out.empty() && out.back() != ' ')
				out.push_back(' ');
		}else if(ch >= 0x20u && ch < 0x7Fu){
			out.push_back(static_cast<char>(ch));
		}
	}
	while(!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

// Preserves GTA III single-letter subtitle color/newline tags (~r~, ~b~, ~y~, ~g~, ~w~, ~p~, ~l~, ~h~, ~s~, ~n~)
// while stripping keybind/input tokens (~k~...~) and non-printable bytes so non-lead subtitles match Lead identically.
std::string WideToSubtitleAsciiPreserveColors(const wchar *w, size_t maxLen)
{
	if(w == nil)
		return {};
	std::string out;
	out.reserve(std::min<size_t>(maxLen, 96u));
	while(*w != 0 && out.size() < maxLen){
		const uint16 ch = static_cast<uint16>(*w++);
		if(ch == '~'){
			const uint16 code = static_cast<uint16>(*w);
			if(code != 0 && w[1] == '~'){
				const char c = static_cast<char>(code);
				const bool keepTag = (c == 'r' || c == 'R' || c == 'g' || c == 'G' ||
				                      c == 'b' || c == 'B' || c == 'w' || c == 'W' ||
				                      c == 'y' || c == 'Y' || c == 'p' || c == 'P' ||
				                      c == 'l' || c == 'L' || c == 'h' || c == 'H' ||
				                      c == 's' || c == 'S' || c == 'n' || c == 'N');
				w += 2;
				if(keepTag && out.size() + 3u <= maxLen){
					out.push_back('~');
					out.push_back(c);
					out.push_back('~');
				}
				continue;
			}
			while(*w != 0 && *w != '~')
				++w;
			if(*w == '~')
				++w;
			continue;
		}
		if(ch == '\r' || ch == '\n' || ch == '\t'){
			if(!out.empty() && out.back() != ' ')
				out.push_back(' ');
		}else if(ch >= 0x20u && ch < 0x7Fu){
			out.push_back(static_cast<char>(ch));
		}
	}
	while(!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

std::string ResolveCrewMemberDisplayName(uint8_t pid)
{
	if(gClient){
		for(const auto &r : gClient->LastScoreboard()){
			if(r.playerId == pid && !r.name.empty())
				return r.name;
		}
	}
	return "P" + std::to_string(unsigned(pid));
}

void ReleaseStoryCoopDownedAndSpectatePresentation()
{
	if(gCoopSpectateCamActive){
		gCoopSpectateCamActive = false;
		gCoopSpectateTargetPid = kInvalidPlayerId;
		if(!CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing() && !gLocalApplyingScriptedCam){
			TheCamera.RestoreWithJumpCut();
		}
	}
	if(gCoopDownedLockedControls){
		gCoopDownedLockedControls = false;
		if(CPad *pad = CPad::GetPad(0)){
			if(!CCutsceneMgr::IsRunning() && !gLocalApplyingScriptedCam)
				pad->SetEnablePlayerControls(PLAYERCONTROL_CUTSCENE);
		}
	}
}

void ApplyRestoredCoopCrewProfile(const coopsave::CoopPlayerProfileEntry &prof)
{
	CWorld::Players[0].m_nMoney = prof.money;
	if(CPlayerPed *lp = FindPlayerPed()){
		lp->m_fHealth = std::clamp(static_cast<float>(prof.health), 50.0f, 100.0f);
		lp->m_fArmour = std::clamp(static_cast<float>(prof.armour), 0.0f, 100.0f);
		for(int s = 1; s < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS && s < 13; ++s){
			if((prof.weaponMask & (1u << s)) != 0u){
				const int32 ammo = (prof.weaponAmmo[s] > 0u) ? static_cast<int32>(prof.weaponAmmo[s]) : 60;
				GiveWeaponLoaded(lp, static_cast<eWeaponType>(s), ammo);
			}
		}
	}
}

void ResetStoryCoopRuntimeState()
{
	ReleaseStoryCoopDownedAndSpectatePresentation();
	ClearSyncedCoopMissionBlips();
	RestoreHiddenCutsceneStaticDoors();
	ClearSyncedCoopMissionObjects();
	ClearSyncedCoopMissionPickups();
	gScaledMissionPedRefs.clear();
	gLocallyCollectedCoopPickups.clear();
	gLastMissionPickupForwardMs = 0;
	gRestoredCoopCrewPeers.clear();
	gLastLeadSyncedSubtitle.clear();
	gLastLeadSyncedBigTitle.clear();
	gLastLeadSyncedPagerText.clear();
	gLastLeadSyncedPagerSeq = 0u;
	gLastLeadNativePagerSeq = QuestPagerInbox::Instance().LatestNativePagerSeq();
	gLeadActivePagerSeq = 0u;
	gLeadPagerBroadcastUntilMs = 0u;
	gActiveLeadNativePagerText.clear();
	gLastNonLeadAppliedSubtitle.clear();
	if(gNonLeadAppliedCutsceneSubtitle){
		gNonLeadAppliedCutsceneSubtitle = false;
		static wchar sEmptyHudMsg[1] = { 0 };
		CHud::SetMessage(sEmptyHudMsg);
	}
	gLastNonLeadAppliedBigTitle.clear();
	gLastNonLeadAppliedPagerText.clear();
	gLastNonLeadAppliedPagerSeq = 0u;
	gLastCrewWarpSentMs = 0u;
	gLastNonLeadMissionObjDmgMs = 0u;
	gLastNonLeadIeGarageMs = 0u;
	gCoopSpectatePrevLatch = false;
	gCoopSpectateNextLatch = false;
	gPrevCoopTeamWipedSeen = false;
	gWasLocalScriptLeadPrev = false;
	gLastLeadSpecialNames = {};
	gAppliedCoopSpecialNames = {};
	gLeadHighlightedAreas.clear();
	gLastSentNpcPaxByVehNetId.clear();
	gLeadCutsceneHeads.clear();
	gPendingCutsceneSeekMs = 0;
	gPrevLeadScriptedCamActive = false;
	gLastLeadScriptedCamSendMs = 0;
	gLocalApplyingScriptedCam = false;
	gHasLastCutsceneStreamCamPos = false;
	gPrevLeadPrisonOutfit = false;
	gPrevAppliedPrisonOutfit = false;
	gPrevLeadPlayingIntro = false;
	gNonLeadIntroTrafficSuppressed = false;
	gHasInitializedCoopWorldReloadSeq = false;
	gLastAppliedCoopWorldReloadSeq = 0;
	gPendingCoopReloadRegroup = false;
	gPendingCoopReloadIsNewGame = false;
	gPendingCoopReloadRegroupSinceMs = 0;
	gCoopReloadOldLeadPos = {};
	ReleaseCutsceneSavedVehiclePin(gPreCutsceneSavedState);
	gPreCutsceneSavedState = {};
	ReleaseCutsceneSavedVehiclePin(gPendingLeadPromotionRegroup.cutsceneSavedState);
	gPendingLeadPromotionRegroup = {};
	gPendingCoopPassengerFollow = {};
	gHasInitializedNonLeadMissionSeq = false;
	gLastNonLeadMissionSeq = 0u;
	gLastCutsceneEndMissionSeq = 0u;
	gLastLeadYieldSentMsByPid.clear();
	gLastLeadGarageTrapCheckMs = 0u;
	gLastLeadGarageRescueSentMsByPid.clear();
	gCutsceneEndedWithoutRegroupSinceMs = 0u;
	gNonLeadInsideSealedGarageSinceMs = 0u;
	gLastNonLeadGarageSelfRescueMs = 0u;
	gLastLeadBuildingSwapHash = 0;
	gLastAppliedBuildingSwapHash = 0;
	gLastLeadMissionObjectsHash = 0;
	gLastAppliedMissionObjectsHash = 0;
	gLocalCoopDowned = false;
	gLocalCoopSpectating = false;
	gPrevLocalCoopLifeState = CoopPlayerLifeState::Alive;
	gHandledCoopTeamWipe = false;
	gReportedLocalBustedInMission = false;
	gLeadHadMissionFlagScript = false;
	gLeadOrphanOnMissionSinceMs = 0;
	gPrevLeadOnMission = false;
#ifdef MISSION_REPLAY
	AllowMissionReplay = MISSION_RETRY_STAGE_NORMAL;
	doingMissionRetry = false;
	WaitForMissionActivate = 0;
	WaitForSave = 0;
#endif
	gPrevLeadCutsceneRunning = false;
	gLastLeadCutsceneName.clear();
	gCoopMissionSeq = 0;
	gLastCoopMissionStateSyncMs = 0;
	gLastCoopMissionBlipSyncMs = 0;
	gLastCoopGarageSyncMs = 0;
	gLastCoopProfileSyncMs = 0;
	gLastCoopRevivePulseMs = 0;
	gCoopSaveTxActive = false;
	gCoopSaveTxBytes.clear();
	gCoopSaveTxNextChunk = 0;
	gCoopSaveRxAssembler.Reset();
}

coopsave::CoopPlayerProfileEntry CaptureLocalPlayerProfile()
{
	coopsave::CoopPlayerProfileEntry pe{};
	pe.playerName = gLocalPlayerName.empty() ? "HostVR" : gLocalPlayerName;
	pe.money = CWorld::Players[0].m_nMoney;
	pe.avatarId = GetLocalAvatarModelId();
	if(CPlayerPed *lp = FindPlayerPed()){
		pe.health = static_cast<uint8_t>(std::clamp(lp->m_fHealth, 1.0f, 100.0f));
		pe.armour = static_cast<uint8_t>(std::clamp(lp->m_fArmour, 0.0f, 100.0f));
		pe.weaponMask = 0u;
		for(int s = 0; s < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS && s < 13; ++s){
			const CWeapon &w = lp->m_weapons[s];
			if(w.m_eWeaponType != WEAPONTYPE_UNARMED){
				pe.weaponMask |= static_cast<uint16_t>(1u << s);
				pe.weaponAmmo[s] = static_cast<uint16_t>(std::clamp<int32>(w.m_nAmmoTotal, 0, 9999));
			}
		}
	}
	return pe;
}

bool TriggerCoopSaveAndMirrorSync(const std::string &overridePath, bool isAutosave, std::string *outNotice)
{
	if(!gClient || !gClient->IsLocalScriptLead())
		return false;
	if(FindPlayerPed() == nil || CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing()){
		if(outNotice) *outNotice = "CANNOT SAVE DURING CUTSCENE";
		return false;
	}
	if(!isAutosave && CTheScripts::IsPlayerOnAMission()){
		if(outNotice) *outNotice = "FINISH MISSION BEFORE SAVING";
		return false;
	}
	const std::string savePrefix = GetActiveSavePrefixString();
	const std::string coopDir = coopsave::ResolveCoopDirectoryFromSavePrefix(savePrefix);
	std::error_code ec;
	std::filesystem::create_directories(std::filesystem::u8path(coopDir), ec);

	const std::string targetPath = !overridePath.empty()
		? overridePath
		: (isAutosave ? coopsave::CoopAutosavePath(coopDir)
		              : (!gActiveCoopSavePath.empty() ? gActiveCoopSavePath : coopsave::CoopAutosavePath(coopDir)));
	if(targetPath.empty() || targetPath.size() >= sizeof(LoadFileName))
		return false;

	const std::string tmpPath = targetPath + ".coop.tmp";
	CFileMgr::SetDir("");
	const int file = CFileMgr::OpenFile(tmpPath.c_str(), "wb");
	if(file == 0)
		return false;
	CGame::TidyUpMemory(true, false);
#ifdef MISSION_REPLAY
	const int8 prevQuickSave = IsQuickSave;
	IsQuickSave = SAVE_TYPE_QUICKSAVE;
#endif
	const bool ok = GenericSave(file);
#ifdef MISSION_REPLAY
	IsQuickSave = prevQuickSave;
#endif
	const bool closedOk = (CFileMgr::CloseFile(file) == 0);
	const bool valid = ok && closedOk && VerifyTempSaveFile(tmpPath);
	if(!valid){
		std::remove(tmpPath.c_str());
		if(outNotice) *outNotice = "CO-OP SAVE FAILED";
		return false;
	}

	std::filesystem::rename(std::filesystem::u8path(tmpPath), std::filesystem::u8path(targetPath), ec);
	if(ec){
		std::filesystem::remove(std::filesystem::u8path(targetPath), ec);
		ec.clear();
		std::filesystem::rename(std::filesystem::u8path(tmpPath), std::filesystem::u8path(targetPath), ec);
		if(ec){
			std::remove(tmpPath.c_str());
			return false;
		}
	}

	if(gActiveCoopCampaignId == 0u)
		gActiveCoopCampaignId = coopsave::GenerateCampaignId(static_cast<uint64_t>(SessionClockMs()));
	gActiveCoopMeta.campaignId = gActiveCoopCampaignId;
	gActiveCoopMeta.upstateVariant = QuestUpstate::Active();
	gActiveCoopMeta.leadPlayerName = gLocalPlayerName.empty() ? "HostVR" : gLocalPlayerName;
	gActiveCoopMeta.difficultyPreset = static_cast<uint8_t>(gClient->ServerManifest().coopDifficulty);
	gActiveCoopMeta.sharedLives = gClient->ServerManifest().coopSharedLives;
	gActiveCoopMeta.hiddenPackagesCollected = static_cast<uint16_t>(std::clamp<int32>(CWorld::Players[0].m_nCollectedPackages, 0, 100));
	gActiveCoopMeta.updatedUnixSec = static_cast<uint64_t>(std::time(nullptr));
	gActiveCoopMeta.isSyncedMirror = false;
	if(CStats::LastMissionPassedName[0] != '\0'){
		const wchar *wtitle = TheText.Get(CStats::LastMissionPassedName);
		std::string ascii;
		if(wtitle != nil){
			for(int i = 0; i < 48 && wtitle[i] != 0; ++i){
				if(wtitle[i] >= 0x20 && wtitle[i] < 0x7F)
					ascii.push_back(static_cast<char>(wtitle[i]));
			}
		}
		if(!ascii.empty())
			gActiveCoopMeta.lastMissionName = ascii;
	}
	coopsave::UpsertCrewProfile(gActiveCoopMeta, CaptureLocalPlayerProfile());
	coopsave::WriteMetadataAtomic(coopsave::MetaPathForSave(targetPath), gActiveCoopMeta);

	// Queue chunked BLAKE2b-256 verified mirror transfer to all joined non-lead crew members.
	if(!gRemoteProxies.empty()){
		std::ifstream rf(targetPath, std::ios::binary);
		if(rf){
			std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(rf)), std::istreambuf_iterator<char>());
			if(!bytes.empty() && bytes.size() <= kCoopSaveMaxBytes){
				gCoopSaveTxBytes = std::move(bytes);
				gCoopSaveTxMeta = CoopSaveChunkMetaPacket{};
				gCoopSaveTxMeta.transferId = gNextCoopSaveTransferId++;
				gCoopSaveTxMeta.campaignId = gActiveCoopCampaignId;
				gCoopSaveTxMeta.upstateVariant = QuestUpstate::Active();
				gCoopSaveTxMeta.totalBytes = static_cast<uint32_t>(gCoopSaveTxBytes.size());
				gCoopSaveTxMeta.totalChunks = static_cast<uint16_t>(
					(gCoopSaveTxBytes.size() + kCoopSaveChunkBytes - 1u) / kCoopSaveChunkBytes);
				gCoopSaveTxMeta.blake2bHash = ComputeCoopSaveDigest(gCoopSaveTxBytes.data(), gCoopSaveTxBytes.size());
				gCoopSaveTxMeta.missionLabel = gActiveCoopMeta.lastMissionName;
				gCoopSaveTxMeta.metadataText = coopsave::SerializeMetadata(gActiveCoopMeta);
				gCoopSaveTxNextChunk = 0u;
				gCoopSaveTxActive = gClient->SendCoopSaveChunkMeta(gCoopSaveTxMeta);
			}
		}
	}

	if(outNotice) *outNotice = "CO-OP CAMPAIGN SAVED & SYNCING";
	ShowModeHudBanner("CO-OP CAMPAIGN SAVED!", 2200u, SOUND_CLOCK_TICK);
	return true;
}

bool OnStoryCoopMissionPassedAutosave()
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop)
		return false;
	if(!gClient->IsLocalScriptLead())
		return true; // Non-lead never runs SP AutoSaveGame
	TriggerCoopSaveAndMirrorSync({}, /*isAutosave=*/true, nullptr);
	return true;
}

void OnStoryCoopMissionTerminated(bool wasMissionFlag, bool deatharrestExecuted)
{
	(void)deatharrestExecuted;
	if(!wasMissionFlag || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop || !gClient->IsLocalScriptLead())
		return;
	// Guarantee a terminating story mission script never leaves OnAMissionFlag stuck at 1
	// (which would hide all contact-point mission givers L/J/8 on both Lead and Non-Lead radars!).
	bool anyOtherMissionFlag = false;
	for(CRunningScript *s = CTheScripts::pActiveScripts; s != nil; s = s->GetNext()){
		if(s->m_bMissionFlag){
			anyOtherMissionFlag = true;
			break;
		}
	}
	if(!anyOtherMissionFlag){
		CTheScripts::bAlreadyRunningAMissionScript = false;
		if(CTheScripts::OnAMissionFlag != 0u &&
		   *(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] != 0){
			*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
		}
		gLeadHadMissionFlagScript = false;
		gLeadOrphanOnMissionSinceMs = 0u;
	}
	ReleaseStoryCoopDownedAndSpectatePresentation();
	gLocalCoopDowned = false;
	gLocalCoopSpectating = false;
	gHandledCoopTeamWipe = false;
	gPrevCoopTeamWipedSeen = false;
	gReportedLocalBustedInMission = false;
	gPrevLocalCoopLifeState = CoopPlayerLifeState::Alive;
	gLastCoopMissionStateSyncMs = 0u;
	gLastCoopMissionBlipSyncMs = 0u;
}

bool OnStoryCoopMissionRetry(int32_t missionScriptIndex)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop)
		return false;
	// Never let stock SP MENUPAGE_MISSION_RETRY execute CGame::ShutDownForRestart() + SP slot 9 load
	// inside an active Story Co-op session; instead retry cleanly in-session on Lead!
	if(!gClient->IsLocalScriptLead())
		return true;

	gLocalCoopDowned = false;
	gLocalCoopSpectating = false;
	gHandledCoopTeamWipe = false;
	gReportedLocalBustedInMission = false;
	gPrevLocalCoopLifeState = CoopPlayerLifeState::Alive;
	gLeadHadMissionFlagScript = false;
	gLeadOrphanOnMissionSinceMs = 0u;

	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded()){
		if(CCutsceneMgr::IsRunning())
			CCutsceneMgr::FinishCutscene();
		CCutsceneMgr::DeleteCutsceneData();
	}
	CTheScripts::MissionCleanUp.Process();
	if(CTheScripts::OnAMissionFlag != 0u)
		*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
	CTheScripts::bAlreadyRunningAMissionScript = false;

	CPlayerInfo &pi = CWorld::Players[CWorld::PlayerInFocus];
	pi.m_WBState = WBSTATE_PLAYING;
	pi.MakePlayerSafe(false);
	if(CPad *pad = CPad::GetPad(0))
		pad->DisablePlayerControls = PLAYERCONTROL_ENABLED;
	if(CPlayerPed *lp = FindPlayerPed()){
		if(lp->m_fHealth < 100.0f)
			lp->m_fHealth = 100.0f;
		lp->bFadeOut = false;
		if(lp->m_pWanted != nil)
			lp->m_pWanted->SetWantedLevel(0);
	}
	TheCamera.m_WideScreenOn = false;
	TheCamera.Fade(0.0f, FADE_IN);
	TheCamera.RestoreWithJumpCut();

	bool launched = false;
#ifdef MISSION_SWITCHER
	if(missionScriptIndex > 0){
		launched = CTheScripts::TrySwitchToMission(missionScriptIndex);
		if(launched && CTheScripts::OnAMissionFlag != 0u)
			*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 1;
	}
#endif
	// Production fallback when MISSION_SWITCHER is not compiled in: directly load the mission
	// bytecode from data\main.scm into ScriptSpace[MainScriptSize] and start the mission thread!
	if(!launched && missionScriptIndex > 0 && CTheScripts::bUsingAMultiScriptFile &&
	   missionScriptIndex < CTheScripts::NumberOfMissionScripts &&
	   missionScriptIndex < MAX_NUM_MISSION_SCRIPTS &&
	   CTheScripts::MultiScriptArray[missionScriptIndex] > 0){
		CFileMgr::ChangeDir("\\");
		const int handle = CFileMgr::OpenFile("data\\main.scm", "rb");
		if(handle != 0){
			const bool seekOk = !CFileMgr::Seek(handle, CTheScripts::MultiScriptArray[missionScriptIndex], 0);
			const int32 readN = seekOk
				? CFileMgr::Read(handle, reinterpret_cast<char *>(&CTheScripts::ScriptSpace[CTheScripts::MainScriptSize]),
				                 SIZE_MISSION_SCRIPT)
				: 0;
			CFileMgr::CloseFile(handle);
			if(readN > 0){
				if(CRunningScript *ms = CTheScripts::StartNewScript(CTheScripts::MainScriptSize)){
					ms->m_bIsMissionScript = true;
					ms->m_bMissionFlag = true;
					CTheScripts::bAlreadyRunningAMissionScript = true;
					if(CTheScripts::OnAMissionFlag != 0u)
						*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 1;
					launched = true;
				}
			}
		}
	}
	gLastCoopMissionStateSyncMs = 0u;
	gLastCoopMissionBlipSyncMs = 0u;
	if(launched){
		ShowModeHudBanner("RETRYING MISSION...", 2200u, SOUND_CLOCK_TICK);
	}else{
		ShowModeHudBanner("RETURN TO MISSION MARKER TO RETRY", 2400u, SOUND_CLOCK_TICK);
	}
	return true;
}

// Evaluates whether Lead (with exact stock re3 parity) OR, for highlighted objectives,
// any active living remote crew member satisfies a spatial mission check.
bool AnyCoopPlayerMatchesLocation(int32 playerIdx, float x, float y, float z,
                                  float rx, float ry, float rz,
                                  bool check3D, bool onFootOnly, bool inCarOnly, bool stoppedOnly,
                                  bool allowRemoteTeammates)
{
	const int32 safeIdx = (playerIdx >= 0 && playerIdx < NUMPLAYERS) ? playerIdx : 0;
	CPlayerInfo *pPlayerInfo = &CWorld::Players[safeIdx];
	if(pPlayerInfo->m_pPed != nil){
		bool leadOk = !stoppedOnly || CTheScripts::IsPlayerStopped(pPlayerInfo);
		if(leadOk){
			const CVector p = pPlayerInfo->GetPos();
			const bool inArea = (x - rx <= p.x && x + rx >= p.x &&
			                     y - ry <= p.y && y + ry >= p.y &&
			                     (!check3D || (z - rz <= p.z && z + rz >= p.z)));
			if(inArea){
				const bool inVeh = pPlayerInfo->m_pPed->bInVehicle;
				if((!onFootOnly || !inVeh) && (!inCarOnly || inVeh))
					return true;
			}
		}
	}
	if(!allowRemoteTeammates || !CTheScripts::IsPlayerOnAMission())
		return false;

	for(const auto &kv : gRemoteProxies){
		const auto &snap = kv.second.lastSampled;
		if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u)
			continue;
		if(onFootOnly && snap.inVehicle) continue;
		if(inCarOnly && !snap.inVehicle) continue;
		const float spd = std::hypot(snap.velocity.x, snap.velocity.y);
		if(stoppedOnly && spd > 0.35f) continue;
		if(x - rx <= snap.rootPos.x && x + rx >= snap.rootPos.x &&
		   y - ry <= snap.rootPos.y && y + ry >= snap.rootPos.y &&
		   (!check3D || (z - rz <= snap.rootPos.z && z + rz >= snap.rootPos.z)))
			return true;
	}
	return false;
}

bool AnyCoopPlayerMatchesArea(int32 playerIdx, float x1, float y1, float z1,
                              float x2, float y2, float z2,
                              bool check3D, bool onFootOnly, bool inCarOnly, bool stoppedOnly,
                              bool allowRemoteTeammates)
{
	const float minX = std::min(x1, x2), maxX = std::max(x1, x2);
	const float minY = std::min(y1, y2), maxY = std::max(y1, y2);
	const float minZ = std::min(z1, z2), maxZ = std::max(z1, z2);
	const int32 safeIdx = (playerIdx >= 0 && playerIdx < NUMPLAYERS) ? playerIdx : 0;
	CPlayerInfo *pPlayerInfo = &CWorld::Players[safeIdx];
	if(pPlayerInfo->m_pPed != nil){
		bool leadOk = !stoppedOnly || CTheScripts::IsPlayerStopped(pPlayerInfo);
		if(leadOk){
			const CVector p = pPlayerInfo->GetPos();
			const bool inArea = (minX <= p.x && p.x <= maxX &&
			                     minY <= p.y && p.y <= maxY &&
			                     (!check3D || (minZ <= p.z && p.z <= maxZ)));
			if(inArea){
				const bool inVeh = pPlayerInfo->m_pPed->bInVehicle;
				if((!onFootOnly || !inVeh) && (!inCarOnly || inVeh))
					return true;
			}
		}
	}
	if(!allowRemoteTeammates || !CTheScripts::IsPlayerOnAMission())
		return false;

	for(const auto &kv : gRemoteProxies){
		const auto &snap = kv.second.lastSampled;
		if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u)
			continue;
		if(onFootOnly && snap.inVehicle) continue;
		if(inCarOnly && !snap.inVehicle) continue;
		const float spd = std::hypot(snap.velocity.x, snap.velocity.y);
		if(stoppedOnly && spd > 0.35f) continue;
		if(minX <= snap.rootPos.x && snap.rootPos.x <= maxX &&
		   minY <= snap.rootPos.y && snap.rootPos.y <= maxY &&
		   (!check3D || (minZ <= snap.rootPos.z && snap.rootPos.z <= maxZ)))
			return true;
	}
	return false;
}

CVehicle *FindSyncedVehicleByNetId(uint16_t netId);

int8_t OnStoryCoopScriptOpcode(CRunningScript *script, int32_t command)
{
	if(script == nil || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return -1;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop || !gClient->IsLocalScriptLead())
		return -1;

	// Shared Mission / Scripted Cash Payouts (ADD_SCORE): credit Lead AND broadcast to all joined crew!
	if(command == COMMAND_ADD_SCORE){
		script->CollectParameters(&script->m_nIp, 2);
		const int32 playerIdx = ScriptParams[0];
		const int32 amount = ScriptParams[1];
		if(playerIdx >= 0 && playerIdx < NUMPLAYERS)
			CWorld::Players[playerIdx].m_nMoney += amount;
		if(amount > 0 && !gRemoteProxies.empty()){
			CoopMoneyNotification ev{};
			ev.deltaOrAmount = amount;
			ev.reason = CTheScripts::IsPlayerOnAMission()
				? CoopMoneyReason::MissionPayout
				: CoopMoneyReason::SideBonus;
			ev.targetPlayerId = kInvalidPlayerId;
			ev.label = gActiveCoopMeta.lastMissionName;
			gClient->SendCoopMoneyEvent(ev);
		}
		return 0;
	}

	// Replicate scripted main.scm explosions (Bomb Da Base, Mike Lips, Callahan Bridge, etc.) to crew!
	if(command == COMMAND_ADD_EXPLOSION && !gRemoteProxies.empty()){
		script->CollectParameters(&script->m_nIp, 4);
		const float ex = *(float *)&ScriptParams[0];
		const float ey = *(float *)&ScriptParams[1];
		const float ez = *(float *)&ScriptParams[2];
		const int32 etype = ScriptParams[3];
		CExplosion::AddExplosion(nil, nil, static_cast<eExplosionType>(etype), CVector(ex, ey, ez), 0);
		gClient->SendWorldEffect(
			WorldEffectKind::Explosion,
			static_cast<uint8_t>(std::clamp<int32>(etype, 0, 255)),
			0u,
			{ ex, ey, ez },
			{ 0.0f, 0.0f, 1.0f },
			1.0f);
		return 0;
	}

	// Only broaden player-centric spatial & vehicle checks to teammates DURING an active story mission
	// (leaving mission-start coronas strictly Lead-initiated!).
	if(!CTheScripts::IsPlayerOnAMission() || gRemoteProxies.empty())
		return -1;

	// Side-effect peek hooks: let stock re3 execute the exact original opcode on Lead, while
	// simultaneously propagating crew warps and scripted mission wanted levels to non-lead peers!
	if(command == COMMAND_SET_PLAYER_COORDINATES || command == COMMAND_WARP_PLAYER_FROM_CAR_TO_COORD){
		const uint32 savedIp = script->m_nIp;
		script->CollectParameters(&script->m_nIp, 4);
		script->m_nIp = savedIp;
		const float wx = *(float *)&ScriptParams[1];
		const float wy = *(float *)&ScriptParams[2];
		const float wz = *(float *)&ScriptParams[3];
		const uint32_t nowMs = SessionClockMs();
		if(std::isfinite(wx) && std::isfinite(wy) && std::isfinite(wz) &&
		   (gLastCrewWarpSentMs == 0u || nowMs - gLastCrewWarpSentMs >= 800u)){
			gLastCrewWarpSentMs = nowMs;
			CoopObjectiveTriggerEvent wev{};
			wev.kind = CoopObjectiveTriggerKind::CrewWarpToCoord;
			wev.pos = { wx, wy, wz };
			gClient->SendCoopObjectiveTrigger(wev);
		}
		return -1;
	}
	if(command == COMMAND_ALTER_WANTED_LEVEL || command == COMMAND_ALTER_WANTED_LEVEL_NO_DROP){
		const uint32 savedIp = script->m_nIp;
		script->CollectParameters(&script->m_nIp, 2);
		script->m_nIp = savedIp;
		const uint8_t targetStars = static_cast<uint8_t>(std::clamp<int32>(ScriptParams[1], 0, 6));
		if(targetStars > 0u)
			gClient->ReportLocalWantedLevel(targetStars);
		return -1;
	}

	// During widescreen in-game cutscenes or full cutscenes, non-lead players have
	// controls locked (PLAYERCONTROL_CUTSCENE) and cannot move; let stock re3 evaluate
	// Lead directly so a frozen teammate cannot keep a cutscene spatial loop stuck.
	if(TheCamera.m_WideScreenOn || CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
		return -1;

	const bool allowSilentRemoteTrigger = !script->m_bNotFlag;
	switch(command){
	case COMMAND_LOCATE_PLAYER_ANY_MEANS_2D:
	case COMMAND_LOCATE_PLAYER_ON_FOOT_2D:
	case COMMAND_LOCATE_PLAYER_IN_CAR_2D:
	case COMMAND_LOCATE_STOPPED_PLAYER_ANY_MEANS_2D:
	case COMMAND_LOCATE_STOPPED_PLAYER_ON_FOOT_2D:
	case COMMAND_LOCATE_STOPPED_PLAYER_IN_CAR_2D: {
		script->CollectParameters(&script->m_nIp, 6);
		const int32 playerIdx = ScriptParams[0];
		const float x = *(float *)&ScriptParams[1];
		const float y = *(float *)&ScriptParams[2];
		const float rx = *(float *)&ScriptParams[3];
		const float ry = *(float *)&ScriptParams[4];
		const bool drawSphere = (ScriptParams[5] != 0);
		const bool onFoot = (command == COMMAND_LOCATE_PLAYER_ON_FOOT_2D || command == COMMAND_LOCATE_STOPPED_PLAYER_ON_FOOT_2D);
		const bool inCar = (command == COMMAND_LOCATE_PLAYER_IN_CAR_2D || command == COMMAND_LOCATE_STOPPED_PLAYER_IN_CAR_2D);
		const bool stopped = (command == COMMAND_LOCATE_STOPPED_PLAYER_ANY_MEANS_2D ||
		                      command == COMMAND_LOCATE_STOPPED_PLAYER_ON_FOOT_2D ||
		                      command == COMMAND_LOCATE_STOPPED_PLAYER_IN_CAR_2D);
		script->UpdateCompareFlag(AnyCoopPlayerMatchesLocation(playerIdx, x, y, 0.0f, rx, ry, 1000.0f, false, onFoot, inCar, stopped, drawSphere || allowSilentRemoteTrigger));
		if(drawSphere)
			CTheScripts::HighlightImportantArea((uintptr)script + script->m_nIp, x - rx, y - ry, x + rx, y + ry, MAP_Z_LOW_LIMIT);
		return 0;
	}
	case COMMAND_LOCATE_PLAYER_ANY_MEANS_3D:
	case COMMAND_LOCATE_PLAYER_ON_FOOT_3D:
	case COMMAND_LOCATE_PLAYER_IN_CAR_3D:
	case COMMAND_LOCATE_STOPPED_PLAYER_ANY_MEANS_3D:
	case COMMAND_LOCATE_STOPPED_PLAYER_ON_FOOT_3D:
	case COMMAND_LOCATE_STOPPED_PLAYER_IN_CAR_3D: {
		script->CollectParameters(&script->m_nIp, 8);
		const int32 playerIdx = ScriptParams[0];
		const float x = *(float *)&ScriptParams[1];
		const float y = *(float *)&ScriptParams[2];
		const float z = *(float *)&ScriptParams[3];
		const float rx = *(float *)&ScriptParams[4];
		const float ry = *(float *)&ScriptParams[5];
		const float rz = *(float *)&ScriptParams[6];
		const bool drawSphere = (ScriptParams[7] != 0);
		const bool onFoot = (command == COMMAND_LOCATE_PLAYER_ON_FOOT_3D || command == COMMAND_LOCATE_STOPPED_PLAYER_ON_FOOT_3D);
		const bool inCar = (command == COMMAND_LOCATE_PLAYER_IN_CAR_3D || command == COMMAND_LOCATE_STOPPED_PLAYER_IN_CAR_3D);
		const bool stopped = (command == COMMAND_LOCATE_STOPPED_PLAYER_ANY_MEANS_3D ||
		                      command == COMMAND_LOCATE_STOPPED_PLAYER_ON_FOOT_3D ||
		                      command == COMMAND_LOCATE_STOPPED_PLAYER_IN_CAR_3D);
		script->UpdateCompareFlag(AnyCoopPlayerMatchesLocation(playerIdx, x, y, z, rx, ry, rz, true, onFoot, inCar, stopped, drawSphere || allowSilentRemoteTrigger));
		if(drawSphere)
			CTheScripts::HighlightImportantArea((uintptr)script + script->m_nIp, x - rx, y - ry, x + rx, y + ry, z);
		return 0;
	}
	case COMMAND_IS_PLAYER_IN_AREA_2D:
	case COMMAND_IS_PLAYER_IN_AREA_ON_FOOT_2D:
	case COMMAND_IS_PLAYER_IN_AREA_IN_CAR_2D:
	case COMMAND_IS_PLAYER_STOPPED_IN_AREA_2D:
	case COMMAND_IS_PLAYER_STOPPED_IN_AREA_ON_FOOT_2D:
	case COMMAND_IS_PLAYER_STOPPED_IN_AREA_IN_CAR_2D: {
		script->CollectParameters(&script->m_nIp, 6);
		const int32 playerIdx = ScriptParams[0];
		const float x1 = *(float *)&ScriptParams[1];
		const float y1 = *(float *)&ScriptParams[2];
		const float x2 = *(float *)&ScriptParams[3];
		const float y2 = *(float *)&ScriptParams[4];
		const bool drawSphere = (ScriptParams[5] != 0);
		const bool onFoot = (command == COMMAND_IS_PLAYER_IN_AREA_ON_FOOT_2D || command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_ON_FOOT_2D);
		const bool inCar = (command == COMMAND_IS_PLAYER_IN_AREA_IN_CAR_2D || command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_IN_CAR_2D);
		const bool stopped = (command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_2D ||
		                      command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_ON_FOOT_2D ||
		                      command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_IN_CAR_2D);
		script->UpdateCompareFlag(AnyCoopPlayerMatchesArea(playerIdx, x1, y1, -1000.0f, x2, y2, 1000.0f, false, onFoot, inCar, stopped, drawSphere || allowSilentRemoteTrigger));
		if(drawSphere)
			CTheScripts::HighlightImportantArea((uintptr)script + script->m_nIp, x1, y1, x2, y2, MAP_Z_LOW_LIMIT);
		return 0;
	}
	case COMMAND_IS_PLAYER_IN_AREA_3D:
	case COMMAND_IS_PLAYER_IN_AREA_ON_FOOT_3D:
	case COMMAND_IS_PLAYER_IN_AREA_IN_CAR_3D:
	case COMMAND_IS_PLAYER_STOPPED_IN_AREA_3D:
	case COMMAND_IS_PLAYER_STOPPED_IN_AREA_ON_FOOT_3D:
	case COMMAND_IS_PLAYER_STOPPED_IN_AREA_IN_CAR_3D: {
		script->CollectParameters(&script->m_nIp, 8);
		const int32 playerIdx = ScriptParams[0];
		const float x1 = *(float *)&ScriptParams[1];
		const float y1 = *(float *)&ScriptParams[2];
		const float z1 = *(float *)&ScriptParams[3];
		const float x2 = *(float *)&ScriptParams[4];
		const float y2 = *(float *)&ScriptParams[5];
		const float z2 = *(float *)&ScriptParams[6];
		const bool drawSphere = (ScriptParams[7] != 0);
		const bool onFoot = (command == COMMAND_IS_PLAYER_IN_AREA_ON_FOOT_3D || command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_ON_FOOT_3D);
		const bool inCar = (command == COMMAND_IS_PLAYER_IN_AREA_IN_CAR_3D || command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_IN_CAR_3D);
		const bool stopped = (command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_3D ||
		                      command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_ON_FOOT_3D ||
		                      command == COMMAND_IS_PLAYER_STOPPED_IN_AREA_IN_CAR_3D);
		script->UpdateCompareFlag(AnyCoopPlayerMatchesArea(playerIdx, x1, y1, z1, x2, y2, z2, true, onFoot, inCar, stopped, drawSphere || allowSilentRemoteTrigger));
		if(drawSphere)
			CTheScripts::HighlightImportantArea((uintptr)script + script->m_nIp, x1, y1, x2, y2, (z1 + z2) * 0.5f);
		return 0;
	}
	case COMMAND_IS_PLAYER_PRESSING_HORN: {
		script->CollectParameters(&script->m_nIp, 1);
		const int32 safeIdx = (ScriptParams[0] >= 0 && ScriptParams[0] < NUMPLAYERS) ? ScriptParams[0] : 0;
		bool honking = false;
		if(CWorld::Players[safeIdx].m_pPed != nil && CWorld::Players[safeIdx].m_pPed->bInVehicle &&
		   CPad::GetPad(safeIdx) != nil && CPad::GetPad(safeIdx)->GetHorn())
			honking = true;
		if(!honking){
			for(const auto &kv : gRemoteProxies){
				const auto &snap = kv.second.lastSampled;
				if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u || !snap.inVehicle || snap.vehicleNetId == kInvalidEntityId)
					continue;
				if(CVehicle *rv = FindSyncedVehicleByNetId(snap.vehicleNetId);
				   rv != nil && (rv->m_nCarHornTimer > 0u || rv->m_bSirenOrAlarm)){
					honking = true;
					break;
				}
			}
		}
		script->UpdateCompareFlag(honking);
		return 0;
	}
	case COMMAND_IS_WANTED_LEVEL_GREATER: {
		script->CollectParameters(&script->m_nIp, 2);
		const int32 safeIdx = (ScriptParams[0] >= 0 && ScriptParams[0] < NUMPLAYERS) ? ScriptParams[0] : 0;
		const int32 thresh = ScriptParams[1];
		bool greater = false;
		if(CWorld::Players[safeIdx].m_pPed != nil && CWorld::Players[safeIdx].m_pPed->m_pWanted != nil &&
		   CWorld::Players[safeIdx].m_pPed->m_pWanted->GetWantedLevel() > thresh)
			greater = true;
		if(!greater && !script->m_bNotFlag){
			for(const auto &kv : gRemoteProxies){
				if(static_cast<int32>(kv.second.lastSampled.WantedStars()) > thresh){
					greater = true;
					break;
				}
			}
		}
		script->UpdateCompareFlag(greater);
		return 0;
	}
	case COMMAND_IS_PLAYER_IN_CAR: {
		script->CollectParameters(&script->m_nIp, 2);
		CVehicle *targetVeh = CPools::GetVehiclePool()->GetAt(ScriptParams[1]);
		bool matched = false;
		if(targetVeh != nil){
			CPlayerPed *lp = FindPlayerPed();
			if(lp != nil && lp->bInVehicle && lp->m_pMyVehicle == targetVeh)
				matched = true;
			if(!matched){
				const int32 tref = CPools::GetVehicleRef(targetVeh);
				uint16_t tNetId = kInvalidEntityId;
				if(auto it = gVehRefToNetId.find(tref); it != gVehRefToNetId.end())
					tNetId = it->second;
				else if(auto ht = gHostedVehRefToTempId.find(tref); ht != gHostedVehRefToTempId.end()){
					if(auto h = gHostedByTempId.find(ht->second); h != gHostedByTempId.end())
						tNetId = h->second.netId;
				}
				if(tNetId != kInvalidEntityId){
					for(const auto &kv : gRemoteProxies){
						if((kv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0u &&
						   kv.second.lastSampled.inVehicle &&
						   kv.second.lastSampled.vehicleNetId == tNetId){
							matched = true;
							break;
						}
					}
				}
			}
		}
		script->UpdateCompareFlag(matched);
		return 0;
	}
	case COMMAND_IS_PLAYER_IN_MODEL: {
		if(script->m_bNotFlag)
			return -1; // Never let a teammate driving a matching model block a Lead "not in model" exit check
		script->CollectParameters(&script->m_nIp, 2);
		const int32 wantModel = ScriptParams[1];
		bool matched = false;
		if(CPlayerPed *lp = FindPlayerPed(); lp != nil && lp->bInVehicle && lp->m_pMyVehicle != nil &&
		   lp->m_pMyVehicle->GetModelIndex() == wantModel)
			matched = true;
		if(!matched){
			for(const auto &kv : gRemoteProxies){
				const auto &snap = kv.second.lastSampled;
				if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u || !snap.inVehicle ||
				   snap.vehicleNetId == kInvalidEntityId)
					continue;
				if(CVehicle *rv = FindSyncedVehicleByNetId(snap.vehicleNetId);
				   rv != nil && rv->GetModelIndex() == wantModel){
					matched = true;
					break;
				}
			}
		}
		script->UpdateCompareFlag(matched);
		return 0;
	}
	case COMMAND_IS_PLAYER_IN_ANY_CAR: {
		if(script->m_bNotFlag)
			return -1; // Never let a teammate riding a random car block a Lead "got out of car" check
		script->CollectParameters(&script->m_nIp, 1);
		bool matched = (FindPlayerPed() != nil && FindPlayerPed()->bInVehicle && FindPlayerPed()->m_pMyVehicle != nil);
		if(!matched){
			for(const auto &kv : gRemoteProxies){
				const auto &snap = kv.second.lastSampled;
				if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u ||
				   !snap.inVehicle || snap.vehicleNetId == kInvalidEntityId)
					continue;
				if(FindSyncedVehicleByNetId(snap.vehicleNetId) != nil){
					matched = true;
					break;
				}
			}
		}
		script->UpdateCompareFlag(matched);
		return 0;
	}
	case COMMAND_STORE_CAR_PLAYER_IS_IN:
	case COMMAND_STORE_CAR_PLAYER_IS_IN_NO_SAVE: {
		// If Lead is already inside a vehicle, let stock re3 handle it natively.
		if(CPlayerPed *lp = FindPlayerPed(); lp != nil && lp->bInVehicle && lp->m_pMyVehicle != nil)
			return -1;
		// Otherwise, a non-lead teammate likely satisfied IS_PLAYER_IN_ANY_CAR / IS_PLAYER_IN_MODEL
		// / LOCATE_PLAYER_IN_CAR; return that teammate's synced vehicle handle instead of letting
		// stock re3 crash in CPools::GetVehiclePool()->GetIndex(nil)!
		script->CollectParameters(&script->m_nIp, 1);
		CVehicle *foundVeh = nil;
		for(const auto &kv : gRemoteProxies){
			const auto &snap = kv.second.lastSampled;
			if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u || !snap.inVehicle ||
			   snap.vehicleNetId == kInvalidEntityId)
				continue;
			if(CVehicle *rv = FindSyncedVehicleByNetId(snap.vehicleNetId)){
				foundVeh = rv;
				break;
			}
		}
		ScriptParams[0] = (foundVeh != nil) ? CPools::GetVehiclePool()->GetIndex(foundVeh) : -1;
		script->StoreParameters(&script->m_nIp, 1);
		return 0;
	}
	default:
		return -1;
	}
}

void OnImportantAreaHighlighted(float x1, float y1, float x2, float y2, float z)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop || !gClient->IsLocalScriptLead())
		return;
	const float cx = (x1 + x2) * 0.5f;
	const float cy = (y1 + y2) * 0.5f;
	const float rad = std::clamp(std::max(std::fabs(x2 - x1), std::fabs(y2 - y1)) * 0.5f, 0.8f, 12.0f);
	const uint32_t nowMs = SessionClockMs();
	for(auto &e : gLeadHighlightedAreas){
		const float dx = e.pos.x - cx;
		const float dy = e.pos.y - cy;
		if(dx * dx + dy * dy <= 2.25f){
			e.pos = { cx, cy, z };
			e.radius = rad;
			e.seenAtMs = nowMs;
			return;
		}
	}
	if(gLeadHighlightedAreas.size() < CoopMissionBlipBatch::kMaxMarkers)
		gLeadHighlightedAreas.push_back({ { cx, cy, z }, rad, nowMs });
}

int32 OnResolveNpcPassengerSeat(CVehicle *veh, CPed *passenger, int32 requestedSeat)
{
	if(veh == nil || passenger == nil || passenger->IsPlayer() ||
	   !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return requestedSeat;
	const int32 vref = CPools::GetVehicleRef(veh);
	if(vref < 0)
		return requestedSeat;
	uint16_t netId = kInvalidEntityId;
	if(auto it = gVehRefToNetId.find(vref); it != gVehRefToNetId.end())
		netId = it->second;
	else if(auto ht = gHostedVehRefToTempId.find(vref); ht != gHostedVehRefToTempId.end()){
		if(auto h = gHostedByTempId.find(ht->second); h != gHostedByTempId.end())
			netId = h->second.netId;
	}
	if(netId == kInvalidEntityId)
		return requestedSeat;
	const ManagedNetEntity *me = gClient->FindEntity(netId);
	if(me == nullptr)
		return requestedSeat;

	auto seatFreeOfPlayers = [&](int32 paxIdx) -> bool {
		if(paxIdx < 0 || paxIdx >= 3)
			return false;
		return me->seatOccupants[static_cast<size_t>(paxIdx + 1)] == kInvalidPlayerId;
	};
	const int32 maxPax = std::clamp<int32>(veh->m_nNumMaxPassengers, 0, 3);
	const bool isMissionNpc = (passenger->CharCreatedBy == MISSION_CHAR);

	if(requestedSeat >= 0 && requestedSeat < maxPax){
		if(veh->pPassengers[requestedSeat] == nil && seatFreeOfPlayers(requestedSeat))
			return requestedSeat;
		for(int32 s = 0; s < maxPax; ++s){
			if(veh->pPassengers[s] == nil && seatFreeOfPlayers(s))
				return s;
		}
		// All passenger seats are occupied by real players: mission-critical NPCs claim the
		// requested seat (server relocates/vacates the player cleanly on VehicleNpcPassengers),
		// while ambient NPCs decline to sit on top of a player.
		return isMissionNpc ? requestedSeat : -2;
	}

	for(int32 s = 0; s < maxPax; ++s){
		if(veh->pPassengers[s] == nil && seatFreeOfPlayers(s))
			return s;
	}
	return isMissionNpc ? -1 : -2;
}

void SyncOwnedVehicleNpcPassengers(uint16_t vehNetId, CVehicle *v)
{
	if(v == nil || vehNetId == kInvalidEntityId || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected)
		return;
	VehicleNpcPassengersPacket pkt{};
	pkt.vehicleNetId = vehNetId;
	const int32 maxPax = std::clamp<int32>(v->m_nNumMaxPassengers, 0, 3);
	for(int32 s = 0; s < maxPax; ++s){
		CPed *pax = v->pPassengers[s];
		if(pax == nil || pax->IsPlayer())
			continue;
		const int32 pref = CPools::GetPedRef(pax);
		if(IsRemoteAvatarPedRef(pref))
			continue;
		const int32 mid = pax->GetModelIndex();
		if(mid <= 0 || mid > 4095)
			continue;
		pkt.passengerModels[static_cast<size_t>(s)] = static_cast<uint16_t>(mid);
		if(pax->DyingOrDead() || pax->m_fHealth <= 0.0f)
			pkt.deadMask |= static_cast<uint8_t>(1u << s);
		if(pax->CharCreatedBy == MISSION_CHAR)
			pkt.missionMask |= static_cast<uint8_t>(1u << s);
	}
	auto it = gLastSentNpcPaxByVehNetId.find(vehNetId);
	if(it != gLastSentNpcPaxByVehNetId.end() &&
	   it->second.passengerModels == pkt.passengerModels &&
	   it->second.deadMask == pkt.deadMask &&
	   it->second.missionMask == pkt.missionMask){
		return;
	}
	gLastSentNpcPaxByVehNetId[vehNetId] = pkt;
	gClient->SendVehicleNpcPassengers(pkt);
}

void OnCutsceneHeadAdded(void *parentObj, void *headObj, int32 modelId)
{
	if(parentObj == nullptr || headObj == nullptr)
		return;
	auto &rec = gLeadCutsceneHeads[headObj];
	rec.parentObj = parentObj;
	rec.modelId = modelId;
}

void OnCutsceneHeadAnimSet(void *headObj, const char *animName)
{
	if(headObj == nullptr || animName == nullptr)
		return;
	gLeadCutsceneHeads[headObj].animName = std::string(animName, strnlen(animName, 23));
}

bool OnAreAllCoopPlayersOutsideGarage(float x1, float y1, float z1, float x2, float y2, float z2, float margin)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return true;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop || !gClient->IsLocalScriptLead())
		return true;
	// During cutscenes or widescreen scripted sequences, non-lead players have locked controls
	// and cannot step out of a garage on their own; never deadlock a scripted garage close.
	if(TheCamera.m_WideScreenOn || CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
		return true;
	const float minX = std::min(x1, x2) - margin;
	const float maxX = std::max(x1, x2) + margin;
	const float minY = std::min(y1, y2) - margin;
	const float maxY = std::max(y1, y2) + margin;
	const float minZ = std::min(z1, z2) - 1.0f;
	const float maxZ = std::max(z1, z2) + 2.5f;
	for(const auto &kv : gRemoteProxies){
		const auto &snap = kv.second.lastSampled;
		if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u)
			continue;
		if(snap.rootPos.x >= minX && snap.rootPos.x <= maxX &&
		   snap.rootPos.y >= minY && snap.rootPos.y <= maxY &&
		   snap.rootPos.z >= minZ && snap.rootPos.z <= maxZ){
			return false;
		}
	}
	return true;
}

void EnsureCoopSpecialCharSlotLoaded(size_t slotIdx, const std::string &name)
{
	if(slotIdx >= 4u || name.empty())
		return;
	const int32 modelId = MI_SPECIAL01 + static_cast<int32>(slotIdx);
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(modelId);
	const bool nameMatchesLoaded =
		(mi != nil && mi->GetModelName() != nil &&
		 CGeneral::faststricmp(mi->GetModelName(), name.c_str()) == 0);
	if(nameMatchesLoaded &&
	   CStreaming::HasModelLoaded(modelId) && mi->GetRwObject() != nil){
		gAppliedCoopSpecialNames[slotIdx] = name;
		return;
	}
	gAppliedCoopSpecialNames[slotIdx] = name;

	// Undress any active non-player peds currently referencing this MI_SPECIAL01..04 slot
	// (e.g. MI_SPECIAL02 switching from "luigi" after L1_LG to "misty" for Drive Misty For Me)
	// so RequestSpecialModel() can cleanly evict the old special model and re-dress them!
	ScopedReplicaGuard guard;
	std::vector<CPed *> redressPeds;
	if(CPedPool *pPool = CPools::GetPedPool()){
		const int32 pSize = pPool->GetSize();
		for(int32 pi = 0; pi < pSize; ++pi){
			CPed *p = pPool->GetSlot(pi);
			if(p != nil && !p->IsPlayer() && p->GetModelIndex() == modelId){
				p->DeleteRwObject();
				CWorld::Remove(p);
				redressPeds.push_back(p);
			}
		}
	}
	CStreaming::SetMissionDoesntRequireModel(modelId);
	CStreaming::SetModelIsDeletable(modelId);
	CStreaming::RequestSpecialModel(modelId, name.c_str(), STREAMFLAGS_DEPENDENCY);
	CStreaming::LoadAllRequestedModels(false);

	if(mi != nil && CStreaming::HasModelLoaded(modelId) && mi->GetRwObject() != nil){
		for(CPed *p : redressPeds){
			p->m_modelIndex = -1;
			p->SetModelIndex(modelId);
			CWorld::Add(p);
		}
	}
}

void SnapshotPreCutsceneLocalState(CPlayerPed *localPed)
{
	if(localPed == nil || gPreCutsceneSavedState.valid)
		return;
	CoopPreCutsceneSavedState st{};
	st.valid = true;
	const CVector lp = localPed->GetPosition();
	st.pedPos = { lp.x, lp.y, lp.z };
	st.pedYawRad = localPed->m_fRotationCur;
	st.level = CGame::currLevel;

	if(IsLocalPlayerPassenger()){
		CVehicle *pv = nil;
		uint8_t pSeat = 7u;
		GetLocalPassengerVehicleAndSeat(&pv, &pSeat);
		st.wasPassenger = true;
		st.seat = pSeat;
		st.vehNetId = gClient ? gClient->LocalVehicleId() : kInvalidEntityId;
		if(pv != nil){
			const CVector vp = pv->GetPosition();
			st.vehPos = { vp.x, vp.y, vp.z };
			st.vehYawRad = pv->GetForward().Heading();
			st.vehPoolRef = CPools::GetVehicleRef(pv);
			st.vehIsRoad = IsRoadVehicleEligibleForCoopTeleport(pv);
		}
		if(gClient && st.vehNetId != kInvalidEntityId){
			if(const ManagedNetEntity *me = gClient->FindEntity(st.vehNetId)){
				st.driverPlayerId = me->seatOccupants[0];
			}
		}
		// Cleanly exit local passenger physics so SyncLocalPassengerSeatPose never fights the cutscene camera.
		FinalizePassengerExitNow(pv, st.vehNetId, pSeat);
	}else if(localPed->bInVehicle && localPed->m_pMyVehicle != nil && localPed->m_pMyVehicle->pDriver == localPed){
		CVehicle *veh = localPed->m_pMyVehicle;
		st.wasDriver = true;
		st.seat = 0u;
		st.driverPlayerId = gClient ? gClient->LocalPlayerId() : kInvalidPlayerId;
		ResolveVehiclePoolAndNetId(veh, st.vehPoolRef, st.vehNetId);
		const CVector vp = veh->GetPosition();
		st.vehPos = { vp.x, vp.y, vp.z };
		st.vehYawRad = veh->GetForward().Heading();
		st.vehIsRoad = IsRoadVehicleEligibleForCoopTeleport(veh);
		st.prevVehicleCreatedBy = veh->VehicleCreatedBy;
		// Freeze and despawn-protect the driven vehicle while localPed streams the cutscene.
		veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
		veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
		veh->VehicleCreatedBy = MISSION_VEHICLE;
		veh->bRemoveFromWorld = false;
		st.pinnedDespawn = true;
		DetachLocalPlayerFromVehicle(localPed);
	}else if(localPed->bInVehicle){
		DetachLocalPlayerFromVehicle(localPed);
	}

	gPreCutsceneSavedState = st;
}

void RestoreSavedCutscenePositionOnly(CPlayerPed *localPed,
                                      CoopPreCutsceneSavedState &saved,
                                      uint32_t nowMs)
{
	if(localPed == nil || !saved.valid)
		return;

	Re3SpawnQueryState st{};
	st.ignoreEntity = localPed;
	const Vec3 restoreAnchor = (saved.wasDriver || saved.wasPassenger) &&
		(std::fabs(saved.vehPos.x) > 0.1f || std::fabs(saved.vehPos.y) > 0.1f)
		? saved.vehPos : saved.pedPos;
	Re3EnsureSceneLoaded(restoreAnchor, &st);

	if(saved.wasDriver){
		CVehicle *veh = ResolveSavedCutsceneVehicle(saved);
		ReleaseCutsceneSavedVehiclePin(saved);
		if(veh != nil && veh->GetStatus() != STATUS_WRECKED && !veh->bRenderScorched && veh->m_fHealth > 0.0f){
			const CVector curVp = veh->GetPosition();
			const float dx = curVp.x - saved.vehPos.x;
			const float dy = curVp.y - saved.vehPos.y;
			if(dx * dx + dy * dy > 2.5f * 2.5f){
				const CVector vdest = ClampToSafeWorldSectorBounds(saved.vehPos);
				veh->Teleport(vdest);
				CWorld::Remove(veh);
				veh->SetPosition(vdest);
				veh->SetOrientation(0.0f, 0.0f, saved.vehYawRad);
				veh->GetMatrix().UpdateRW();
				veh->UpdateRwFrame();
				CWorld::Add(veh);
			}
			veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			if(SeatLocalPlayerInDriverSeatClean(localPed, veh)){
				TheCamera.Fade(0.0f, FADE_IN);
				TheCamera.RestoreWithJumpCut();
				return;
			}
		}
	}else if(saved.wasPassenger && saved.vehNetId != kInvalidEntityId && saved.seat >= 1u && saved.seat <= 3u){
		CVehicle *veh = FindSyncedVehicleByNetId(saved.vehNetId);
		if(veh != nil && veh->GetStatus() != STATUS_WRECKED && !veh->bRenderScorched && veh->m_fHealth > 0.0f){
			const CVector vp = veh->GetPosition();
			const CVector doorSpot = ComputeSafeDoorExitWorldPos(veh, saved.seat, localPed);
			localPed->Teleport(ClampToSafeWorldSectorBounds({ doorSpot.x, doorSpot.y, doorSpot.z }));
			localPed->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			localPed->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			localPed->SetHeading(saved.pedYawRad);
			CStreaming::LoadScene(vp);
			TheCamera.Fade(0.0f, FADE_IN);
			TheCamera.RestoreWithJumpCut();

			gPendingCoopPassengerFollow = {};
			gPendingCoopPassengerFollow.active = true;
			gPendingCoopPassengerFollow.vehNetId = saved.vehNetId;
			gPendingCoopPassengerFollow.seat = saved.seat;
			gPendingCoopPassengerFollow.driverPlayerId = saved.driverPlayerId;
			gPendingCoopPassengerFollow.fallbackLeadPos = saved.pedPos;
			gPendingCoopPassengerFollow.fallbackLeadYawRad = saved.pedYawRad;
			gPendingCoopPassengerFollow.returnToSavedSpot = true;
			gPendingCoopPassengerFollow.deadlineMs = nowMs + 2000u;
			if(gClient)
				gClient->RequestVehicleSeat(saved.vehNetId, saved.seat, 4u);
			gPendingCoopPassengerFollow.lastRequestMs = nowMs;
			return;
		}
	}

	ReleaseCutsceneSavedVehiclePin(saved);
	const CVector dest = ClampToSafeWorldSectorBounds(saved.pedPos);
	localPed->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	localPed->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	localPed->Teleport(dest);
	localPed->m_fRotationCur = saved.pedYawRad;
	localPed->m_fRotationDest = saved.pedYawRad;
	localPed->SetHeading(saved.pedYawRad);
	CStreaming::LoadScene(dest);
	TheCamera.Fade(0.0f, FADE_IN);
	TheCamera.RestoreWithJumpCut();
}

void ExecuteStoryCoopProximityRegroup(CoopRegroupTriggerReason reason,
                                     const Vec3 &leadPos,
                                     float leadYawRad,
                                     const CoopObstructionZone *avoidZone,
                                     CoopPreCutsceneSavedState *savedCutsceneState,
                                     uint32_t nowMs,
                                     bool mandatoryIntroOrReload = false,
                                     bool forcedYield = false)
{
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil || !gClient)
		return;
	const uint8_t localPid = gClient->LocalPlayerId();
	const uint8_t leadPid = gClient->ScriptLeadPlayerId();
	const bool fromCutscene = (savedCutsceneState != nullptr && savedCutsceneState->valid);

	// 1. Resolve effective player position, vehicle role, and vehicle pointer/netId.
	Vec3 effectivePos{};
	CoopPlayerVehicleRole role = CoopPlayerVehicleRole::OnFoot;
	CVehicle *drivenVeh = nil;
	uint16_t paxVehNetId = kInvalidEntityId;
	uint8_t paxSeat = 7u;
	uint8_t paxDriverPid = kInvalidPlayerId;
	float entityRadius = 0.8f;

	if(fromCutscene){
		effectivePos = (savedCutsceneState->wasDriver || savedCutsceneState->wasPassenger) &&
			(std::fabs(savedCutsceneState->vehPos.x) > 0.1f || std::fabs(savedCutsceneState->vehPos.y) > 0.1f)
			? savedCutsceneState->vehPos
			: savedCutsceneState->pedPos;
		if(savedCutsceneState->wasDriver){
			drivenVeh = ResolveSavedCutsceneVehicle(*savedCutsceneState);
			ReleaseCutsceneSavedVehiclePin(*savedCutsceneState);
			if(drivenVeh != nil){
				entityRadius = 2.6f;
				role = IsRoadVehicleEligibleForCoopTeleport(drivenVeh)
					? CoopPlayerVehicleRole::DriverRoadVehicle
					: CoopPlayerVehicleRole::DriverNonRoadVehicle;
			}
		}else if(savedCutsceneState->wasPassenger){
			paxVehNetId = savedCutsceneState->vehNetId;
			paxSeat = savedCutsceneState->seat;
			paxDriverPid = savedCutsceneState->driverPlayerId;
			// Refresh current driver seat occupant from live coordinator snapshot if available.
			if(paxVehNetId != kInvalidEntityId){
				if(const ManagedNetEntity *me = gClient->FindEntity(paxVehNetId))
					paxDriverPid = me->seatOccupants[0];
			}
			const bool hasLiveNonLeadPlayerDriver =
				(paxVehNetId != kInvalidEntityId &&
				 paxDriverPid != kInvalidPlayerId &&
				 paxDriverPid != localPid &&
				 paxDriverPid != leadPid);
			entityRadius = 2.6f;
			role = (hasLiveNonLeadPlayerDriver && savedCutsceneState->vehIsRoad)
				? CoopPlayerVehicleRole::PassengerInPlayerVehicle
				: CoopPlayerVehicleRole::PassengerInNpcOrNonRoadVehicle;
		}
	}else{
		const CVector lp = localPed->GetPosition();
		effectivePos = { lp.x, lp.y, lp.z };
		if(IsLocalPlayerPassenger()){
			CVehicle *pv = nil;
			uint8_t ps = 7u;
			GetLocalPassengerVehicleAndSeat(&pv, &ps);
			paxVehNetId = gClient->LocalVehicleId();
			paxSeat = ps;
			if(pv != nil){
				const CVector vp = pv->GetPosition();
				effectivePos = { vp.x, vp.y, vp.z };
			}
			if(paxVehNetId != kInvalidEntityId){
				if(const ManagedNetEntity *me = gClient->FindEntity(paxVehNetId))
					paxDriverPid = me->seatOccupants[0];
			}
			const bool hasLiveNonLeadPlayerDriver =
				(paxVehNetId != kInvalidEntityId &&
				 paxDriverPid != kInvalidPlayerId &&
				 paxDriverPid != localPid &&
				 paxDriverPid != leadPid);
			entityRadius = 2.6f;
			role = (hasLiveNonLeadPlayerDriver && IsRoadVehicleEligibleForCoopTeleport(pv))
				? CoopPlayerVehicleRole::PassengerInPlayerVehicle
				: CoopPlayerVehicleRole::PassengerInNpcOrNonRoadVehicle;
		}else if(localPed->bInVehicle && localPed->m_pMyVehicle != nil && localPed->m_pMyVehicle->pDriver == localPed){
			drivenVeh = localPed->m_pMyVehicle;
			const CVector vp = drivenVeh->GetPosition();
			effectivePos = { vp.x, vp.y, vp.z };
			entityRadius = 2.6f;
			role = IsRoadVehicleEligibleForCoopTeleport(drivenVeh)
				? CoopPlayerVehicleRole::DriverRoadVehicle
				: CoopPlayerVehicleRole::DriverNonRoadVehicle;
		}
	}

	// 2. Evaluate the pure Story Co-op regroup decision policy.
	CoopRegroupInput in{};
	in.reason = reason;
	in.vehicleRole = role;
	in.playerPos = effectivePos;
	in.leadPos = leadPos;
	in.maxRetainDistMeters = kCoopRetainPositionMaxDistMeters;
	in.mandatoryIntroOrReload = mandatoryIntroOrReload;
	in.forcedYield = forcedYield;
	const bool checkOpenMissionGarages = (reason == CoopRegroupTriggerReason::CutsceneEnd ||
	                                      reason == CoopRegroupTriggerReason::GarageTrapForced);
	in.playerInsideSealedGarage = IsPointInsideAnyClosedGarage(
		CVector(effectivePos.x, effectivePos.y, effectivePos.z), 0.5f, checkOpenMissionGarages);
	CoopObstructionZone synthesizedAvoid{};
	if(avoidZone != nullptr && avoidZone->active){
		synthesizedAvoid = *avoidZone;
	}else if(IsPointInsideJoeyGarageInterior(effectivePos, 1.0f)){
		synthesizedAvoid = MakeJoeyGarageInteriorZone();
	}
	in.obstructionZone = synthesizedAvoid;
	in.entityRadiusMeters = entityRadius;

	const CoopRegroupDecisionKind decision = DecideCoopNonLeadRegroup(in);
	const CoopObstructionZone *effectiveAvoid = synthesizedAvoid.active ? &synthesizedAvoid : nullptr;

	// 3. Execute decision cleanly.
	switch(decision){
	case CoopRegroupDecisionKind::RetainPosition: {
		if(fromCutscene)
			RestoreSavedCutscenePositionOnly(localPed, *savedCutsceneState, nowMs);
		break;
	}
	case CoopRegroupDecisionKind::NudgeClearOfObstructionWithVehicle: {
		if(drivenVeh != nil &&
		   TryTeleportDrivenVehicleToSafeRoadNearTarget(localPed, drivenVeh, leadPos, leadYawRad, localPid, effectiveAvoid)){
			ShowModeHudBanner("MOVED VEHICLE CLEAR OF CUTSCENE PATH", 2200u, SOUND_CLOCK_TICK);
		}else{
			SpawnLocalPlayerNearCoopLead(localPid, leadPos, leadYawRad, effectiveAvoid);
			ShowModeHudBanner("MOVED CLEAR OF CUTSCENE VEHICLE", 2200u, SOUND_CLOCK_TICK);
		}
		break;
	}
	case CoopRegroupDecisionKind::NudgeClearOfObstructionOnFoot: {
		SpawnLocalPlayerNearCoopLead(localPid, leadPos, leadYawRad, effectiveAvoid);
		ShowModeHudBanner("MOVED CLEAR OF CUTSCENE VEHICLE", 2200u, SOUND_CLOCK_TICK);
		break;
	}
	case CoopRegroupDecisionKind::TeleportWithVehicleToRoadNearLead: {
		if(drivenVeh != nil &&
		   TryTeleportDrivenVehicleToSafeRoadNearTarget(localPed, drivenVeh, leadPos, leadYawRad, localPid, effectiveAvoid)){
			ShowModeHudBanner("TELEPORTED WITH VEHICLE NEAR SCRIPT LEAD", 2200u, SOUND_CLOCK_TICK);
		}else{
			SpawnLocalPlayerNearCoopLead(localPid, leadPos, leadYawRad, effectiveAvoid);
			ShowModeHudBanner("NO SAFE ROAD NEARBY - TELEPORTED ON FOOT", 2400u, SOUND_CLOCK_TICK);
		}
		break;
	}
	case CoopRegroupDecisionKind::FollowDriverVehicle: {
		gPendingCoopPassengerFollow = {};
		gPendingCoopPassengerFollow.active = true;
		gPendingCoopPassengerFollow.vehNetId = paxVehNetId;
		gPendingCoopPassengerFollow.seat = paxSeat;
		gPendingCoopPassengerFollow.driverPlayerId = paxDriverPid;
		gPendingCoopPassengerFollow.fallbackLeadPos = leadPos;
		gPendingCoopPassengerFollow.fallbackLeadYawRad = leadYawRad;
		if(effectiveAvoid != nullptr)
			gPendingCoopPassengerFollow.avoidZone = *effectiveAvoid;
		gPendingCoopPassengerFollow.wasObstructed =
			(reason == CoopRegroupTriggerReason::CutsceneVehicleObstruction || forcedYield ||
			 (effectiveAvoid != nullptr && IsPointInCoopObstructionZone(effectivePos, 2.6f, *effectiveAvoid)));
		gPendingCoopPassengerFollow.returnToSavedSpot = false;
		gPendingCoopPassengerFollow.deadlineMs = nowMs + 2500u;
		break;
	}
	case CoopRegroupDecisionKind::TeleportOnFootNearLead: {
		SpawnLocalPlayerNearCoopLead(localPid, leadPos, leadYawRad, effectiveAvoid);
		if(!mandatoryIntroOrReload && reason != CoopRegroupTriggerReason::IntroOrReloadForced){
			if(role == CoopPlayerVehicleRole::DriverNonRoadVehicle ||
			   role == CoopPlayerVehicleRole::PassengerInNpcOrNonRoadVehicle){
				ShowModeHudBanner("NO SAFE ROAD NEARBY - TELEPORTED ON FOOT", 2400u, SOUND_CLOCK_TICK);
			}else{
				ShowModeHudBanner("TELEPORTED NEAR SCRIPT LEAD", 2000u, SOUND_CLOCK_TICK);
			}
		}
		break;
	}
	}

	if(savedCutsceneState != nullptr)
		*savedCutsceneState = {};
}

void StepPendingCoopPassengerFollow(CPlayerPed *localPed, uint8_t localPid, uint32_t nowMs)
{
	if(!gPendingCoopPassengerFollow.active || localPed == nil || !gClient)
		return;
	auto &pf = gPendingCoopPassengerFollow;
	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
		return;

	CVehicle *veh = (pf.vehNetId != kInvalidEntityId) ? FindSyncedVehicleByNetId(pf.vehNetId) : nil;
	const bool vehAlive = (veh != nil && veh->GetStatus() != STATUS_WRECKED &&
	                       !veh->bRenderScorched && veh->m_fHealth > 0.0f);

	auto fallbackNow = [&]() {
		const Vec3 fbPos = pf.fallbackLeadPos;
		const float fbYaw = pf.fallbackLeadYawRad;
		const CoopObstructionZone az = pf.avoidZone;
		const bool wasObs = pf.wasObstructed;
		const bool retSaved = pf.returnToSavedSpot;
		pf = {};
		if(retSaved){
			const CVector dest = ClampToSafeWorldSectorBounds(fbPos);
			localPed->Teleport(dest);
			localPed->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			localPed->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			localPed->SetHeading(fbYaw);
			CStreaming::LoadScene(dest);
			TheCamera.Fade(0.0f, FADE_IN);
			TheCamera.RestoreWithJumpCut();
			return;
		}
		SpawnLocalPlayerNearCoopLead(localPid, fbPos, fbYaw, az.active ? &az : nullptr);
		ShowModeHudBanner(wasObs ? "MOVED CLEAR OF CUTSCENE VEHICLE"
		                         : "NO SAFE ROAD NEARBY - TELEPORTED ON FOOT",
		                  2400u, SOUND_CLOCK_TICK);
	};

	if(!vehAlive){
		fallbackNow();
		return;
	}

	const CVector vp = veh->GetPosition();
	const float dx = vp.x - pf.fallbackLeadPos.x;
	const float dy = vp.y - pf.fallbackLeadPos.y;
	const bool vehInRange = (dx * dx + dy * dy) <= (kCoopRetainPositionMaxDistMeters * kCoopRetainPositionMaxDistMeters);
	const bool vehClearOfAvoid = !pf.avoidZone.active ||
		!IsPointInCoopObstructionZone({ vp.x, vp.y, vp.z }, 2.6f, pf.avoidZone);

	if(vehInRange && vehClearOfAvoid){
		if(IsLocalPlayerPassenger() && gClient->LocalVehicleId() == pf.vehNetId){
			pf = {};
			return;
		}
		if(pf.lastRequestMs == 0u || nowMs - pf.lastRequestMs >= 350u){
			const CVector doorSpot = ComputeSafeDoorExitWorldPos(veh, pf.seat, localPed);
			Re3SpawnQueryState st{};
			st.ignoreEntity = localPed;
			Re3EnsureSceneLoaded({ vp.x, vp.y, vp.z }, &st);
			localPed->Teleport(ClampToSafeWorldSectorBounds({ doorSpot.x, doorSpot.y, doorSpot.z }));
			localPed->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			localPed->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			gClient->RequestVehicleSeat(pf.vehNetId, pf.seat, 4u);
			pf.lastRequestMs = nowMs;
		}
	}

	if(nowMs >= pf.deadlineMs){
		if(IsLocalPlayerPassenger() && gClient->LocalVehicleId() == pf.vehNetId && vehInRange && vehClearOfAvoid){
			pf = {};
			return;
		}
		fallbackNow();
	}
}

void StepStoryCoopRuntime(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	if(gClient->ServerManifest().mode != GameModeId::StoryCoop)
		return;

	const bool isLead = gClient->IsLocalScriptLead();
	const uint8_t localPid = gClient->LocalPlayerId();
	CPlayerPed *localPed = FindPlayerPed();

	// 1. Keep QuestSetMultiplayerMissionless synchronized with Lead role (supports safe transfer & failover!).
	CoopLeadAssignEvent leadEv{};
	while(gClient->PopCoopLeadAssignEvent(leadEv)){
		if(leadEv.campaignId != 0u)
			gActiveCoopCampaignId = leadEv.campaignId;
		char msg[96]{};
		if(leadEv.leadPlayerId == localPid){
			// If we were watching a replicated non-lead cutscene when promoted to Script Lead
			// (e.g., old Lead disconnected mid-cutscene), cleanly exit and restore our true spot!
			if(gPreCutsceneSavedState.valid ||
			   (!gWasLocalScriptLeadPrev && (CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded()))){
				gPendingCutsceneSeekMs = 0u;
				gHasLastCutsceneStreamCamPos = false;
				RestoreHiddenCutsceneStaticDoors();
				if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
					CCutsceneMgr::FinishCutscene();
				if(CCutsceneMgr::HasLoaded() || CCutsceneMgr::ms_cutsceneLoadStatus != 0u)
					CCutsceneMgr::DeleteCutsceneData();
				if(gPreCutsceneSavedState.valid){
					RestoreSavedCutscenePositionOnly(localPed, gPreCutsceneSavedState, nowMs);
					gPreCutsceneSavedState = {};
				}
			}
			const bool promotedFromNonLead = !gWasLocalScriptLeadPrev &&
				(leadEv.reason == CoopLeadReason::Failover || leadEv.reason == CoopLeadReason::ManualTransfer);
			if(promotedFromNonLead){
				const std::string coopDir = coopsave::ResolveCoopDirectoryFromSavePrefix(GetActiveSavePrefixString());
				const std::string mirrorPath = (gActiveCoopCampaignId != 0u)
					? coopsave::CoopMirrorSlotPath(coopDir, gActiveCoopCampaignId)
					: std::string{};
				if(gRole == SessionRole::HostListenServer && !mirrorPath.empty() && VerifyTempSaveFile(mirrorPath)){
					std::snprintf(msg, sizeof(msg), "SCRIPT LEAD ASSIGNED - LOADING MIRRORED CAMPAIGN...");
					RequestReloadStoryCoopHostWorld(mirrorPath, gActiveCoopCampaignId, false);
				}else{
					// Clear any frozen tick-4 intro/mission flags so dedicated-server Lead transfer
					// resumes cleanly in open Liberty City instead of Callahan Bridge intro!
					CGame::playingIntro = false;
					CTheScripts::bAlreadyRunningAMissionScript = false;
					if(CTheScripts::OnAMissionFlag != 0u)
						*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
					CTheScripts::MissionCleanUp.Process();
					std::snprintf(msg, sizeof(msg), "YOU ARE NOW THE STORY SCRIPT LEAD!");
				}
			}else{
				std::snprintf(msg, sizeof(msg), "YOU ARE NOW THE STORY SCRIPT LEAD!");
			}
		}else{
			if(gWasLocalScriptLeadPrev){
				// Stepping down from Lead on ManualTransfer: clean up active local mission cleanly
				// instead of freezing main.scm mid-opcode!
				CTheScripts::bAlreadyRunningAMissionScript = false;
				if(CTheScripts::OnAMissionFlag != 0u)
					*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
				CTheScripts::MissionCleanUp.Process();
			}
			// If the previous Lead disconnected or transferred mid-cutscene, exit the replicated
			// cutscene immediately so this peer is never stranded at streamVec.
			CoopPreCutsceneSavedState interruptedCutsceneState{};
			bool exitedMidCutscene = false;
			if(gPreCutsceneSavedState.valid || CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded()){
				gPendingCutsceneSeekMs = 0u;
				gHasLastCutsceneStreamCamPos = false;
				RestoreHiddenCutsceneStaticDoors();
				if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
					CCutsceneMgr::FinishCutscene();
				if(CCutsceneMgr::HasLoaded() || CCutsceneMgr::ms_cutsceneLoadStatus != 0u)
					CCutsceneMgr::DeleteCutsceneData();
				if(gPreCutsceneSavedState.valid){
					interruptedCutsceneState = gPreCutsceneSavedState;
					gPreCutsceneSavedState = {};
					exitedMidCutscene = true;
				}
			}
			if(leadEv.reason == CoopLeadReason::Failover || leadEv.reason == CoopLeadReason::ManualTransfer){
				ReleaseCutsceneSavedVehiclePin(gPendingLeadPromotionRegroup.cutsceneSavedState);
				gPendingLeadPromotionRegroup = {};
				gPendingLeadPromotionRegroup.active = true;
				gPendingLeadPromotionRegroup.newLeadPlayerId = leadEv.leadPlayerId;
				gPendingLeadPromotionRegroup.sinceMs = nowMs;
				gPendingLeadPromotionRegroup.hadCutsceneSavedState = exitedMidCutscene;
				if(exitedMidCutscene)
					gPendingLeadPromotionRegroup.cutsceneSavedState = interruptedCutsceneState;
			}else if(exitedMidCutscene){
				RestoreSavedCutscenePositionOnly(localPed, interruptedCutsceneState, nowMs);
			}
			const std::string leadName = ResolveCrewMemberDisplayName(leadEv.leadPlayerId);
			std::snprintf(msg, sizeof(msg), "%s IS NOW THE STORY SCRIPT LEAD", leadName.c_str());
		}
		ShowModeHudBanner(msg, 2600u, SOUND_CLOCK_TICK);
	}
	gWasLocalScriptLeadPrev = isLead;
	const bool shouldBeMissionless = !isLead;
	if(QuestIsMultiplayerMissionless() != shouldBeMissionless)
		QuestSetMultiplayerMissionless(shouldBeMissionless);

	// 2. Downed immobilization / VR Hand-Proximity Revive / Teammate-Follow Spectator Camera / Respawn
	const bool missionActiveLocal = isLead
		? CTheScripts::IsPlayerOnAMission()
		: (gClient->CurrentStoryCoopMissionState().phase == CoopMissionPhase::MissionActive);
	if(!missionActiveLocal){
		if((gLocalCoopDowned || gLocalCoopSpectating) && localPed != nil &&
		   !localPed->DyingOrDead() && localPed->m_fHealth <= 1.0f){
			localPed->m_fHealth = static_cast<float>(CoopDownedController::kRevivedHealth);
		}
		ReleaseStoryCoopDownedAndSpectatePresentation();
		gLocalCoopDowned = false;
		gLocalCoopSpectating = false;
		gHandledCoopTeamWipe = false;
		gPrevCoopTeamWipedSeen = false;
		gReportedLocalBustedInMission = false;
		gPrevLocalCoopLifeState = CoopPlayerLifeState::Alive;
	}else{
		const auto &downedStates = gClient->CurrentStoryCoopDownedStates();
		const bool teamWipedNow = gClient->IsStoryCoopTeamWiped();
		if(teamWipedNow && !gPrevCoopTeamWipedSeen){
			gPrevCoopTeamWipedSeen = true;
			if(!isLead)
				ShowModeHudBanner("TEAM WIPED - MISSION FAILED!", 3200u, SOUND_FRONTEND_FAIL);
		}
		auto myDIt = downedStates.find(localPid);
		if(myDIt != downedStates.end()){
			const CoopPlayerDownedState &mySt = myDIt->second;
			const CoopPlayerLifeState prevLife = gPrevLocalCoopLifeState;
			gPrevLocalCoopLifeState = mySt.lifeState;
			gLocalCoopDowned = (mySt.lifeState == CoopPlayerLifeState::Downed);
			gLocalCoopSpectating = (mySt.lifeState == CoopPlayerLifeState::Spectating ||
			                        mySt.lifeState == CoopPlayerLifeState::Respawning);
			if(mySt.lifeState == CoopPlayerLifeState::Alive && localPed != nil){
				if(prevLife == CoopPlayerLifeState::Downed){
					ReleaseStoryCoopDownedAndSpectatePresentation();
					localPed->m_fHealth = static_cast<float>(CoopDownedController::kRevivedHealth);
					ShowModeHudBanner("REVIVED BY TEAMMATE!", 2200u, SOUND_CLOCK_TICK);
				}else if(prevLife == CoopPlayerLifeState::Respawning || prevLife == CoopPlayerLifeState::Spectating){
					ReleaseStoryCoopDownedAndSpectatePresentation();
					localPed->m_fHealth = 100.0f;
					// Teleport respawned player safely near an alive teammate (preferring Script Lead).
					Vec3 anchorPos{};
					bool hasAnchor = false;
					const uint8_t leadPid = gClient->ScriptLeadPlayerId();
					if(auto lIt = gRemoteProxies.find(leadPid);
					   lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u){
						auto ldIt = downedStates.find(leadPid);
						if(ldIt == downedStates.end() || ldIt->second.lifeState == CoopPlayerLifeState::Alive){
							anchorPos = lIt->second.lastSampled.rootPos;
							hasAnchor = true;
						}
					}
					if(!hasAnchor){
						for(const auto &rkv : gRemoteProxies){
							if(rkv.second.lastSeenMs == 0u) continue;
							auto rdIt = downedStates.find(rkv.first);
							if(rdIt == downedStates.end() || rdIt->second.lifeState == CoopPlayerLifeState::Alive){
								anchorPos = rkv.second.lastSampled.rootPos;
								hasAnchor = true;
								break;
							}
						}
					}
					if(hasAnchor)
						TeleportLocalPlayerToSafeStreet(ArenaMapId::LibertyCity, localPid, &anchorPos, nullptr);
					ShowModeHudBanner("RESPAWNED NEAR CREW (SHARED LIFE USED)", 2200u, SOUND_CLOCK_TICK);
				}
			}
			// Immobilize Downed players so they cannot roam, shoot, or drive while bleeding out!
			if(gLocalCoopDowned && localPed != nil){
				localPed->m_fHealth = std::max(1.0f, localPed->m_fHealth);
				localPed->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
				if(localPed->bInVehicle && localPed->m_pMyVehicle != nil){
					localPed->m_pMyVehicle->m_fGasPedal = 0.0f;
					localPed->m_pMyVehicle->m_fBrakePedal = 1.0f;
				}
				if(!gCoopDownedLockedControls){
					if(CPad *pad = CPad::GetPad(0)){
						pad->SetDisablePlayerControls(PLAYERCONTROL_CUTSCENE);
						gCoopDownedLockedControls = true;
					}
				}
				char downTip[96]{};
				if(mySt.reviveProgressPct > 0u)
					std::snprintf(downTip, sizeof(downTip), "BEING REVIVED... %u%%", unsigned(mySt.reviveProgressPct));
				else
					std::snprintf(downTip, sizeof(downTip), "DOWNED (%us) - TEAMMATE CAN REVIVE YOU",
					              unsigned((mySt.bleedoutRemainingMs + 999u) / 1000u));
				ShowPersistentModeHudTip(downTip, nowMs, 350u);
			}else if(gLocalCoopSpectating && localPed != nil){
				// Immobilize local ped and attach a live teammate-follow spectator camera!
				localPed->m_fHealth = std::max(1.0f, localPed->m_fHealth);
				localPed->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
				if(!gCoopDownedLockedControls){
					if(CPad *pad = CPad::GetPad(0)){
						pad->SetDisablePlayerControls(PLAYERCONTROL_CUTSCENE);
						gCoopDownedLockedControls = true;
					}
				}
				std::vector<uint8_t> aliveTeammates;
				for(const auto &rkv : gRemoteProxies){
					if(rkv.first == localPid || rkv.second.lastSeenMs == 0u)
						continue;
					auto dIt = downedStates.find(rkv.first);
					if(dIt == downedStates.end() || dIt->second.lifeState == CoopPlayerLifeState::Alive)
						aliveTeammates.push_back(rkv.first);
				}
				std::sort(aliveTeammates.begin(), aliveTeammates.end());
				if(!aliveTeammates.empty() && !CCutsceneMgr::IsRunning() && !gLocalApplyingScriptedCam){
					int curIdx = 0;
					for(size_t i = 0; i < aliveTeammates.size(); ++i){
						if(aliveTeammates[i] == gCoopSpectateTargetPid){
							curIdx = static_cast<int>(i);
							break;
						}
					}
					if(CPad *pad = CPad::GetPad(0)){
						const bool prevNow = pad->GetDPadLeft() || pad->GetLeftStickX() < -80;
						const bool nextNow = pad->GetDPadRight() || pad->GetLeftStickX() > 80;
						if(prevNow && !gCoopSpectatePrevLatch)
							curIdx = (curIdx + static_cast<int>(aliveTeammates.size()) - 1) % static_cast<int>(aliveTeammates.size());
						else if(nextNow && !gCoopSpectateNextLatch)
							curIdx = (curIdx + 1) % static_cast<int>(aliveTeammates.size());
						gCoopSpectatePrevLatch = prevNow;
						gCoopSpectateNextLatch = nextNow;
					}
					gCoopSpectateTargetPid = aliveTeammates[curIdx];
					if(auto tIt = gRemoteProxies.find(gCoopSpectateTargetPid); tIt != gRemoteProxies.end()){
						const NetVrRigSnapshot &ts = tIt->second.lastSampled;
						const float fwdX = -std::sin(ts.bodyYawRad);
						const float fwdY = std::cos(ts.bodyYawRad);
						const CVector lookAt = ClampToSafeWorldSectorBounds({ ts.rootPos.x, ts.rootPos.y, ts.rootPos.z + 0.85f });
						const CVector camPos = ClampToSafeWorldSectorBounds({
							ts.rootPos.x - fwdX * 4.4f,
							ts.rootPos.y - fwdY * 4.4f,
							ts.rootPos.z + 2.3f
						});
						gCoopSpectateCamActive = true;
						TheCamera.SetCamPositionForFixedMode(camPos, CVector(0.0f, 0.0f, 0.0f));
						TheCamera.TakeControlNoEntity(lookAt, JUMP_CUT, CAMCONTROL_SCRIPT);
					}
					const std::string tName = ResolveCrewMemberDisplayName(gCoopSpectateTargetPid);
					char specTip[112]{};
					if(mySt.lifeState == CoopPlayerLifeState::Respawning){
						std::snprintf(specTip, sizeof(specTip), "RESPAWNING NEAR %s IN %us...",
						              tName.c_str(), unsigned((mySt.respawnDelayMs + 999u) / 1000u));
					}else{
						std::snprintf(specTip, sizeof(specTip), "SPECTATING %s (0 LIVES)%s",
						              tName.c_str(),
						              aliveTeammates.size() > 1u ? " | L/R SWITCH" : "");
					}
					ShowPersistentModeHudTip(specTip, nowMs, 350u);
				}else if(mySt.lifeState == CoopPlayerLifeState::Respawning){
					char specTip[80]{};
					std::snprintf(specTip, sizeof(specTip), "RESPAWNING IN %us...",
					              unsigned((mySt.respawnDelayMs + 999u) / 1000u));
					ShowPersistentModeHudTip(specTip, nowMs, 350u);
				}
			}else if(gCoopDownedLockedControls || gCoopSpectateCamActive){
				ReleaseStoryCoopDownedAndSpectatePresentation();
			}
		}
		// Report local bust during an active mission so CoopDownedController tracks shared lives / wipe.
		const bool localBustedNow = (localPed != nil &&
			(localPed->m_nPedState == PED_ARRESTED ||
			 CWorld::Players[CWorld::PlayerInFocus].m_WBState == WBSTATE_BUSTED));
		if(localBustedNow && !gReportedLocalBustedInMission){
			gReportedLocalBustedInMission = true;
			const CVector lp = localPed->GetPosition();
			CoopObjectiveTriggerEvent bev{};
			bev.kind = CoopObjectiveTriggerKind::BustedReported;
			bev.pos = { lp.x, lp.y, lp.z };
			gClient->SendCoopObjectiveTrigger(bev);
		}else if(!localBustedNow){
			gReportedLocalBustedInMission = false;
		}
		// If local player is Alive, check proximity to any Downed teammate to send VR/Button ReviveHoldPulse!
		if(localPed != nil && !gLocalCoopDowned && !gLocalCoopSpectating &&
		   nowMs - gLastCoopRevivePulseMs >= 100u){
			const CVector lp = localPed->GetPosition();
			CPad *pad = CPad::GetPad(0);
			const bool holdingButton = (pad != nil && (pad->GetTriangle() || pad->GetCross() || pad->GetSprint()));
			for(const auto &dkv : downedStates){
				if(dkv.first == localPid || dkv.second.lifeState != CoopPlayerLifeState::Downed)
					continue;
				const float dx = lp.x - dkv.second.downedPos.x;
				const float dy = lp.y - dkv.second.downedPos.y;
				const float dz = lp.z - dkv.second.downedPos.z;
				if(dx * dx + dy * dy + dz * dz <= CoopDownedController::kReviveMaxDistanceMeters * CoopDownedController::kReviveMaxDistanceMeters){
					// Also support hands-on VR proximity revive: reach toward downed teammate & hold grip/trigger!
					bool holdingVrHandRevive = false;
					for(int h = 0; h < 2; ++h){
						CMatrix hm;
						float grip = 0.0f, trig = 0.0f;
						if(OculusVR::GetTrackedVisualHandMatrix(h, &hm, &grip, &trig) &&
						   (grip >= 0.45f || trig >= 0.45f)){
							const CVector hp = hm.GetPosition();
							const float hdx = hp.x - dkv.second.downedPos.x;
							const float hdy = hp.y - dkv.second.downedPos.y;
							const float hdz = hp.z - dkv.second.downedPos.z;
							if(hdx * hdx + hdy * hdy + hdz * hdz <= 1.35f * 1.35f){
								holdingVrHandRevive = true;
								break;
							}
						}
					}
					const std::string mateName = ResolveCrewMemberDisplayName(dkv.first);
					if(holdingButton || holdingVrHandRevive){
						gLastCoopRevivePulseMs = nowMs;
						CoopObjectiveTriggerEvent rev{};
						rev.kind = CoopObjectiveTriggerKind::ReviveHoldPulse;
						rev.auxByte = dkv.first;
						rev.pos = { lp.x, lp.y, lp.z };
						gClient->SendCoopObjectiveTrigger(rev);
						char rtip[80]{};
						std::snprintf(rtip, sizeof(rtip), "REVIVING %s... %u%%",
						              mateName.c_str(), unsigned(dkv.second.reviveProgressPct));
						ShowPersistentModeHudTip(rtip, nowMs, 250u);
					}else{
						char rtip[96]{};
						std::snprintf(rtip, sizeof(rtip), "HOLD ACTION OR GRAB TO REVIVE %s", mateName.c_str());
						ShowPersistentModeHudTip(rtip, nowMs, 450u);
					}
					break;
				}
			}
		}
	}

	// 3. Lead-side Story Co-op authority loop
	if(isLead){
		const bool onMissionNow = CTheScripts::IsPlayerOnAMission();
		const bool cutNow = CCutsceneMgr::IsRunning();

		// 3.0 Team-wipe mission failure & MISSION_REPLAY / orphan OnAMissionFlag safety watchdogs
		if(onMissionNow && gClient->IsStoryCoopTeamWiped() && !gHandledCoopTeamWipe){
			gHandledCoopTeamWipe = true;
			gLocalCoopDowned = false;
			gLocalCoopSpectating = false;
			if(localPed != nil){
				localPed->m_fHealth = 100.0f;
				localPed->bFadeOut = false;
			}
			CWorld::Players[0].MakePlayerSafe(false);
			if(CPad *pad = CPad::GetPad(0))
				pad->DisablePlayerControls = PLAYERCONTROL_ENABLED;

			bool unwoundMissionScript = false;
			for(CRunningScript *s = CTheScripts::pActiveScripts; s != nil; s = s->GetNext()){
				if(!s->m_bMissionFlag)
					continue;
				CTheScripts::bMissionPassedForAutosave = false;
#ifdef MISSION_REPLAY
				if(AllowMissionReplay == MISSION_RETRY_STAGE_WAIT_FOR_USER){
					AllowMissionReplay = MISSION_RETRY_STAGE_NORMAL;
					doingMissionRetry = false;
				}
				if(s->CanAllowMissionReplay())
					AllowMissionReplay = MISSION_RETRY_STAGE_WAIT_FOR_SCRIPT_TO_TERMINATE;
#endif
				if(s->m_nStackPointer > 0){
					while(s->m_nStackPointer > 1)
						--s->m_nStackPointer;
					s->m_nIp = s->m_anStack[--s->m_nStackPointer];
					s->m_bDeatharrestExecuted = true;
					s->m_nWakeTime = 0;
					unwoundMissionScript = true;
				}
			}
			if(CTheScripts::OnAMissionFlag != 0u)
				*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
			if(!unwoundMissionScript){
				CTheScripts::bAlreadyRunningAMissionScript = false;
				CTheScripts::MissionCleanUp.Process();
			}
			gLastCoopMissionStateSyncMs = 0u;
			gLastCoopMissionBlipSyncMs = 0u;
			ShowModeHudBanner("TEAM WIPED - MISSION FAILED!", 3200u, SOUND_FRONTEND_FAIL);
		}

		// Track whether an actual story mission script (m_bMissionFlag) is active so if it
		// ever disappears while OnAMissionFlag stays stuck at 1, we recover cleanly instead of
		// soft-locking mission-giver markers!
		bool hasMissionFlagScript = false;
		for(CRunningScript *s = CTheScripts::pActiveScripts; s != nil; s = s->GetNext()){
			if(s->m_bMissionFlag){
				hasMissionFlagScript = true;
				break;
			}
		}
		if(hasMissionFlagScript){
			gLeadHadMissionFlagScript = true;
			gLeadOrphanOnMissionSinceMs = 0u;
		}else if(gLeadHadMissionFlagScript && onMissionNow &&
		         !cutNow && !CCutsceneMgr::IsCutsceneProcessing()){
			if(gLeadOrphanOnMissionSinceMs == 0u){
				gLeadOrphanOnMissionSinceMs = nowMs;
			}else if(nowMs >= gLeadOrphanOnMissionSinceMs && (nowMs - gLeadOrphanOnMissionSinceMs) >= 1500u){
				CTheScripts::bAlreadyRunningAMissionScript = false;
				if(CTheScripts::OnAMissionFlag != 0u)
					*(int32 *)&CTheScripts::ScriptSpace[CTheScripts::OnAMissionFlag] = 0;
				CTheScripts::MissionCleanUp.Process();
				gLeadHadMissionFlagScript = false;
				gLeadOrphanOnMissionSinceMs = 0u;
				gLastCoopMissionStateSyncMs = 0u;
				gLastCoopMissionBlipSyncMs = 0u;
			}
		}else if(!onMissionNow){
			gLeadHadMissionFlagScript = false;
			gLeadOrphanOnMissionSinceMs = 0u;
		}

#ifdef MISSION_REPLAY
		// Never let AllowMissionReplay stay stuck in WAIT_FOR_USER if the menu was closed/interrupted,
		// or stuck in WAIT_FOR_SCRIPT_TO_TERMINATE after the mission script already exited.
		if(AllowMissionReplay == MISSION_RETRY_STAGE_WAIT_FOR_USER &&
		   !FrontEndMenuManager.m_bMenuActive &&
		   !FrontEndMenuManager.m_bStartUpFrontEndRequested){
			AllowMissionReplay = MISSION_RETRY_STAGE_NORMAL;
			doingMissionRetry = false;
		}
		if(AllowMissionReplay == MISSION_RETRY_STAGE_WAIT_FOR_SCRIPT_TO_TERMINATE &&
		   !hasMissionFlagScript && !CTheScripts::bAlreadyRunningAMissionScript){
			AllowMissionReplay = MISSION_RETRY_STAGE_START_PROCESSING;
		}
#endif

		// 3a. Synced Cutscene Start & End+Regroup broadcast
		if(cutNow && !gPrevLeadCutsceneRunning){
			const char *cname = CCutsceneMgr::GetCutsceneName();
			gLastLeadCutsceneName = (cname != nil) ? std::string(cname, strnlen(cname, CUTSCENENAMESIZE)) : "";
			CoopCutsceneSyncEvent ce{};
			ce.action = CoopCutsceneAction::Start;
			ce.cutsceneName = gLastLeadCutsceneName;
			// Capture exact CCutsceneMgr / TheCamera cutscene offset verbatim — NEVER substitute
			// localPed->GetPosition() when cutOff is (0,0,0), because world-space intro cutscenes
			// (BET, JB) use an exact (0,0,0) offset and adding player coords shifts them into the ocean!
			const CVector cutOff = TheCamera.m_vecCutSceneOffset;
			ce.cutsceneOffset = { cutOff.x, cutOff.y, cutOff.z };
			if(localPed != nil){
				const CVector lp = localPed->GetPosition();
				ce.regroupPos = { lp.x, lp.y, lp.z };
				ce.regroupHeadingRad = localPed->m_fRotationCur;
			}
			// Capture MI_SPECIAL01..04 & MI_CUTOBJ01..05 model names currently loaded on Lead
			for(int s = 0; s < 4; ++s){
				const int32 mid = MI_SPECIAL01 + s;
				if(CStreaming::HasModelLoaded(mid)){
					if(CBaseModelInfo *mi = CModelInfo::GetModelInfo(mid)){
						const char *mn = mi->GetModelName();
						if(mn != nil && mn[0] != '\0')
							ce.specialModelNames[static_cast<size_t>(s)] = std::string(mn, strnlen(mn, 15));
					}
				}
			}
			for(int c = 0; c < 5; ++c){
				const int32 mid = MI_CUTOBJ01 + c;
				if(CStreaming::HasModelLoaded(mid)){
					if(CBaseModelInfo *mi = CModelInfo::GetModelInfo(mid)){
						const char *mn = mi->GetModelName();
						if(mn != nil && mn[0] != '\0')
							ce.cutObjModelNames[static_cast<size_t>(c)] = std::string(mn, strnlen(mn, 15));
					}
				}
			}
			// Capture every cutscene object/head + its animation name (including CCutsceneHead lip-sync!)
			ce.currLevel = static_cast<int8_t>(std::clamp<int>(CGame::currLevel, 1, 3));
			{
				const CVector camP = TheCamera.GetPosition();
				if(std::fabs(camP.x) > 0.1f || std::fabs(camP.y) > 0.1f)
					ce.camStartPos = { camP.x, camP.y, camP.z };
			}
			const int32 numObjs = std::min<int32>(CCutsceneMgr::GetNumCutsceneObjects(), static_cast<int32>(CoopCutsceneSyncEvent::kMaxActors));
			std::vector<CCutsceneObject *> capturedPtrs;
			capturedPtrs.reserve(static_cast<size_t>(numObjs));
			for(int32 oi = 0; oi < numObjs; ++oi){
				CCutsceneObject *cobj = CCutsceneMgr::GetCutsceneObject(oi);
				if(cobj == nil) continue;
				CoopCutsceneActorEntry ae{};
				ae.modelId = static_cast<uint16_t>(std::max<int32>(0, cobj->GetModelIndex()));
				if(CBaseModelInfo *mi = CModelInfo::GetModelInfo(cobj->GetModelIndex())){
					const char *mn = mi->GetModelName();
					if(mn != nil && mn[0] != '\0')
						ae.modelName = std::string(mn, strnlen(mn, 23));
				}
				if(auto hit = gLeadCutsceneHeads.find(cobj); hit != gLeadCutsceneHeads.end()){
					ae.isHead = 1u;
					ae.animName = hit->second.animName;
					ae.parentIdx = -1;
					for(size_t pi = 0; pi < capturedPtrs.size(); ++pi){
						if(capturedPtrs[pi] == hit->second.parentObj){
							ae.parentIdx = static_cast<int8_t>(pi);
							break;
						}
					}
				}else{
					ae.isHead = 0u;
					ae.parentIdx = -1;
					if(RpClump *cl = SafeGetClump(cobj)){
						if(CAnimBlendAssociation *assoc = RpAnimBlendClumpGetFirstAssociation(cl)){
							if(assoc->hierarchy != nil && assoc->hierarchy->name[0] != '\0')
								ae.animName = std::string(assoc->hierarchy->name, strnlen(assoc->hierarchy->name, 23));
						}
					}
				}
				capturedPtrs.push_back(cobj);
				ce.actors.push_back(std::move(ae));
			}
			// Capture nearby scripted door/mission objects (e.g. Luigi's Club back alley door) within 35 m
			if(CObjectPool *oPool = CPools::GetObjectPool()){
				const int32 oSize = oPool->GetSize();
				for(int32 oi = 0; oi < oSize && ce.doors.size() < CoopCutsceneSyncEvent::kMaxDoors; ++oi){
					CObject *obj = oPool->GetSlot(oi);
					if(obj == nil) continue;
					if(obj->ObjectCreatedBy != MISSION_OBJECT && obj->ObjectCreatedBy != GAME_OBJECT)
						continue;
					const CVector op = obj->GetPosition();
					const float dx = op.x - ce.cutsceneOffset.x;
					const float dy = op.y - ce.cutsceneOffset.y;
					if(dx * dx + dy * dy > 35.0f * 35.0f)
						continue;
					if(CBaseModelInfo *omi = CModelInfo::GetModelInfo(obj->GetModelIndex())){
						const char *omn = omi->GetModelName();
						bool looksLikeDoor = (obj->ObjectCreatedBy == MISSION_OBJECT);
						if(!looksLikeDoor && omn != nil){
							std::string s(omn);
							for(char &ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
							if(s.find("door") != std::string::npos || s.find("gate") != std::string::npos)
								looksLikeDoor = true;
						}
						if(looksLikeDoor){
							CoopCutsceneDoorState ds{};
							ds.modelId = static_cast<uint16_t>(std::max<int32>(0, obj->GetModelIndex()));
							ds.pos = { op.x, op.y, op.z };
							ds.headingRad = obj->GetForward().Heading();
							ce.doors.push_back(ds);
						}
					}
				}
			}
			// Push all currently open/moving garages immediately so cutscene garage doors match!
			const uint32 numGar = std::min<uint32>(CGarages::NumGarages, NUM_GARAGES);
			for(uint32 gi = 0u; gi < numGar; ++gi){
				CGarage &g = CGarages::aGarages[gi];
				if(g.m_eGarageState != GS_FULLYCLOSED){
					const float ratio = (g.m_fDoorHeight > 0.05f)
						? std::clamp(g.m_fDoorPos / g.m_fDoorHeight, 0.0f, 1.0f) : 1.0f;
					gClient->SendGarageDoorSync(static_cast<uint8_t>(gi), g.m_eGarageState,
					                            static_cast<uint8_t>(std::lround(ratio * 255.0f)));
				}
			}
			gClient->SendCoopCutsceneSync(ce);
		}else if(!cutNow && gPrevLeadCutsceneRunning){
			gLeadCutsceneHeads.clear();
			CoopCutsceneSyncEvent ce{};
			ce.action = CoopCutsceneAction::EndAndRegroup;
			ce.cutsceneName = gLastLeadCutsceneName;
			if(localPed != nil){
				const CVector lp = localPed->GetPosition();
				ce.regroupPos = { lp.x, lp.y, lp.z };
				ce.regroupHeadingRad = localPed->m_fRotationCur;
			}
			gClient->SendCoopCutsceneSync(ce);
		}
		gPrevLeadCutsceneRunning = cutNow;

		// 3a2. Semi-cutscene scripted widescreen camera sync (SET_FIXED_CAMERA_POSITION + Widescreen)
		const bool scriptedCamNow = !cutNow && !CCutsceneMgr::IsCutsceneProcessing() && TheCamera.m_WideScreenOn;
		if(scriptedCamNow && (!gPrevLeadScriptedCamActive || nowMs - gLastLeadScriptedCamSendMs >= 50u)){
			gLastLeadScriptedCamSendMs = nowMs;
			CoopScriptedCameraState cs{};
			cs.active = true;
			const CVector cp = TheCamera.GetPosition();
			const CVector cf = TheCamera.GetForward();
			const CVector cu = TheCamera.GetUp();
			cs.pos = { cp.x, cp.y, cp.z };
			cs.forward = { cf.x, cf.y, cf.z };
			cs.up = { cu.x, cu.y, cu.z };
			const float fov = TheCamera.Cams[TheCamera.ActiveCam].FOV;
			cs.fovDeg = (fov >= 20.0f && fov <= 120.0f) ? fov : 70.0f;
			gClient->SendCoopScriptedCamera(cs);
		}
		// While Lead is in a widescreen scripted vehicle sequence (e.g., Cipriani's Chauffeur
		// driving Toni's Mafia Sentinel out of Joey's garage, or any scripted autopilot car),
		// proactively nudge any obstructing non-lead player (on foot OR in a vehicle) clear of the path!
		if(scriptedCamNow && localPed != nil && !gRemoteProxies.empty()){
			const CVector lp = localPed->GetPosition();
			const CoopObstructionZone joeyZone = MakeCiprianiChauffeurJoeyGarageCorridor();
			const bool nearJoeyGarage =
				IsPointInCoopObstructionZone({ lp.x, lp.y, lp.z }, 4.0f, joeyZone);
			CoopObstructionZone liveVehZone{};
			if(localPed->bInVehicle && localPed->m_pMyVehicle != nil){
				CVehicle *lv = localPed->m_pMyVehicle;
				const bool ctrlDisabled = (CPad::GetPad(0) != nil && CPad::GetPad(0)->DisablePlayerControls != 0);
				const bool scriptedAuto = ShouldPreserveLocalScriptedAutopilot(
					lv->GetStatus(), lv->AutoPilot.m_nCarMission, lv->AutoPilot.m_nTempAction,
					lv->VehicleCreatedBy == MISSION_VEHICLE, ctrlDisabled, true);
				if(scriptedAuto || nearJoeyGarage){
					const CVector vp = lv->GetPosition();
					const CVector vf = lv->GetForward();
					const CVector &dest = lv->AutoPilot.m_vecDestinationCoors;
					const bool hasDest = (std::fabs(dest.x) > 0.1f || std::fabs(dest.y) > 0.1f);
					const Vec3 destVec{ dest.x, dest.y, dest.z };
					liveVehZone = MakeScriptedVehicleCorridor(
						{ vp.x, vp.y, vp.z }, { vf.x, vf.y, vf.z },
						hasDest ? &destVec : nullptr);
				}
			}
			if(liveVehZone.active || nearJoeyGarage){
				for(const auto &rkv : gRemoteProxies){
					const auto &snap = rkv.second.lastSampled;
					if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u)
						continue;
					const float rad = snap.inVehicle ? 2.6f : 0.85f;
					const bool inLive = liveVehZone.active &&
						IsPointInCoopObstructionZone(snap.rootPos, rad, liveVehZone);
					const bool inJoey = nearJoeyGarage &&
						IsPointInCoopObstructionZone(snap.rootPos, rad, joeyZone);
					if(!inLive && !inJoey)
						continue;
					const uint32_t lastSent = gLastLeadYieldSentMsByPid[rkv.first];
					if(lastSent != 0u && nowMs >= lastSent && (nowMs - lastSent) < 1500u)
						continue;
					gLastLeadYieldSentMsByPid[rkv.first] = nowMs;
					CoopObjectiveTriggerEvent yev{};
					yev.kind = CoopObjectiveTriggerKind::CutsceneVehicleYield;
					yev.auxByte = static_cast<uint8_t>(rkv.first + 1u);
					yev.pos = { lp.x, lp.y, lp.z };
					gClient->SendCoopObjectiveTrigger(yev);
				}
			}
		}else if(!scriptedCamNow && gPrevLeadScriptedCamActive){
			gLastLeadYieldSentMsByPid.clear();
			CoopScriptedCameraState cs{};
			cs.active = false;
			gClient->SendCoopScriptedCamera(cs);
			// Force immediate post-widescreen garage-trap check on this frame.
			gLastLeadGarageTrapCheckMs = 0u;
		}
		gPrevLeadScriptedCamActive = scriptedCamNow;

		// 3a3. Continuous sealed-garage trap rescue (covers Joey's garage interior across ALL
		//      Joey missions like Dead Skunk in the Trunk & Cipriani's Chauffeur, plus any closed
		//      non-hideout CGarage — both on foot and seated in a vehicle!).
		if(!cutNow && !CCutsceneMgr::IsCutsceneProcessing() &&
		   localPed != nil && !gRemoteProxies.empty() &&
		   (gLastLeadGarageTrapCheckMs == 0u || nowMs - gLastLeadGarageTrapCheckMs >= 500u)){
			gLastLeadGarageTrapCheckMs = nowMs;
			const CVector lp = localPed->GetPosition();
			const bool leadInJoey = IsPointInsideJoeyGarageInterior({ lp.x, lp.y, lp.z }, 0.5f);
			const uint32 numGar = std::min<uint32>(CGarages::NumGarages, NUM_GARAGES);
			for(const auto &rkv : gRemoteProxies){
				const auto &snap = rkv.second.lastSampled;
				if((snap.postureFlags & VR_POSTURE_ALIVE) == 0u)
					continue;
				bool trappedInGarage = false;
				if(!leadInJoey && IsPointInsideJoeyGarageInterior(snap.rootPos, snap.inVehicle ? 1.5f : 0.5f)){
					trappedInGarage = true;
				}
				if(!trappedInGarage){
					for(uint32 gi = 0u; gi < numGar; ++gi){
						const CGarage &g = CGarages::aGarages[gi];
						if(IsHideoutGarageType(g.m_eGarageType))
							continue;
						if(g.m_eGarageState == GS_OPENED || g.m_eGarageState == GS_OPENING)
							continue;
						const float minX = std::min(g.m_fX1, g.m_fX2);
						const float maxX = std::max(g.m_fX1, g.m_fX2);
						const float minY = std::min(g.m_fY1, g.m_fY2);
						const float maxY = std::max(g.m_fY1, g.m_fY2);
						const float minZ = std::min(g.m_fZ1, g.m_fZ2) - 1.0f;
						const float maxZ = std::max(g.m_fZ1, g.m_fZ2) + 2.5f;
						const bool remoteInside =
							(snap.rootPos.x >= minX && snap.rootPos.x <= maxX &&
							 snap.rootPos.y >= minY && snap.rootPos.y <= maxY &&
							 snap.rootPos.z >= minZ && snap.rootPos.z <= maxZ);
						const bool leadInside =
							(lp.x >= minX && lp.x <= maxX &&
							 lp.y >= minY && lp.y <= maxY &&
							 lp.z >= minZ && lp.z <= maxZ);
						if(remoteInside && !leadInside){
							trappedInGarage = true;
							break;
						}
					}
				}
				if(trappedInGarage){
					const uint32_t lastSent = gLastLeadGarageRescueSentMsByPid[rkv.first];
					if(lastSent != 0u && nowMs >= lastSent && (nowMs - lastSent) < 2000u)
						continue;
					gLastLeadGarageRescueSentMsByPid[rkv.first] = nowMs;
					CoopObjectiveTriggerEvent wev{};
					wev.kind = CoopObjectiveTriggerKind::CrewWarpToCoord;
					wev.auxByte = static_cast<uint8_t>(rkv.first + 1u);
					wev.pos = { lp.x, lp.y, lp.z };
					gClient->SendCoopObjectiveTrigger(wev);
				}
			}
		}

		// 3b. Mission State & Special Character Model Sync (500 ms or immediate transition/special model change)
		std::array<std::string, 4> curSpecialNames{};
		bool specialChanged = false;
		for(int s = 0; s < 4; ++s){
			const int32 mid = MI_SPECIAL01 + s;
			if(CStreaming::HasModelLoaded(mid)){
				if(CBaseModelInfo *mi = CModelInfo::GetModelInfo(mid)){
					if(mi->GetRwObject() != nil && mi->GetModelName() != nil && mi->GetModelName()[0] != '\0')
						curSpecialNames[static_cast<size_t>(s)] = std::string(mi->GetModelName(), strnlen(mi->GetModelName(), 15));
				}
			}
			if(curSpecialNames[static_cast<size_t>(s)] != gLastLeadSpecialNames[static_cast<size_t>(s)])
				specialChanged = true;
		}
		bool leadPrisonNow = gPrevLeadPrisonOutfit;
		bool leadPlayerModelReady = false;
		if(CBaseModelInfo *pmi = CModelInfo::GetModelInfo(kClaudeModelId)){
			// Wait until MI_PLAYER finishes loading after main.scm Undress()/RequestSpecialModel()
			// — calling SetModelIndex while pmi->GetRwObject() == nil crashes in CEntity::GetClump()!
			if(CStreaming::HasModelLoaded(kClaudeModelId) && pmi->GetRwObject() != nil){
				leadPlayerModelReady = true;
				leadPrisonNow = (pmi->GetModelName() != nil &&
				                 CGeneral::faststricmp(pmi->GetModelName(), "playerp") == 0);
			}
		}
		// When main.scm finishes swapping Lead's MI_PLAYER between "playerp" (prison jumpsuit) and
		// "player" (leather jacket), immediately re-dress any Claude remote player proxies on Lead too!
		if(leadPlayerModelReady && leadPrisonNow != gPrevLeadPrisonOutfit){
			ScopedReplicaGuard guard;
			for(auto &kv : gRemoteProxies){
				if(CPed *pp = ResolveAvatarProxyPed(kv.second)){
					if(pp->GetModelIndex() == kClaudeModelId){
						pp->DeleteRwObject();
						CWorld::Remove(pp);
						pp->m_modelIndex = -1;
						pp->SetModelIndex(kClaudeModelId);
						if(!leadPrisonNow && SafeGetClump(pp) != nil){
							RpClumpForAllAtomics(
								SafeGetClump(pp),
								CClumpModelInfo::SetAtomicRendererCB,
								(void *)CVisibilityPlugins::RenderPlayerCB);
						}
						CWorld::Add(pp);
					}
				}
			}
		}

		// Capture active SWAP_NEAREST_BUILDING_MODEL & hidden-entity entries (e.g. Luigi's Club
		// back alley door luigiclubout <-> luigiclubin, Callahan Bridge repaired/broken, etc.)
		std::vector<CoopBuildingSwapEntry> curSwaps;
		std::vector<CoopHiddenEntityEntry> curHidden;
		uint32_t swapHash = 2166136261u;
		auto mixHash = [&](uint32_t v) {
			swapHash ^= v;
			swapHash *= 16777619u;
		};
		for(int32 si = 0; si < MAX_NUM_BUILDING_SWAPS; ++si){
			const tBuildingSwap &bs = CTheScripts::BuildingSwapArray[si];
			if(bs.m_pBuilding == nil)
				continue;
			const CVector bp = bs.m_pBuilding->GetPosition();
			CoopBuildingSwapEntry e{};
			e.pos = { bp.x, bp.y, bp.z };
			e.oldModelId = static_cast<uint16_t>(std::max<int32>(0, bs.m_nOldModel));
			e.newModelId = static_cast<uint16_t>(std::max<int32>(0, bs.m_nNewModel));
			curSwaps.push_back(e);
			mixHash(static_cast<uint32_t>(e.oldModelId) | (static_cast<uint32_t>(e.newModelId) << 16u));
			mixHash(static_cast<uint32_t>(std::lround(bp.x)));
			mixHash(static_cast<uint32_t>(std::lround(bp.y)));
		}
		for(int32 hi = 0; hi < MAX_NUM_INVISIBILITY_SETTINGS; ++hi){
			CEntity *he = CTheScripts::InvisibilitySettingArray[hi];
			if(he == nil)
				continue;
			const CVector hp = he->GetPosition();
			CoopHiddenEntityEntry e{};
			e.pos = { hp.x, hp.y, hp.z };
			e.modelId = static_cast<uint16_t>(std::max<int32>(0, he->GetModelIndex()));
			curHidden.push_back(e);
			mixHash(static_cast<uint32_t>(e.modelId) ^ 0xA5A5u);
			mixHash(static_cast<uint32_t>(std::lround(hp.x)));
			mixHash(static_cast<uint32_t>(std::lround(hp.y)));
		}

		// Capture active MISSION_OBJECT props (Callahan Bridge debris, roadblocks, mission props)
		// excluding pickups and active CCutsceneObject actors so non-lead peers see all mission debris!
		std::vector<CoopMissionObjectEntry> curMissionObjs;
		uint32_t missionObjHash = 2166136261u;
		auto mixObjHash = [&](uint32_t v) {
			missionObjHash ^= v;
			missionObjHash *= 16777619u;
		};
		if(CObjectPool *oPool = CPools::GetObjectPool()){
			std::unordered_set<const CObject *> cutObjPtrs;
			const int32 nCut = CCutsceneMgr::GetNumCutsceneObjects();
			for(int32 ci = 0; ci < nCut; ++ci){
				if(CCutsceneObject *co = CCutsceneMgr::GetCutsceneObject(ci))
					cutObjPtrs.insert(co);
			}
			const CVector refPos = (cutNow || CGame::playingIntro)
				? TheCamera.GetPosition()
				: (localPed != nil ? localPed->GetPosition() : TheCamera.GetPosition());
			struct CandObj { float d2; CoopMissionObjectEntry entry; };
			std::vector<CandObj> cands;
			const int32 oSize = oPool->GetSize();
			for(int32 oi = 0; oi < oSize; ++oi){
				CObject *obj = oPool->GetSlot(oi);
				if(obj == nil || obj->ObjectCreatedBy != MISSION_OBJECT || obj->bIsPickup)
					continue;
				if(cutObjPtrs.count(obj))
					continue;
				const int32 mid = obj->GetModelIndex();
				if(mid <= 0 || CModelInfo::GetModelInfo(mid) == nil)
					continue;
				const CVector op = obj->GetPosition();
				const float dx = op.x - refPos.x;
				const float dy = op.y - refPos.y;
				const float d2 = dx * dx + dy * dy;
				if(d2 > 360.0f * 360.0f)
					continue;
				CoopMissionObjectEntry me{};
				me.modelId = static_cast<uint16_t>(mid);
				me.pos = { op.x, op.y, op.z };
				me.rot = MatrixToQuat(obj->GetMatrix());
				me.flags = obj->bIsVisible ? 1u : 0u;
				cands.push_back({ d2, me });
			}
			// Also replicate active scripted mission pickups (Evidence Dash, A Drop in the Ocean,
			// mission weapons/packages) tagged with flags bit 1 so non-lead players see & collect them!
			// Read pk.m_vecPos when pk.m_pObject is streamed out (>100m from Lead) so pickups never
			// blink out for a non-lead player who is standing right next to them!
			if(onMissionNow){
				for(int32 pi = 0; pi < NUMPICKUPS; ++pi){
					const CPickup &pk = CPickups::aPickUps[pi];
					if(pk.m_bRemoved || pk.m_eType == PICKUP_NONE)
						continue;
					if(pk.m_eType != PICKUP_ONCE && pk.m_eType != PICKUP_ONCE_TIMEOUT)
						continue;
					const int32 mid = pk.m_eModelIndex;
					if(mid <= 0 || mid == MI_COLLECTABLE1 || mid == MI_PICKUP_BRIBE ||
					   mid == MI_PICKUP_HEALTH || mid == MI_PICKUP_BODYARMOUR)
						continue;
					const CVector op = (pk.m_pObject != nil) ? pk.m_pObject->GetPosition() : pk.m_vecPos;
					if(op.x == 0.0f && op.y == 0.0f && op.z == 0.0f)
						continue;
					const float dx = op.x - refPos.x;
					const float dy = op.y - refPos.y;
					const float d2 = dx * dx + dy * dy;
					if(d2 > 600.0f * 600.0f)
						continue;
					CoopMissionObjectEntry me{};
					me.modelId = static_cast<uint16_t>(mid);
					me.pos = { op.x, op.y, op.z };
					me.rot = { 0.0f, 0.0f, 0.0f, 1.0f };
					me.flags = 3u; // bit 0 = visible | bit 1 = collectible mission pickup
					cands.push_back({ d2, me });
				}
			}
			std::sort(cands.begin(), cands.end(), [](const CandObj &a, const CandObj &b) {
				if(a.entry.modelId != b.entry.modelId) return a.entry.modelId < b.entry.modelId;
				return a.d2 < b.d2;
			});
			const size_t keepN = std::min(cands.size(), CoopMissionStateSnapshot::kMaxMissionObjects);
			curMissionObjs.reserve(keepN);
			for(size_t ci = 0; ci < keepN; ++ci){
				const auto &me = cands[ci].entry;
				curMissionObjs.push_back(me);
				mixObjHash(static_cast<uint32_t>(me.modelId) | (static_cast<uint32_t>(me.flags) << 16u));
				mixObjHash(static_cast<uint32_t>(std::lround(me.pos.x * 4.0f)));
				mixObjHash(static_cast<uint32_t>(std::lround(me.pos.y * 4.0f)));
				mixObjHash(static_cast<uint32_t>(std::lround(me.pos.z * 4.0f)));
				mixObjHash(static_cast<uint32_t>(std::lround(me.rot.z * 100.0f)));
				mixObjHash(static_cast<uint32_t>(std::lround(me.rot.w * 100.0f)));
			}
		}

		// Capture active cutscene & main.scm mission subtitle, big mission title, pager, and onscreen timer/counter!
		// During cutscenes, CCutsceneMgr::Update() writes subtitles directly into CHud::m_Message
		// (bypassing CMessages::BriefMessages[0]). Outside cutscenes, read CMessages::BriefMessages[0]
		// while ignoring synthetic multiplayer ShowModeHudBanner pointers.
		std::string curSubtitle;
		if(cutNow){
			if(CHud::m_Message[0] != 0)
				curSubtitle = WideToSubtitleAsciiPreserveColors(CHud::m_Message, 240u);
			if(curSubtitle.empty() && CMessages::BriefMessages[0].m_pText != nil &&
			   !IsNetSyntheticSubtitlePtr(CMessages::BriefMessages[0].m_pText)){
				wchar fmtBuf[256]{};
				CMessages::InsertNumberInString(
					CMessages::BriefMessages[0].m_pText,
					CMessages::BriefMessages[0].m_nNumber[0],
					CMessages::BriefMessages[0].m_nNumber[1],
					CMessages::BriefMessages[0].m_nNumber[2],
					CMessages::BriefMessages[0].m_nNumber[3],
					CMessages::BriefMessages[0].m_nNumber[4],
					CMessages::BriefMessages[0].m_nNumber[5],
					fmtBuf);
				CMessages::InsertStringInString(fmtBuf, CMessages::BriefMessages[0].m_pString);
				curSubtitle = WideToSubtitleAsciiPreserveColors(fmtBuf, 240u);
			}
		}else if(CMessages::BriefMessages[0].m_pText != nil &&
		         !IsNetSyntheticSubtitlePtr(CMessages::BriefMessages[0].m_pText)){
			wchar fmtBuf[256]{};
			CMessages::InsertNumberInString(
				CMessages::BriefMessages[0].m_pText,
				CMessages::BriefMessages[0].m_nNumber[0],
				CMessages::BriefMessages[0].m_nNumber[1],
				CMessages::BriefMessages[0].m_nNumber[2],
				CMessages::BriefMessages[0].m_nNumber[3],
				CMessages::BriefMessages[0].m_nNumber[4],
				CMessages::BriefMessages[0].m_nNumber[5],
				fmtBuf);
			CMessages::InsertStringInString(fmtBuf, CMessages::BriefMessages[0].m_pString);
			curSubtitle = WideToSubtitleAsciiPreserveColors(fmtBuf, 240u);
		}
		std::string curBigTitle;
		for(int bigSlot : { 1, 0 }){
			if(CMessages::BIGMessages[bigSlot].m_Stack[0].m_pText != nil){
				wchar fmtBuf[128]{};
				CMessages::InsertNumberInString(
					CMessages::BIGMessages[bigSlot].m_Stack[0].m_pText,
					CMessages::BIGMessages[bigSlot].m_Stack[0].m_nNumber[0],
					CMessages::BIGMessages[bigSlot].m_Stack[0].m_nNumber[1],
					CMessages::BIGMessages[bigSlot].m_Stack[0].m_nNumber[2],
					CMessages::BIGMessages[bigSlot].m_Stack[0].m_nNumber[3],
					CMessages::BIGMessages[bigSlot].m_Stack[0].m_nNumber[4],
					CMessages::BIGMessages[bigSlot].m_Stack[0].m_nNumber[5],
					fmtBuf);
				curBigTitle = WideToCleanAsciiCoop(fmtBuf, 48u);
				if(!curBigTitle.empty())
					break;
			}
		}
		const std::string effectiveTitle = !curBigTitle.empty() ? curBigTitle : gActiveCoopMeta.lastMissionName;
		// Only replicate genuine native GTA III CPager messages (never synthetic PushNetPager alerts!),
		// tagging each distinct message with a monotonic pagerSeq and broadcasting for 3.5 s so
		// peers display each pager strictly once and never loop if snapshots stall.
		const uint32_t curNativePagerSeq = QuestPagerInbox::Instance().LatestNativePagerSeq();
		if(curNativePagerSeq != gLastLeadNativePagerSeq){
			gLastLeadNativePagerSeq = curNativePagerSeq;
			gActiveLeadNativePagerText = QuestPagerInbox::Instance().LatestNativePagerText().substr(0, 192u);
			if(!gActiveLeadNativePagerText.empty()){
				++gLeadActivePagerSeq;
				if(gLeadActivePagerSeq == 0u)
					gLeadActivePagerSeq = 1u;
				gLeadPagerBroadcastUntilMs = nowMs + 3500u;
			}else{
				gLeadPagerBroadcastUntilMs = 0u;
			}
		}
		std::string curPagerText;
		uint16_t curPagerSeq = 0u;
		if(!gActiveLeadNativePagerText.empty() && gLeadPagerBroadcastUntilMs != 0u && nowMs <= gLeadPagerBroadcastUntilMs){
			curPagerText = gActiveLeadNativePagerText;
			curPagerSeq = gLeadActivePagerSeq;
		}
		const bool subtitleChanged = (curSubtitle != gLastLeadSyncedSubtitle);
		const bool bigTitleChanged = (curBigTitle != gLastLeadSyncedBigTitle);
		const bool pagerChanged = (curPagerText != gLastLeadSyncedPagerText || curPagerSeq != gLastLeadSyncedPagerSeq);

		bool timerActiveNow = false;
		uint32_t timerMsNow = 0u;
		uint16_t counterValNow = 0u;
		uint16_t counterMaxNow = 0u;
		std::string counterLabelNow;
		if(CUserDisplay::OnscnTimer.m_bProcessed && !CUserDisplay::OnscnTimer.m_bDisabled){
			const COnscreenTimerEntry &te = CUserDisplay::OnscnTimer.m_sEntries[0];
			if(te.m_bTimerProcessed && te.m_nTimerOffset != 0u &&
			   te.m_nTimerOffset + sizeof(int32) <= CTheScripts::MainScriptSize){
				const int32 rawTimer = *(const int32 *)&CTheScripts::ScriptSpace[te.m_nTimerOffset];
				if(rawTimer > 0){
					timerActiveNow = true;
					timerMsNow = static_cast<uint32_t>(rawTimer);
				}
			}
			if(te.m_bCounterProcessed && te.m_nCounterOffset != 0u &&
			   te.m_nCounterOffset + sizeof(int32) <= CTheScripts::MainScriptSize){
				const int32 rawCnt = *(const int32 *)&CTheScripts::ScriptSpace[te.m_nCounterOffset];
				counterValNow = static_cast<uint16_t>(std::clamp<int32>(rawCnt, 0, 65535));
				counterMaxNow = (te.m_nType == COUNTER_DISPLAY_BAR) ? 100u : 0u;
				if(te.m_aCounterText[0] != '\0'){
					if(const wchar *lbl = TheText.Get(te.m_aCounterText))
						counterLabelNow = WideToCleanAsciiCoop(lbl, 24u);
				}
				if(counterLabelNow.empty())
					counterLabelNow = "COUNTER";
			}
		}

		const bool leadIntroNow = CGame::playingIntro;
		if(onMissionNow != gPrevLeadOnMission || specialChanged || leadPrisonNow != gPrevLeadPrisonOutfit ||
		   leadIntroNow != gPrevLeadPlayingIntro || subtitleChanged || bigTitleChanged || pagerChanged ||
		   swapHash != gLastLeadBuildingSwapHash || missionObjHash != gLastLeadMissionObjectsHash ||
		   nowMs - gLastCoopMissionStateSyncMs >= 500u){
			if(onMissionNow && !gPrevLeadOnMission)
				++gCoopMissionSeq;
			gPrevLeadOnMission = onMissionNow;
			gPrevLeadPrisonOutfit = leadPrisonNow;
			gPrevLeadPlayingIntro = leadIntroNow;
			gLastLeadBuildingSwapHash = swapHash;
			gLastLeadMissionObjectsHash = missionObjHash;
			gLastLeadSpecialNames = curSpecialNames;
			gLastLeadSyncedSubtitle = curSubtitle;
			gLastLeadSyncedBigTitle = curBigTitle;
			gLastLeadSyncedPagerText = curPagerText;
			gLastLeadSyncedPagerSeq = curPagerSeq;
			gLastCoopMissionStateSyncMs = nowMs;

			CoopMissionStateSnapshot snap{};
			snap.phase = cutNow ? CoopMissionPhase::CutscenePlaying
				: (onMissionNow ? CoopMissionPhase::MissionActive : CoopMissionPhase::FreeRoamBetweenMissions);
			snap.missionSeq = gCoopMissionSeq;
			snap.missionTitle = effectiveTitle;
			snap.objectiveText = curSubtitle;
			snap.pagerText = curPagerText;
			snap.pagerSeq = curPagerSeq;
			snap.timerMs = timerMsNow;
			snap.timerActive = timerActiveNow;
			snap.counterValue = counterValNow;
			snap.counterMax = counterMaxNow;
			snap.counterLabel = counterLabelNow;
			snap.islandUnlockMask =
				(CStats::IndustrialPassed ? 1u : 0u) |
				(CStats::CommercialPassed ? 2u : 0u) |
				(CStats::SuburbanPassed ? 4u : 0u);
			snap.buildingSwapHash = swapHash;
			snap.sharedLivesRemaining = gClient->CurrentStoryCoopMissionState().sharedLivesRemaining;
			snap.sharedLivesMax = gClient->ServerManifest().coopSharedLives;
			snap.hiddenPackagesCollected = static_cast<uint16_t>(std::clamp<int32>(CWorld::Players[0].m_nCollectedPackages, 0, 100));
			snap.specialCharNames = curSpecialNames;
			snap.leadWearingPrisonOutfit = leadPrisonNow;
			snap.leadPlayingIntro = leadIntroNow;
			snap.buildingSwaps = std::move(curSwaps);
			snap.hiddenEntities = std::move(curHidden);
			snap.missionObjectsHash = missionObjHash;
			snap.missionObjects = std::move(curMissionObjs);
			gClient->SendCoopMissionState(snap);
		}

		// 3c. Mission Radar Blips + 3D World Markers Sync (250 ms)
		if(nowMs - gLastCoopMissionBlipSyncMs >= 250u && !gRemoteProxies.empty()){
			gLastCoopMissionBlipSyncMs = nowMs;
			CoopMissionBlipBatch batch{};
			batch.missionSeq = gCoopMissionSeq;
			// Collect mission-giver contact point positions so we hide both their radar icons AND
			// their 3D mission-start cylinders while a story mission is active (matching stock Lead radar!).
			std::vector<CVector> hiddenContactPositions;
			for(int32 i = 0; i < NUMRADARBLIPS && batch.blips.size() < CoopMissionBlipBatch::kMaxBlips; ++i){
				const sRadarTrace &tr = CRadar::ms_RadarTrace[i];
				if(!tr.m_bInUse || tr.m_eBlipDisplay == BLIP_DISPLAY_NEITHER)
					continue;
				if(tr.m_eBlipType == BLIP_CONTACT_POINT && onMissionNow){
					hiddenContactPositions.push_back(tr.m_vecPos);
					continue;
				}
				if(tr.m_eBlipType != BLIP_COORD && tr.m_eBlipType != BLIP_CONTACT_POINT &&
				   tr.m_eBlipType != BLIP_CAR && tr.m_eBlipType != BLIP_CHAR &&
				   tr.m_eBlipType != BLIP_OBJECT)
					continue;
				CoopMissionBlipEntry be{};
				be.blipIndex = static_cast<uint8_t>(i);
				be.colour = static_cast<uint8_t>(tr.m_nColor);
				be.sprite = static_cast<uint8_t>(tr.m_eRadarSprite);
				be.displayMode = static_cast<uint8_t>(tr.m_eBlipDisplay);
				be.bright = !tr.m_bDim;
				be.kind = (tr.m_eBlipType == BLIP_CAR || tr.m_eBlipType == BLIP_CHAR ||
				           tr.m_eBlipType == BLIP_OBJECT)
					? CoopBlipKind::Entity
					: (tr.m_eBlipType == BLIP_CONTACT_POINT ? CoopBlipKind::MissionCorona : CoopBlipKind::Coord);
				CVector bp = tr.m_vecPos;
				if(tr.m_eBlipType == BLIP_CAR){
					if(CVehicle *v = CPools::GetVehiclePool()->GetAt(tr.m_nEntityHandle))
						bp = v->GetPosition();
				}else if(tr.m_eBlipType == BLIP_CHAR){
					if(CPed *p = CPools::GetPedPool()->GetAt(tr.m_nEntityHandle))
						bp = p->GetPosition();
				}else if(tr.m_eBlipType == BLIP_OBJECT){
					if(CObject *o = CPools::GetObjectPool()->GetAt(tr.m_nEntityHandle))
						bp = o->GetPosition();
				}
				be.pos = { bp.x, bp.y, bp.z };
				batch.blips.push_back(be);
			}
			// Sync active ringing payphones (CPhoneInfo) to non-lead radar & 3D markers!
			const int32 scriptPhonesCount = std::clamp<int32>(gPhoneInfo.m_nScriptPhonesMax, 0, NUMPHONES);
			for(int32 pid = 0; pid < scriptPhonesCount && batch.blips.size() < CoopMissionBlipBatch::kMaxBlips; ++pid){
				const CPhone &ph = gPhoneInfo.m_aPhones[pid];
				if(ph.m_pEntity == nil)
					continue;
				if(ph.m_nState >= PHONE_STATE_ONETIME_MESSAGE_SET && ph.m_nState < PHONE_STATE_MESSAGE_REMOVED){
					const CVector pp = ph.m_pEntity->GetPosition();
					bool alreadyBlipped = false;
					for(const auto &eb : batch.blips){
						const float dx = eb.pos.x - pp.x, dy = eb.pos.y - pp.y;
						if(dx * dx + dy * dy <= 9.0f){ alreadyBlipped = true; break; }
					}
					if(!alreadyBlipped){
						CoopMissionBlipEntry pbe{};
						pbe.blipIndex = static_cast<uint8_t>(200 + (pid & 31));
						pbe.kind = CoopBlipKind::MissionCorona;
						pbe.pos = { pp.x, pp.y, pp.z };
						pbe.colour = 5u; // Light blue / cyan payphone blip
						pbe.sprite = RADAR_SPRITE_NONE;
						pbe.displayMode = BLIP_DISPLAY_BOTH;
						pbe.bright = true;
						batch.blips.push_back(pbe);
					}
				}
			}
			// Pack active HighlightImportantArea blue rings (both mission-start & active mission checkpoints)
			for(auto it = gLeadHighlightedAreas.begin(); it != gLeadHighlightedAreas.end(); ){
				if(nowMs >= it->seenAtMs && (nowMs - it->seenAtMs) > 400u){
					it = gLeadHighlightedAreas.erase(it);
					continue;
				}
				if(batch.markers.size() < CoopMissionBlipBatch::kMaxMarkers){
					CoopMissionMarkerEntry me{};
					me.pos = it->pos;
					me.radius = it->radius;
					me.kind = CoopWorldMarkerKind::ObjectiveBlue;
					batch.markers.push_back(me);
				}
				++it;
			}
			// Pack active script spheres (ADD_SPHERE — purple mission-start coronas like Luigi/Joey/Payphones),
			// suppressing contact-point mission-start cylinders while a mission is active!
			for(int32 si = 0; si < MAX_NUM_SCRIPT_SPHERES && batch.markers.size() < CoopMissionBlipBatch::kMaxMarkers; ++si){
				const script_sphere_struct &sp = CTheScripts::ScriptSphereArray[si];
				if(!sp.m_bInUse)
					continue;
				if(onMissionNow){
					bool isMissionGiverSphere = false;
					for(const CVector &cp : hiddenContactPositions){
						const float dx = sp.m_vecCenter.x - cp.x;
						const float dy = sp.m_vecCenter.y - cp.y;
						if(dx * dx + dy * dy <= 10.0f * 10.0f){
							isMissionGiverSphere = true;
							break;
						}
					}
					if(isMissionGiverSphere)
						continue;
				}
				CoopMissionMarkerEntry me{};
				me.pos = { sp.m_vecCenter.x, sp.m_vecCenter.y, sp.m_vecCenter.z };
				me.radius = std::clamp(sp.m_fRadius, 0.8f, 12.0f);
				me.kind = CoopWorldMarkerKind::MissionStartPurple;
				batch.markers.push_back(me);
			}
			gClient->SendCoopMissionBlips(batch);
		}

		// 3d. Shared Hideout Garages: open (or reopen if closing) hideout garage door when ANY remote teammate approaches!
		if(nowMs - gLastCoopGarageSyncMs >= 300u && !gRemoteProxies.empty()){
			gLastCoopGarageSyncMs = nowMs;
			const uint32 numGar = std::min<uint32>(CGarages::NumGarages, NUM_GARAGES);
			for(uint32 i = 0u; i < numGar; ++i){
				CGarage &g = CGarages::aGarages[i];
				const bool isHideout =
					(g.m_eGarageType == GARAGE_HIDEOUT_ONE) ||
					(g.m_eGarageType == GARAGE_HIDEOUT_TWO) ||
					(g.m_eGarageType == GARAGE_HIDEOUT_THREE);
				if(!isHideout || (g.m_eGarageState != GS_FULLYCLOSED && g.m_eGarageState != GS_CLOSING))
					continue;
				for(const auto &kv : gRemoteProxies){
					const Vec3 &rp = kv.second.lastSampled.rootPos;
					const float dx = rp.x - g.GetGarageCenterX();
					const float dy = rp.y - g.GetGarageCenterY();
					if(dx * dx + dy * dy <= 11.0f * 11.0f){
						g.m_eGarageState = GS_OPENING;
						break;
					}
				}
			}
			// Broadcast Import/Export & live Hideout stored car summary periodically
			CoopHideoutGarageSnapshot gsnap{};
			gsnap.importExportBitmask0 = CGarages::CarTypesCollected[0];
			gsnap.importExportBitmask1 = CGarages::CarTypesCollected[1];
			gsnap.craneBitmask = CGarages::CarTypesCollected[2];
			if(CVehiclePool *vPool = CPools::GetVehiclePool()){
				for(uint32 gi = 0u; gi < numGar; ++gi){
					CGarage &g = CGarages::aGarages[gi];
					uint8_t hIdx = 0xFFu;
					if(g.m_eGarageType == GARAGE_HIDEOUT_ONE) hIdx = 0u;
					else if(g.m_eGarageType == GARAGE_HIDEOUT_TWO) hIdx = 1u;
					else if(g.m_eGarageType == GARAGE_HIDEOUT_THREE) hIdx = 2u;
					if(hIdx == 0xFFu)
						continue;
					const float minX = std::min(g.m_fX1, g.m_fX2);
					const float maxX = std::max(g.m_fX1, g.m_fX2);
					const float minY = std::min(g.m_fY1, g.m_fY2);
					const float maxY = std::max(g.m_fY1, g.m_fY2);
					const float minZ = std::min(g.m_fZ1, g.m_fZ2);
					const float maxZ = std::max(g.m_fZ1, g.m_fZ2);
					uint8_t slotIdx = 0u;
					const int32 vSize = vPool->GetSize();
					for(int32 vi = 0; vi < vSize && gsnap.storedCars.size() < CoopHideoutGarageSnapshot::kMaxStoredCars; ++vi){
						CVehicle *v = vPool->GetSlot(vi);
						if(v == nil || !v->IsCar())
							continue;
						const CVector vp = v->GetPosition();
						if(vp.x < minX || vp.x > maxX || vp.y < minY || vp.y > maxY || vp.z < minZ || vp.z > maxZ)
							continue;
						// Ensure hideout-restored cars replicate live to all teammates!
						ClaimLocalVehicleIfEligible(v, true);
						CoopStoredCarEntry sc{};
						sc.hideoutIndex = hIdx;
						sc.slotIndex = slotIdx++;
						sc.modelId = static_cast<uint16_t>(v->GetModelIndex());
						sc.colour1 = v->m_currentColour1;
						sc.colour2 = v->m_currentColour2;
						sc.extra0 = static_cast<int8_t>(v->m_aExtras[0]);
						sc.extra1 = static_cast<int8_t>(v->m_aExtras[1]);
						sc.bombType = static_cast<uint8_t>(static_cast<CAutomobile *>(v)->m_bombType);
						sc.flags =
							(v->bBulletProof ? 1u : 0u) |
							(v->bFireProof ? 2u : 0u) |
							(v->bExplosionProof ? 4u : 0u) |
							(v->bCollisionProof ? 8u : 0u) |
							(v->bMeleeProof ? 16u : 0u);
						gsnap.storedCars.push_back(sc);
					}
				}
			}
			gClient->SendCoopHideoutGarageSync(gsnap);
		}

		// 3e. Drain non-lead objective triggers (mission pickups, crew profile sync)
		CoopObjectiveTriggerEvent trig{};
		while(gClient->PopCoopObjectiveTriggerEvent(trig)){
			if(trig.kind == CoopObjectiveTriggerKind::MissionPickupCollected){
				for(int32 i = 0; i < NUMPICKUPS; ++i){
					CPickup &pk = CPickups::aPickUps[i];
					if(pk.m_bRemoved || pk.m_eType == PICKUP_NONE) continue;
					if(trig.modelIndex != 0u && pk.m_eModelIndex != static_cast<int16>(trig.modelIndex))
						continue;
					const CVector op = (pk.m_pObject != nil) ? pk.m_pObject->GetPosition() : pk.m_vecPos;
					const float dx = op.x - trig.pos.x;
					const float dy = op.y - trig.pos.y;
					if(dx * dx + dy * dy <= 4.5f * 4.5f){
						if(pk.m_pObject != nil){
							CWorld::Remove(pk.m_pObject);
							delete pk.m_pObject;
							pk.m_pObject = nil;
						}
						pk.m_bRemoved = true;
						pk.m_nTimer = CTimer::GetTimeInMilliseconds() + 720000u;
						CPickups::AddToCollectedPickupsArray(i);
						if(pk.m_eType == PICKUP_ONCE || pk.m_eType == PICKUP_ONCE_TIMEOUT)
							pk.m_eType = PICKUP_NONE;
						// Force an immediate mission-state broadcast so non-lead sees removal right away.
						gLastCoopMissionStateSyncMs = 0u;
						if(trig.modelIndex == MI_COLLECTABLE1){
							CWorld::Players[0].m_nCollectedPackages++;
							CWorld::Players[0].m_nMoney += 1000;
							// Pay all OTHER non-lead crew members (skipping trig.senderPlayerId, who
							// was already credited locally by CPickup::Update() to prevent double-pay).
							const uint8_t localPid = gClient->LocalPlayerId();
							for(const auto &r : gClient->LastScoreboard()){
								if(r.playerId == localPid || r.playerId == trig.senderPlayerId)
									continue;
								CoopMoneyNotification mv{};
								mv.deltaOrAmount = 1000;
								mv.reason = CoopMoneyReason::HiddenPackage;
								mv.targetPlayerId = r.playerId;
								mv.label = "HIDDEN PACKAGE";
								gClient->SendCoopMoneyEvent(mv);
							}
							char pkgMsg[72];
							std::snprintf(pkgMsg, sizeof(pkgMsg), "HIDDEN PACKAGE FOUND BY P%u (+$1000)",
							              unsigned(trig.senderPlayerId));
							PushNetPager(pkgMsg);
							ShowModeHudBanner(pkgMsg, 2200u, SOUND_CLOCK_TICK);
						}
						break;
					}
				}
			}else if(trig.kind == CoopObjectiveTriggerKind::PlayerProfileSync){
				const std::string peerName = ResolveCrewMemberDisplayName(trig.senderPlayerId);
				if(!gRestoredCoopCrewPeers.count(trig.senderPlayerId)){
					gRestoredCoopCrewPeers.insert(trig.senderPlayerId);
					coopsave::CoopPlayerProfileEntry savedProf{};
					if(coopsave::FindCrewProfile(gActiveCoopMeta, peerName, savedProf) &&
					   savedProf.money != trig.money){
						CoopMoneyNotification rv{};
						rv.deltaOrAmount = savedProf.money;
						rv.reason = CoopMoneyReason::ProfileRestore;
						rv.targetPlayerId = trig.senderPlayerId;
						rv.label = "CREW PROFILE RESTORED";
						gClient->SendCoopMoneyEvent(rv);
						continue;
					}
				}
				coopsave::CoopPlayerProfileEntry pe{};
				pe.playerName = peerName;
				pe.money = trig.money;
				pe.health = trig.health;
				pe.armour = trig.armour;
				pe.avatarId = trig.avatarId;
				pe.weaponMask = trig.weaponMask;
				pe.weaponAmmo = trig.weaponAmmo;
				coopsave::UpsertCrewProfile(gActiveCoopMeta, pe);
			}else if(trig.kind == CoopObjectiveTriggerKind::MissionObjectDamaged){
				// Non-lead damaged/destroyed a replicated MISSION_OBJECT (e.g. Espresso-2-Go stall):
				// apply authoritative damage on Lead's live CObject!
				if(CObjectPool *oPool = CPools::GetObjectPool()){
					CObject *bestObj = nil;
					float bestD2 = 16.0f; // 4.0 m radius
					const int32 oSize = oPool->GetSize();
					for(int32 oi = 0; oi < oSize; ++oi){
						CObject *obj = oPool->GetSlot(oi);
						if(obj == nil || obj->ObjectCreatedBy != MISSION_OBJECT || obj->bIsPickup)
							continue;
						if(trig.modelIndex != 0u && static_cast<uint16_t>(obj->GetModelIndex()) != trig.modelIndex)
							continue;
						const CVector op = obj->GetPosition();
						const float dx = op.x - trig.pos.x, dy = op.y - trig.pos.y, dz = op.z - trig.pos.z;
						const float d2 = dx * dx + dy * dy + dz * dz;
						if(d2 < bestD2){ bestD2 = d2; bestObj = obj; }
					}
					if(bestObj != nil){
						bestObj->SetIsStatic(false);
						bestObj->AddToMovingList();
						bestObj->bHasBeenDamaged = true;
						bestObj->ObjectDamage(1000.0f);
					}
				}
			}else if(trig.kind == CoopObjectiveTriggerKind::MissionGarageEntered){
				// Non-lead drove a synced car into an Import/Export garage: notify Lead so crew knows!
				if(CVehicle *rv = FindSyncedVehicleByNetId(trig.entityNetId)){
					rv->SetPosition(CVector(trig.pos.x, trig.pos.y, trig.pos.z));
					PushNetPager("TEAMMATE DELIVERED GARAGE VEHICLE");
				}
			}
		}

		// 3f. Pump chunked Co-op save mirror sender (up to 4 chunks/tick = ~115 KB/s, ENet & Wi-Fi friendly)
		if(gCoopSaveTxActive){
			for(int burst = 0; burst < 4 && gCoopSaveTxNextChunk < gCoopSaveTxMeta.totalChunks; ++burst){
				const size_t off = static_cast<size_t>(gCoopSaveTxNextChunk) * kCoopSaveChunkBytes;
				const size_t len = std::min(kCoopSaveChunkBytes, gCoopSaveTxBytes.size() - off);
				CoopSaveChunkDataPacket ch{};
				ch.transferId = gCoopSaveTxMeta.transferId;
				ch.chunkIndex = gCoopSaveTxNextChunk;
				ch.bytes.assign(gCoopSaveTxBytes.begin() + off, gCoopSaveTxBytes.begin() + off + len);
				if(!gClient->SendCoopSaveChunkData(ch))
					break;
				++gCoopSaveTxNextChunk;
			}
			if(gCoopSaveTxNextChunk >= gCoopSaveTxMeta.totalChunks){
				gCoopSaveTxActive = false;
				gCoopSaveTxBytes.clear();
			}
		}
		CoopSaveChunkAckPacket ack{};
		while(gClient->PopCoopSaveChunkAckEvent(ack)){
			if(ack.verifiedOk){
				char amsg[64]{};
				std::snprintf(amsg, sizeof(amsg), "P%u SYNCED CO-OP SAVE MIRROR", unsigned(ack.playerId));
				PushNetPager(amsg);
			}
		}
	}else{
		// 4. Non-Lead Story Co-op client loop
		const CoopMissionStateSnapshot &ms = gClient->CurrentStoryCoopMissionState();

		// 4a0. In-session Story Co-op world reload triggered by Listen-Host (New Game or Load Save
		//      without shutting down the server or disconnecting peers).
		if(gClient->HasReceivedCoopMissionState()){
			if(!gHasInitializedCoopWorldReloadSeq){
				gHasInitializedCoopWorldReloadSeq = true;
				gLastAppliedCoopWorldReloadSeq = ms.worldReloadSeq;
			}else if(ms.worldReloadSeq != gLastAppliedCoopWorldReloadSeq){
				gLastAppliedCoopWorldReloadSeq = ms.worldReloadSeq;
				gPendingCutsceneSeekMs = 0u;
				gHasLastCutsceneStreamCamPos = false;
				ReleaseCutsceneSavedVehiclePin(gPreCutsceneSavedState);
				gPreCutsceneSavedState = {};
				ReleaseCutsceneSavedVehiclePin(gPendingLeadPromotionRegroup.cutsceneSavedState);
				gPendingLeadPromotionRegroup = {};
				gPendingCoopPassengerFollow = {};
				gLastCutsceneEndMissionSeq = 0u;
				RestoreHiddenCutsceneStaticDoors();
				ClearSyncedCoopMissionBlips();
				ClearSyncedCoopMissionObjects();
				if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
					CCutsceneMgr::FinishCutscene();
				if(CCutsceneMgr::HasLoaded() || CCutsceneMgr::ms_cutsceneLoadStatus != 0u)
					CCutsceneMgr::DeleteCutsceneData();
				if(gLocalApplyingScriptedCam){
					gLocalApplyingScriptedCam = false;
					TheCamera.SetWideScreenOff();
					TheCamera.RestoreWithJumpCut();
					if(CPad::GetPad(0) != nil)
						CPad::GetPad(0)->SetEnablePlayerControls(PLAYERCONTROL_CUTSCENE);
				}
				if(IsLocalPlayerPassenger()){
					CVehicle *pv = nil;
					uint8_t ps = 7u;
					GetLocalPassengerVehicleAndSeat(&pv, &ps);
					FinalizePassengerExitNow(pv, gClient->LocalVehicleId(), ps);
				}
				if(localPed != nil && localPed->bInVehicle)
					DetachLocalPlayerFromVehicle(localPed);
				CTheScripts::UndoBuildingSwaps();
				CTheScripts::UndoEntityInvisibilitySettings();
				gLastAppliedBuildingSwapHash = 0u;
				gLastAppliedMissionObjectsHash = 0u;
				gAppliedCoopSpecialNames = {};
				gLocalCoopDowned = false;
				gLocalCoopSpectating = false;
				gPrevLocalCoopLifeState = CoopPlayerLifeState::Alive;
				gHandledCoopTeamWipe = false;
				gReportedLocalBustedInMission = false;

				// Purge stale world entities from the previous save while keeping active remote player avatars.
				DestroyAllWorldEntities();
				{
					ScopedReplicaGuard guard;
					if(CPedPool *pPool = CPools::GetPedPool()){
						for(int32 i = pPool->GetSize() - 1; i >= 0; --i){
							CPed *p = pPool->GetSlot(i);
							if(p == nil || p->IsPlayer()) continue;
							bool isRemotePlayer = false;
							for(auto &rkv : gRemoteProxies){
								if(ResolveAvatarProxyPed(rkv.second) == p){
									isRemotePlayer = true;
									break;
								}
							}
							if(isRemotePlayer) continue;
							CWorld::Remove(p);
							delete p;
						}
					}
					if(CVehiclePool *vPool = CPools::GetVehiclePool()){
						for(int32 i = vPool->GetSize() - 1; i >= 0; --i){
							CVehicle *v = vPool->GetSlot(i);
							if(v == nil || v->IsTrain()) continue;
							CWorld::Remove(v);
							delete v;
						}
					}
				}

				if(localPed != nil){
					localPed->m_fHealth = 100.0f;
					if(localPed->m_pWanted != nil)
						localPed->m_pWanted->SetWantedLevel(0);
					if(ms.worldReloadIsNewGame){
						localPed->ClearWeapons();
						localPed->m_fArmour = 0.0f;
						CWorld::Players[0].m_nMoney = 0;
					}
				}
				if(ms.worldReloadIsNewGame){
					gNonLeadIntroTrafficSuppressed = true;
					QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
					gPrevAppliedPrisonOutfit = false;
				}
				gCoopReloadOldLeadPos = {};
				const uint8_t leadId = gClient->ScriptLeadPlayerId();
				if(auto lIt = gRemoteProxies.find(leadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u)
					gCoopReloadOldLeadPos = lIt->second.lastSampled.rootPos;
				gPendingCoopReloadRegroup = true;
				gPendingCoopReloadIsNewGame = ms.worldReloadIsNewGame;
				gPendingCoopReloadRegroupSinceMs = nowMs;
				ShowModeHudBanner(ms.worldReloadIsNewGame
				                      ? "HOST STARTED A NEW CO-OP GAME!"
				                      : "HOST LOADED A CO-OP SAVE - REGROUPING...",
				                  2600u, SOUND_CLOCK_TICK);
			}
		}

		// Complete deferred post-reload regroup once Lead's new world position arrives (and not in intro/cutscene).
		if(gPendingCoopReloadRegroup && !CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing()){
			if(!gPendingCoopReloadIsNewGame || !ms.leadPlayingIntro){
				const uint8_t leadId = gClient->ScriptLeadPlayerId();
				if(auto lIt = gRemoteProxies.find(leadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u){
					const Vec3 &lp = lIt->second.lastSampled.rootPos;
					const float dx = lp.x - gCoopReloadOldLeadPos.x;
					const float dy = lp.y - gCoopReloadOldLeadPos.y;
					const float dz = lp.z - gCoopReloadOldLeadPos.z;
					const bool movedToNewWorld = (dx * dx + dy * dy + dz * dz) > (2.0f * 2.0f);
					const bool waitedEnough = (nowMs >= gPendingCoopReloadRegroupSinceMs &&
					                           (nowMs - gPendingCoopReloadRegroupSinceMs) >= 650u);
					if((std::fabs(lp.x) > 0.1f || std::fabs(lp.y) > 0.1f) && (movedToNewWorld || waitedEnough)){
						SpawnLocalPlayerNearCoopLead(localPid, lp, lIt->second.lastSampled.bodyYawRad);
						gPendingCoopReloadRegroup = false;
						gPendingCoopReloadIsNewGame = false;
					}
				}
			}
		}

		// Complete deferred Script Lead promotion/failover regroup (250 m retention + road vehicle teleport).
		if(gPendingLeadPromotionRegroup.active && !gPendingCoopReloadRegroup &&
		   !CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing()){
			const uint8_t newLeadId = gPendingLeadPromotionRegroup.newLeadPlayerId;
			if(auto lIt = gRemoteProxies.find(newLeadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u){
				const Vec3 &lp = lIt->second.lastSampled.rootPos;
				if(std::fabs(lp.x) > 0.1f || std::fabs(lp.y) > 0.1f){
					CoopPreCutsceneSavedState *savedPtr = gPendingLeadPromotionRegroup.hadCutsceneSavedState
						? &gPendingLeadPromotionRegroup.cutsceneSavedState
						: nullptr;
					ExecuteStoryCoopProximityRegroup(
						CoopRegroupTriggerReason::ScriptLeadPromoted,
						lp, lIt->second.lastSampled.bodyYawRad,
						nullptr, savedPtr, nowMs);
					gPendingLeadPromotionRegroup = {};
				}
			}else if(nowMs >= gPendingLeadPromotionRegroup.sinceMs &&
			         (nowMs - gPendingLeadPromotionRegroup.sinceMs) >= 2500u){
				if(gPendingLeadPromotionRegroup.hadCutsceneSavedState)
					RestoreSavedCutscenePositionOnly(localPed, gPendingLeadPromotionRegroup.cutsceneSavedState, nowMs);
				gPendingLeadPromotionRegroup = {};
			}
		}

		// Detect cutscene-less mission starts (e.g. payphone missions) so teammates >250 m away
		// still regroup (with their road vehicle if possible) while close-by crew stay untouched.
		if(gClient->HasReceivedCoopMissionState()){
			if(!gHasInitializedNonLeadMissionSeq){
				gHasInitializedNonLeadMissionSeq = true;
				gLastNonLeadMissionSeq = ms.missionSeq;
			}else if(ms.missionSeq != gLastNonLeadMissionSeq){
				gLastNonLeadMissionSeq = ms.missionSeq;
				if(ms.phase == CoopMissionPhase::MissionActive &&
				   ms.missionSeq != gLastCutsceneEndMissionSeq &&
				   !gPendingCoopReloadRegroup && !ms.leadPlayingIntro &&
				   !CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing() &&
				   !gLocalCoopDowned && !gLocalCoopSpectating){
					const uint8_t leadId = gClient->ScriptLeadPlayerId();
					if(auto lIt = gRemoteProxies.find(leadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u){
						const Vec3 &lp = lIt->second.lastSampled.rootPos;
						if(std::fabs(lp.x) > 0.1f || std::fabs(lp.y) > 0.1f){
							ExecuteStoryCoopProximityRegroup(
								CoopRegroupTriggerReason::MissionStartNoCutscene,
								lp, lIt->second.lastSampled.bodyYawRad,
								nullptr, nullptr, nowMs);
						}
					}
				}
			}
		}

				// Pump passenger follow/re-seat after driver vehicle teleport or cutscene restoration.
		StepPendingCoopPassengerFollow(localPed, localPid, nowMs);

		// Safety watchdog: if a replicated cutscene finishes locally (e.g., via SkipVote or timer)
		// without EndAndRegroup arriving shortly after, restore saved pre-cutscene state cleanly.
		if(gPreCutsceneSavedState.valid && !CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing()){
			if(gCutsceneEndedWithoutRegroupSinceMs == 0u){
				gCutsceneEndedWithoutRegroupSinceMs = nowMs;
			}else if(nowMs >= gCutsceneEndedWithoutRegroupSinceMs &&
			         (nowMs - gCutsceneEndedWithoutRegroupSinceMs) >= 450u){
				gCutsceneEndedWithoutRegroupSinceMs = 0u;
				const uint8_t leadId = gClient->ScriptLeadPlayerId();
				Vec3 anchorPos = gPreCutsceneSavedState.pedPos;
				float anchorYaw = gPreCutsceneSavedState.pedYawRad;
				if(auto lIt = gRemoteProxies.find(leadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u){
					const Vec3 &lp = lIt->second.lastSampled.rootPos;
					if(std::fabs(lp.x) > 0.1f || std::fabs(lp.y) > 0.1f){
						anchorPos = lp;
						anchorYaw = lIt->second.lastSampled.bodyYawRad;
					}
				}
				ExecuteStoryCoopProximityRegroup(
					CoopRegroupTriggerReason::CutsceneEnd,
					anchorPos, anchorYaw,
					nullptr, &gPreCutsceneSavedState, nowMs);
			}
		}else{
			gCutsceneEndedWithoutRegroupSinceMs = 0u;
		}

		// Continuous non-lead sealed-garage self-rescue: never allow a non-lead player to stay
		// sealed inside Joey's garage interior or any closed non-hideout CGarage during gameplay.
		if(localPed != nil && !CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing() &&
		   !gLocalApplyingScriptedCam && !gLocalCoopDowned && !gLocalCoopSpectating &&
		   !gPendingCoopReloadRegroup && !gPreCutsceneSavedState.valid){
			const CVector myPos = localPed->GetPosition();
			const float rad = localPed->bInVehicle ? 1.2f : 0.5f;
			const bool inJoeyInt = IsPointInsideJoeyGarageInterior({ myPos.x, myPos.y, myPos.z }, rad);
			const bool inClosedNonHideout = !inJoeyInt && IsPointInsideAnyClosedGarage(myPos, 0.5f, false);
			bool trappedNow = false;
			const uint8_t leadId = gClient->ScriptLeadPlayerId();
			Vec3 rescueTarget{ 1197.8f, -879.1f, 14.5f };
			float rescueYaw = localPed->m_fRotationCur;
			bool haveLeadOutside = false;
			if(auto lIt = gRemoteProxies.find(leadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u){
				const Vec3 &lp = lIt->second.lastSampled.rootPos;
				if(std::fabs(lp.x) > 0.1f || std::fabs(lp.y) > 0.1f){
					const bool leadInJoey = IsPointInsideJoeyGarageInterior(lp, 0.5f);
					const bool leadInClosed = IsPointInsideAnyClosedGarage(CVector(lp.x, lp.y, lp.z), 0.5f, false);
					if((inJoeyInt && !leadInJoey) || (inClosedNonHideout && !leadInClosed)){
						haveLeadOutside = true;
						rescueTarget = lp;
						rescueYaw = lIt->second.lastSampled.bodyYawRad;
					}
				}
			}
			// Joey's garage interior is ALWAYS off-limits to non-lead outside cutscenes; other
			// closed non-hideout garages rescue whenever Lead is outside them.
			if(inJoeyInt || (inClosedNonHideout && haveLeadOutside))
				trappedNow = true;
			if(trappedNow){
				if(gNonLeadInsideSealedGarageSinceMs == 0u){
					gNonLeadInsideSealedGarageSinceMs = nowMs;
				}else if(nowMs >= gNonLeadInsideSealedGarageSinceMs &&
				         (nowMs - gNonLeadInsideSealedGarageSinceMs) >= 450u &&
				         (gLastNonLeadGarageSelfRescueMs == 0u || nowMs - gLastNonLeadGarageSelfRescueMs >= 2000u)){
					gNonLeadInsideSealedGarageSinceMs = 0u;
					gLastNonLeadGarageSelfRescueMs = nowMs;
					const CoopObstructionZone joeyZone = MakeJoeyGarageInteriorZone();
					ExecuteStoryCoopProximityRegroup(
						CoopRegroupTriggerReason::GarageTrapForced,
						rescueTarget, rescueYaw,
						inJoeyInt ? &joeyZone : nullptr,
						nullptr, nowMs);
				}
			}else{
				gNonLeadInsideSealedGarageSinceMs = 0u;
			}
		}else{
			gNonLeadInsideSealedGarageSinceMs = 0u;
		}

		// 4a. Sync story island unlocks, building swaps / hidden doors (Luigi's Club, Callahan Bridge),
		//     MI_SPECIAL01..04 story character models, and Claude's prison jumpsuit vs leather jacket!
		CStats::IndustrialPassed = (ms.islandUnlockMask & 1u) ? 1 : 0;
		CStats::CommercialPassed = (ms.islandUnlockMask & 2u) ? 1 : 0;
		CStats::SuburbanPassed = (ms.islandUnlockMask & 4u) ? 1 : 0;
		if(ms.buildingSwapHash != 0u && ms.buildingSwapHash != gLastAppliedBuildingSwapHash){
			gLastAppliedBuildingSwapHash = ms.buildingSwapHash;
			CTheScripts::UndoBuildingSwaps();
			CTheScripts::UndoEntityInvisibilitySettings();
			if(CBuildingPool *bPool = CPools::GetBuildingPool()){
				const int32 bSize = bPool->GetSize();
				for(const auto &bs : ms.buildingSwaps){
					CBuilding *best = nil;
					float bestD2 = 6.0f * 6.0f;
					for(int32 bi = 0; bi < bSize; ++bi){
						CBuilding *b = bPool->GetSlot(bi);
						if(b == nil || b->GetModelIndex() != static_cast<int32>(bs.oldModelId))
							continue;
						const CVector bp = b->GetPosition();
						const float dx = bp.x - bs.pos.x;
						const float dy = bp.y - bs.pos.y;
						const float dz = bp.z - bs.pos.z;
						const float d2 = dx * dx + dy * dy + dz * dz;
						if(d2 < bestD2){
							bestD2 = d2;
							best = b;
						}
					}
					if(best != nil && CModelInfo::GetModelInfo(bs.newModelId) != nil){
						if(!CStreaming::HasModelLoaded(bs.newModelId)){
							CStreaming::RequestModel(bs.newModelId, STREAMFLAGS_DEPENDENCY);
							CStreaming::LoadAllRequestedModels(false);
						}
						best->ReplaceWithNewModel(bs.newModelId);
						CTheScripts::AddToBuildingSwapArray(best, bs.newModelId, bs.oldModelId);
					}
				}
			}
			for(const auto &he : ms.hiddenEntities){
				CEntity *best = nil;
				float bestD2 = 6.0f * 6.0f;
				auto scanPool = [&](auto *pool) {
					if(pool == nil) return;
					const int32 sz = pool->GetSize();
					for(int32 i = 0; i < sz; ++i){
						auto *ent = pool->GetSlot(i);
						if(ent == nil || ent->GetModelIndex() != static_cast<int32>(he.modelId))
							continue;
						const CVector ep = ent->GetPosition();
						const float dx = ep.x - he.pos.x;
						const float dy = ep.y - he.pos.y;
						const float dz = ep.z - he.pos.z;
						const float d2 = dx * dx + dy * dy + dz * dz;
						if(d2 < bestD2){
							bestD2 = d2;
							best = ent;
						}
					}
				};
				scanPool(CPools::GetBuildingPool());
				scanPool(CPools::GetObjectPool());
				scanPool(CPools::GetDummyPool());
				if(best != nil){
					best->bIsVisible = false;
					CTheScripts::AddToInvisibilitySwapArray(best, false);
				}
			}
		}
		// Suppress local ambient traffic on non-lead while Lead's intro sequence (BET -> JB -> Give Me Liberty)
		// is running so non-lead never spawns a stray Kuruma on Callahan Bridge in the gap between cutscenes!
		if(ms.leadPlayingIntro){
			if(!gNonLeadIntroTrafficSuppressed){
				gNonLeadIntroTrafficSuppressed = true;
				QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
			}
			if(CVehiclePool *vPool = CPools::GetVehiclePool()){
				ScopedReplicaGuard guard;
				for(int32 vi = vPool->GetSize() - 1; vi >= 0; --vi){
					CVehicle *v = vPool->GetSlot(vi);
					if(v == nil || v->IsTrain()) continue;
					const int32 vref = CPools::GetVehicleRef(v);
					if(gVehRefToNetId.count(vref)) continue;
					if(v->VehicleCreatedBy == RANDOM_VEHICLE || v->VehicleCreatedBy == PARKED_VEHICLE){
						CWorld::Remove(v);
						delete v;
					}
				}
			}
		}else if(gNonLeadIntroTrafficSuppressed){
			gNonLeadIntroTrafficSuppressed = false;
			ApplyMultiplayerWorldPolicies(true, gClient->ServerManifest().traffic,
			                              gClient->ServerManifest().hostTier, 2);
		}

		// Mirror Lead's active MISSION_OBJECT props & scripted mission pickups separately so
		// rotating/moving props NEVER destroy & recreate mission pickups (stopping blink/spam)!
		{
			uint32_t propsHash = 2166136261u;
			uint32_t pickupsHash = 2166136261u;
			auto mixH = [](uint32_t &h, uint32_t v) { h ^= v; h *= 16777619u; };
			for(auto it = gLocallyCollectedCoopPickups.begin(); it != gLocallyCollectedCoopPickups.end(); ){
				if(nowMs >= it->suppressUntilMs) it = gLocallyCollectedCoopPickups.erase(it);
				else ++it;
			}
			auto isLocallySuppressedPickup = [&](uint16_t mid, const Vec3 &pos) -> bool {
				for(const auto &lc : gLocallyCollectedCoopPickups){
					if(lc.modelId != mid) continue;
					const float dx = lc.pos.x - pos.x;
					const float dy = lc.pos.y - pos.y;
					if(dx * dx + dy * dy <= 3.0f * 3.0f) return true;
				}
				return false;
			};
			for(const auto &mo : ms.missionObjects){
				const bool isMissionPickup = (mo.flags & 2u) != 0u;
				if(isMissionPickup){
					if(isLocallySuppressedPickup(mo.modelId, mo.pos))
						continue;
					mixH(pickupsHash, static_cast<uint32_t>(mo.modelId) | (static_cast<uint32_t>(mo.flags) << 16u));
					mixH(pickupsHash, static_cast<uint32_t>(std::lround(mo.pos.x * 2.0f)));
					mixH(pickupsHash, static_cast<uint32_t>(std::lround(mo.pos.y * 2.0f)));
					mixH(pickupsHash, static_cast<uint32_t>(std::lround(mo.pos.z * 2.0f)));
				}else{
					mixH(propsHash, static_cast<uint32_t>(mo.modelId) | (static_cast<uint32_t>(mo.flags) << 16u));
					mixH(propsHash, static_cast<uint32_t>(std::lround(mo.pos.x * 4.0f)));
					mixH(propsHash, static_cast<uint32_t>(std::lround(mo.pos.y * 4.0f)));
					mixH(propsHash, static_cast<uint32_t>(std::lround(mo.pos.z * 4.0f)));
					mixH(propsHash, static_cast<uint32_t>(std::lround(mo.rot.z * 100.0f)));
					mixH(propsHash, static_cast<uint32_t>(std::lround(mo.rot.w * 100.0f)));
				}
			}

			if(propsHash != gLastAppliedMissionObjectsHash){
				gLastAppliedMissionObjectsHash = propsHash;
				ClearSyncedCoopMissionObjects();
				if(CObjectPool *oPool = CPools::GetObjectPool()){
					ScopedReplicaGuard guard;
					std::unordered_set<int32> newlySpawnedRefs;
					for(const auto &mo : ms.missionObjects){
						if((mo.flags & 2u) != 0u)
							continue;
						if(oPool->GetNoOfFreeSpaces() <= 8)
							break;
						const int32 mid = static_cast<int32>(mo.modelId);
						CBaseModelInfo *mi = (mid > 0) ? CModelInfo::GetModelInfo(mid) : nil;
						if(mi == nil)
							continue;
						if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil){
							CStreaming::RequestModel(mid, STREAMFLAGS_DEPENDENCY);
							CStreaming::LoadAllRequestedModels(false);
						}
						if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil)
							continue;
						const int32 oSize = oPool->GetSize();
						for(int32 oi = 0; oi < oSize; ++oi){
							CObject *ex = oPool->GetSlot(oi);
							if(ex == nil || !ex->bIsVisible || ex->GetModelIndex() != mid)
								continue;
							const int32 exRef = CPools::GetObjectRef(ex);
							if(newlySpawnedRefs.count(exRef))
								continue;
							const CVector ep = ex->GetPosition();
							const float dx = ep.x - mo.pos.x;
							const float dy = ep.y - mo.pos.y;
							const float dz = ep.z - mo.pos.z;
							if(dx * dx + dy * dy + dz * dz <= 5.0f * 5.0f){
								ex->bIsVisible = false;
								ex->bUsesCollision = false;
								gHiddenByMissionObjectObjRefs.push_back(exRef);
							}
						}
						if(CBuildingPool *bPool = CPools::GetBuildingPool()){
							const int32 bSize = bPool->GetSize();
							for(int32 bi = 0; bi < bSize; ++bi){
								CBuilding *eb = bPool->GetSlot(bi);
								if(eb == nil || !eb->bIsVisible || eb->GetModelIndex() != mid)
									continue;
								const CVector ep = eb->GetPosition();
								const float dx = ep.x - mo.pos.x;
								const float dy = ep.y - mo.pos.y;
								const float dz = ep.z - mo.pos.z;
								if(dx * dx + dy * dy + dz * dz <= 5.0f * 5.0f){
									eb->bIsVisible = false;
									eb->bUsesCollision = false;
									gHiddenByMissionObjectBldgRefs.push_back(bPool->GetIndex(eb));
								}
							}
						}
						if(CDummyPool *dPool = CPools::GetDummyPool()){
							const int32 dSize = dPool->GetSize();
							for(int32 di = 0; di < dSize; ++di){
								CDummy *ed = dPool->GetSlot(di);
								if(ed == nil || !ed->bIsVisible || ed->GetModelIndex() != mid)
									continue;
								const CVector ep = ed->GetPosition();
								const float dx = ep.x - mo.pos.x;
								const float dy = ep.y - mo.pos.y;
								const float dz = ep.z - mo.pos.z;
								if(dx * dx + dy * dy + dz * dz <= 5.0f * 5.0f){
									ed->bIsVisible = false;
									ed->bUsesCollision = false;
									gHiddenByMissionObjectDummyRefs.push_back(dPool->GetIndex(ed));
								}
							}
						}
						CObject *obj = new CObject(mid, false);
						if(obj == nil)
							continue;
						obj->ObjectCreatedBy = MISSION_OBJECT;
						obj->bIsVisible = (mo.flags & 1u) != 0u;
						obj->bUsesCollision = obj->bIsVisible;
						VrRemoteBodyIK::Vec3 r{}, f{}, u{};
						VrRemoteBodyIK::QuatToBasis(NormalizeQuat(mo.rot), r, f, u);
						obj->GetMatrix().GetRight() = CVector(r.x, r.y, r.z);
						obj->GetMatrix().GetForward() = CVector(f.x, f.y, f.z);
						obj->GetMatrix().GetUp() = CVector(u.x, u.y, u.z);
						obj->SetPosition(ClampToSafeWorldSectorBounds(mo.pos));
						obj->GetMatrix().UpdateRW();
						obj->UpdateRwFrame();
						CWorld::Add(obj);
						obj->RemoveFromMovingList();
						obj->SetIsStatic(true);
						const int32 newRef = CPools::GetObjectRef(obj);
						newlySpawnedRefs.insert(newRef);
						gSyncedCoopMissionObjectRefs.push_back(newRef);
					}
				}
			}

			if(pickupsHash != gLastAppliedMissionPickupsHash){
				ClearSyncedCoopMissionPickups();
				gLastAppliedMissionPickupsHash = pickupsHash;
				if(CObjectPool *oPool = CPools::GetObjectPool()){
					ScopedReplicaGuard guard;
					for(const auto &mo : ms.missionObjects){
						if((mo.flags & 2u) == 0u || isLocallySuppressedPickup(mo.modelId, mo.pos))
							continue;
						if(oPool->GetNoOfFreeSpaces() <= 8)
							break;
						const int32 mid = static_cast<int32>(mo.modelId);
						CBaseModelInfo *mi = (mid > 0) ? CModelInfo::GetModelInfo(mid) : nil;
						if(mi == nil)
							continue;
						if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil){
							CStreaming::RequestModel(mid, STREAMFLAGS_DEPENDENCY);
							CStreaming::LoadAllRequestedModels(false);
						}
						if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil)
							continue;
						CObject *obj = new CObject(mid, false);
						if(obj == nil)
							continue;
						obj->ObjectCreatedBy = MISSION_OBJECT;
						obj->bIsVisible = (mo.flags & 1u) != 0u;
						obj->bUsesCollision = false;
						obj->SetPosition(ClampToSafeWorldSectorBounds(mo.pos));
						obj->GetMatrix().UpdateRW();
						obj->UpdateRwFrame();
						CWorld::Add(obj);
						obj->RemoveFromMovingList();
						obj->SetIsStatic(true);
						gSyncedCoopMissionPickups.push_back({ mo.modelId, mo.pos, CPools::GetObjectRef(obj) });
					}
				}
			}
		}

		// Forward non-lead touch of replicated scripted mission pickups to Lead ONCE,
		// hiding/suppressing the local visual immediately so the blip sound NEVER spams!
		if(localPed != nil && !gLocalCoopDowned && !gLocalCoopSpectating &&
		   !gSyncedCoopMissionPickups.empty() &&
		   (gLastMissionPickupForwardMs == 0u || nowMs - gLastMissionPickupForwardMs >= 350u)){
			const CVector lp = localPed->GetPosition();
			for(size_t idx = 0; idx < gSyncedCoopMissionPickups.size(); ++idx){
				const auto mp = gSyncedCoopMissionPickups[idx];
				const float dx = lp.x - mp.pos.x;
				const float dy = lp.y - mp.pos.y;
				const float dz = lp.z - mp.pos.z;
				if(dx * dx + dy * dy <= 2.2f * 2.2f && std::fabs(dz) <= 2.2f){
					gLastMissionPickupForwardMs = nowMs;
					// Immediately remove the local visual and suppress re-spawn for 4.5 s while Lead commits.
					if(mp.objRef >= 0){
						if(CObjectPool *oPool = CPools::GetObjectPool()){
							if(CObject *obj = oPool->GetAt(mp.objRef)){
								ScopedReplicaGuard guard;
								CWorld::Remove(obj);
								delete obj;
							}
						}
					}
					gSyncedCoopMissionPickups.erase(gSyncedCoopMissionPickups.begin() + static_cast<ptrdiff_t>(idx));
					gLocallyCollectedCoopPickups.push_back({ mp.modelId, mp.pos, nowMs + 4500u });
					// If this scripted mission pickup is a weapon (e.g. Baseball Bat, Sniper, RPG), grant it locally!
					const eWeaponType wt = CPickups::WeaponForModel(static_cast<int32>(mp.modelId));
					if(wt >= WEAPONTYPE_BASEBALLBAT && wt <= WEAPONTYPE_FLAMETHROWER)
						GiveWeaponLoaded(localPed, wt, 60);
					CoopObjectiveTriggerEvent pev{};
					pev.kind = CoopObjectiveTriggerKind::MissionPickupCollected;
					pev.modelIndex = mp.modelId;
					pev.pos = mp.pos;
					gClient->SendCoopObjectiveTrigger(pev);
					if(DMAudio.IsAudioInitialised())
						DMAudio.PlayFrontEndSound(SOUND_PART_MISSION_COMPLETE, 0);
					break;
				}
			}
		}

		// Mirror Lead's cutscene & main.scm subtitles, big mission titles, native pager, hidden packages, and timer/counter!
		if(ms.hiddenPackagesCollected > static_cast<uint16_t>(std::max<int32>(0, CWorld::Players[0].m_nCollectedPackages)))
			CWorld::Players[0].m_nCollectedPackages = static_cast<int32>(ms.hiddenPackagesCollected);
		const bool inNonLeadCutscene = CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing();
		static wchar sEmptyCutsceneHudMsg[1] = { 0 };
		if(inNonLeadCutscene){
			// Non-lead's CCutsceneMgr::Update() clears CHud::m_Message each tick because only Lead ran
			// ADD_TEXT_FOR_CUTSCENE; reapply Lead's active cutscene subtitle cleanly each frame.
			static wchar sCutsceneSubBuf[256]{};
			if(FrontEndMenuManager.m_PrefsShowSubtitles && !ms.objectiveText.empty()){
				if(ms.objectiveText != gLastNonLeadAppliedSubtitle || !gNonLeadAppliedCutsceneSubtitle){
					const std::string clipped = ms.objectiveText.substr(0, 250u);
					AsciiToUnicode(clipped.c_str(), sCutsceneSubBuf);
					gLastNonLeadAppliedSubtitle = ms.objectiveText;
				}
				CHud::SetMessage(sCutsceneSubBuf);
				gNonLeadAppliedCutsceneSubtitle = true;
			}else if(gNonLeadAppliedCutsceneSubtitle){
				CHud::SetMessage(sEmptyCutsceneHudMsg);
				gNonLeadAppliedCutsceneSubtitle = false;
				gLastNonLeadAppliedSubtitle.clear();
			}
		}else{
			if(gNonLeadAppliedCutsceneSubtitle){
				CHud::SetMessage(sEmptyCutsceneHudMsg);
				gNonLeadAppliedCutsceneSubtitle = false;
				gLastNonLeadAppliedSubtitle.clear();
			}
			if(!ms.objectiveText.empty() && ms.objectiveText != gLastNonLeadAppliedSubtitle){
				gLastNonLeadAppliedSubtitle = ms.objectiveText;
				CMessages::AddMessageJumpQ(AllocPersistentSubtitleWchar(ms.objectiveText), 5500, 0);
			}else if(ms.objectiveText.empty() && !gLastNonLeadAppliedSubtitle.empty()){
				gLastNonLeadAppliedSubtitle.clear();
				if(IsNetSyntheticSubtitlePtr(CMessages::BriefMessages[0].m_pText))
					CMessages::ClearSmallMessagesOnly();
			}
			if(!ms.missionTitle.empty() && ms.missionTitle != gLastNonLeadAppliedBigTitle &&
			   (ms.phase == CoopMissionPhase::MissionActive ||
			    ms.missionTitle.find("MISSION") != std::string::npos)){
				gLastNonLeadAppliedBigTitle = ms.missionTitle;
				const uint16 style = (ms.missionTitle.find("PASSED") != std::string::npos ||
				                      ms.missionTitle.find("FAILED") != std::string::npos) ? 0u : 1u;
				CMessages::AddBigMessage(AllocPersistentBigTitleWchar(ms.missionTitle), 3500, style);
			}
			if(ms.pagerText.empty()){
				gLastNonLeadAppliedPagerText.clear();
			}else{
				const bool isNewPager = (ms.pagerSeq != 0u)
					? (ms.pagerSeq != gLastNonLeadAppliedPagerSeq)
					: (ms.pagerText != gLastNonLeadAppliedPagerText);
				if(isNewPager){
					if(ms.pagerSeq != 0u)
						gLastNonLeadAppliedPagerSeq = ms.pagerSeq;
					gLastNonLeadAppliedPagerText = ms.pagerText;
					CUserDisplay::Pager.AddMessage(AllocPersistentPagerWchar(ms.pagerText), 140, 2, 0);
				}
			}
			if(!gLocalCoopDowned && !gLocalCoopSpectating &&
			   (ms.timerActive || !ms.counterLabel.empty())){
				char hudBuf[112]{};
				if(ms.timerActive && !ms.counterLabel.empty()){
					const unsigned totalSec = (ms.timerMs + 999u) / 1000u;
					std::snprintf(hudBuf, sizeof(hudBuf), "TIME %u:%02u | %s: %u%s",
					              totalSec / 60u, totalSec % 60u,
					              ms.counterLabel.c_str(), unsigned(ms.counterValue),
					              ms.counterMax == 100u ? "%" : "");
				}else if(ms.timerActive){
					const unsigned totalSec = (ms.timerMs + 999u) / 1000u;
					std::snprintf(hudBuf, sizeof(hudBuf), "MISSION TIME %u:%02u", totalSec / 60u, totalSec % 60u);
				}else{
					std::snprintf(hudBuf, sizeof(hudBuf), "%s: %u%s",
					              ms.counterLabel.c_str(), unsigned(ms.counterValue),
					              ms.counterMax == 100u ? "%" : "");
				}
				ShowPersistentModeHudTip(hudBuf, nowMs, 450u);
			}
		}

		if(!CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing()){
			for(size_t s = 0; s < 4u; ++s){
				if(!ms.specialCharNames[s].empty())
					EnsureCoopSpecialCharSlotLoaded(s, ms.specialCharNames[s]);
			}
			if(ms.leadWearingPrisonOutfit != gPrevAppliedPrisonOutfit){
				gPrevAppliedPrisonOutfit = ms.leadWearingPrisonOutfit;
				EnsureClaudeModelLoaded();
			}
		}

		// 4b. Mirror Lead's active mission radar blips (250 ms) AND 3D world mission markers (every frame!)
		const auto &bb = gClient->CurrentStoryCoopBlips();
		if(nowMs - gLastCoopMissionBlipSyncMs >= 250u){
			gLastCoopMissionBlipSyncMs = nowMs;
			ClearSyncedCoopMissionBlips();
			for(const auto &be : bb.blips){
				const eBlipType btype = (be.kind == CoopBlipKind::MissionCorona) ? BLIP_CONTACT_POINT : BLIP_COORD;
				const int32 bh = CRadar::SetCoordBlip(
					btype, CVector(be.pos.x, be.pos.y, be.pos.z),
					static_cast<uint32>(be.colour), static_cast<eBlipDisplay>(be.displayMode));
				if(bh != 0){
					if(be.sprite != RADAR_SPRITE_NONE)
						CRadar::SetBlipSprite(bh, static_cast<int32>(be.sprite));
					gSyncedCoopMissionBlips.push_back(bh);
				}
			}
		}
		if(!CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing()){
			for(size_t mi = 0; mi < bb.markers.size(); ++mi){
				const auto &m = bb.markers[mi];
				const float rad = std::clamp(m.radius, 0.8f, 12.0f);
				if(m.kind == CoopWorldMarkerKind::ObjectiveBlue){
					CTheScripts::HighlightImportantArea(
						0x7C000000u + static_cast<uint32>(mi),
						m.pos.x - rad, m.pos.y - rad, m.pos.x + rad, m.pos.y + rad, m.pos.z);
				}else{
					CVector mp(m.pos.x, m.pos.y, m.pos.z);
					C3dMarkers::PlaceMarkerSet(
						0x7C000100u + static_cast<uint32>(mi), MARKERTYPE_CYLINDER, mp, rad,
						255, 0, 255, 220, 2048, 0.2f, 0);
				}
			}
		}

		// 4c. Synced Cutscenes & Post-Cutscene Crew Regroup
		CoopCutsceneSyncEvent ce{};
		while(gClient->PopCoopCutsceneEvent(ce)){
			if(ce.action == CoopCutsceneAction::Start && !ce.cutsceneName.empty()){
				if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
					CCutsceneMgr::FinishCutscene();
				if(CCutsceneMgr::HasLoaded() || CCutsceneMgr::ms_cutsceneLoadStatus != 0u)
					CCutsceneMgr::DeleteCutsceneData();

				// Snapshot pre-cutscene position & driver/passenger vehicle BEFORE moving localPed
				// to streamVec so close-by players retain their spot/car and >250 m drivers can
				// teleport with their road vehicle once the cutscene ends.
				gPendingCoopPassengerFollow = {};
				SnapshotPreCutsceneLocalState(localPed);

				// 1. Preload all MI_SPECIAL01..04, MI_CUTOBJ01..05, and actor models BEFORE LoadCutsceneData
				//    so CAnimBlendAssocGroup::CreateAssociations finds every model cleanly!
				for(int s = 0; s < 4; ++s){
					if(!ce.specialModelNames[static_cast<size_t>(s)].empty()){
						gAppliedCoopSpecialNames[static_cast<size_t>(s)] = ce.specialModelNames[static_cast<size_t>(s)];
						CStreaming::RequestSpecialModel(
							MI_SPECIAL01 + s, ce.specialModelNames[static_cast<size_t>(s)].c_str(), STREAMFLAGS_DEPENDENCY);
					}
				}
				for(int c = 0; c < 5; ++c){
					if(!ce.cutObjModelNames[static_cast<size_t>(c)].empty()){
						CStreaming::RequestSpecialModel(
							MI_CUTOBJ01 + c, ce.cutObjModelNames[static_cast<size_t>(c)].c_str(), STREAMFLAGS_DEPENDENCY);
					}
				}
				for(const auto &ae : ce.actors){
					const int32 mid = static_cast<int32>(ae.modelId);
					if(mid > 0 && !(mid >= MI_SPECIAL01 && mid <= MI_SPECIAL04) &&
					   !(mid >= MI_CUTOBJ01 && mid <= MI_CUTOBJ05) &&
					   CModelInfo::GetModelInfo(mid) != nil && !CStreaming::HasModelLoaded(mid)){
						CStreaming::RequestModel(mid, STREAMFLAGS_DEPENDENCY);
					}
				}
				const Vec3 cutAnchor = (std::fabs(ce.cutsceneOffset.x) > 0.1f || std::fabs(ce.cutsceneOffset.y) > 0.1f)
					? ce.cutsceneOffset : ce.regroupPos;
				CStreaming::LoadAllRequestedModels(false);

				// 2. Load cutscene IFP/DAT/audio FIRST (it calls DrasticTidyUpMemory(true)!), THEN
				//    switch CGame::currLevel + LoadScene around the cutscene camera & anchor so
				//    multi-island cutscenes (e.g. JB Staunton Bank -> Callahan Bridge) render the full city!
				//    CRITICAL: Pass ce.cutsceneOffset VERBATIM to CCutsceneMgr::SetCutsceneOffset()
				//    (world-space cutscenes like BET/JB legitimately use (0,0,0) offset!).
				RestoreHiddenCutsceneStaticDoors();
				CCutsceneMgr::LoadCutsceneData(ce.cutsceneName.c_str());
				const bool isJbIntro = (strcasecmp(ce.cutsceneName.c_str(), "jb") == 0);
				const bool hasNonZeroOffset = (std::fabs(ce.cutsceneOffset.x) > 0.1f ||
				                               std::fabs(ce.cutsceneOffset.y) > 0.1f ||
				                               std::fabs(ce.cutsceneOffset.z) > 0.1f);
				const bool hasCamStart = (std::fabs(ce.camStartPos.x) > 0.1f || std::fabs(ce.camStartPos.y) > 0.1f);
				const bool hasAnchor = (std::fabs(cutAnchor.x) > 0.1f || std::fabs(cutAnchor.y) > 0.1f);
				if(hasCamStart || hasAnchor || isJbIntro){
					const CVector anchorVec = hasAnchor
						? ClampToSafeWorldSectorBounds(cutAnchor)
						: CVector(700.0f, -938.0f, 36.0f);
					eLevelName targetLevel = static_cast<eLevelName>(std::clamp<int>(ce.currLevel, 1, 3));
					if(isJbIntro)
						targetLevel = LEVEL_COMMERCIAL;
					CVector streamVec = hasCamStart
						? ClampToSafeWorldSectorBounds(ce.camStartPos)
						: (isJbIntro ? CVector(340.0f, -938.0f, 36.0f) : anchorVec);
					if(isJbIntro && CTheZones::GetLevelFromPosition(&streamVec) != LEVEL_COMMERCIAL)
						streamVec = CVector(340.0f, -938.0f, 36.0f);
					const bool levelChangedForCutscene = (targetLevel != CGame::currLevel);
					if(levelChangedForCutscene){
						CTimer::Suspend();
						CGame::currLevel = targetLevel;
						CCollision::SortOutCollisionAfterLoad();
						CTimer::Resume();
					}
					// Only relocate hidden localPed during cutscene streaming when on a different
					// island or >180 m away — and NEVER teleport localPed into Joey's sealed garage
					// interior (`streamVec` is inside jogarageint for every Joey cutscene!).
					if(localPed != nil){
						const CVector curP = localPed->GetPosition();
						const float sdx = curP.x - streamVec.x;
						const float sdy = curP.y - streamVec.y;
						const bool curInsideJoey = IsPointInsideJoeyGarageInterior({ curP.x, curP.y, curP.z }, 1.0f);
						const bool needStreamingReloc = levelChangedForCutscene || curInsideJoey ||
							(sdx * sdx + sdy * sdy > 180.0f * 180.0f);
						if(needStreamingReloc){
							CVector safeStreamPedPos = streamVec;
							if(IsPointInsideJoeyGarageInterior({ safeStreamPedPos.x, safeStreamPedPos.y, safeStreamPedPos.z }, 1.5f)){
								safeStreamPedPos = CVector(1197.8f, -879.1f, 14.5f);
							}
							localPed->Teleport(safeStreamPedPos);
						}
					}
					CStreaming::LoadScene(streamVec);
					if(isJbIntro){
						// JB spans BOTH Staunton Island (Commercial) and Callahan Bridge (Industrial):
						// keep both island big-building sets & bridge sectors loaded simultaneously!
						CStreaming::RequestBigBuildings(LEVEL_COMMERCIAL);
						CStreaming::RequestBigBuildings(LEVEL_INDUSTRIAL);
						CStreaming::AddModelsToRequestList(CVector(340.0f, -938.0f, 36.0f));
						CStreaming::AddModelsToRequestList(CVector(540.0f, -938.0f, 36.0f));
						CStreaming::AddModelsToRequestList(CVector(700.0f, -938.0f, 36.0f));
						CStreaming::AddModelsToRequestList(anchorVec);
					}else{
						CStreaming::RequestBigBuildings(targetLevel);
						if(hasAnchor && hasCamStart)
							CStreaming::AddModelsToRequestList(anchorVec);
					}
					CStreaming::LoadAllRequestedModels(false);
					CCutsceneMgr::SetCutsceneOffset(
						hasNonZeroOffset
							? ClampToSafeWorldSectorBounds(ce.cutsceneOffset)
							: CVector(0.0f, 0.0f, 0.0f));
					gLastCutsceneStreamCamPos = streamVec;
					gHasLastCutsceneStreamCamPos = true;
				}

				// 2b. Synchronize nearby cutscene doors (e.g. Luigi's Club back alley door) AND
				//     temporarily hide any static IPL door sitting in the same doorway as a cutscene door!
				if(CObjectPool *oPool = CPools::GetObjectPool()){
					const int32 oSize = oPool->GetSize();
					std::unordered_set<int32> syncedDoorRefs;
					for(const auto &ds : ce.doors){
						for(int32 oi = 0; oi < oSize; ++oi){
							CObject *obj = oPool->GetSlot(oi);
							if(obj == nil || obj->GetModelIndex() != static_cast<int32>(ds.modelId))
								continue;
							const CVector op = obj->GetPosition();
							const float dx = op.x - ds.pos.x;
							const float dy = op.y - ds.pos.y;
							if(dx * dx + dy * dy <= 6.0f * 6.0f){
								obj->SetPosition(ClampToSafeWorldSectorBounds(ds.pos));
								obj->SetHeading(ds.headingRad);
								obj->GetMatrix().UpdateRW();
								obj->UpdateRwFrame();
								obj->RemoveAndAdd();
								syncedDoorRefs.insert(CPools::GetObjectRef(obj));
								break;
							}
						}
					}
					// If the cutscene animates a door actor (or Lead moved/deleted a static door), hide
					// any duplicate untouched static door within 8 m of cutAnchor so no closed twin stays stuck!
					bool hasCutsceneDoorActor = false;
					for(const auto &ae : ce.actors){
						std::string an = ae.modelName;
						for(char &ch : an) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
						if(an.find("door") != std::string::npos || an.find("gate") != std::string::npos){
							hasCutsceneDoorActor = true;
							break;
						}
					}
					if((hasCutsceneDoorActor || !ce.doors.empty()) && hasAnchor){
						for(int32 oi = 0; oi < oSize; ++oi){
							CObject *obj = oPool->GetSlot(oi);
							if(obj == nil || !obj->bIsVisible)
								continue;
							const int32 oref = CPools::GetObjectRef(obj);
							if(syncedDoorRefs.count(oref))
								continue;
							const CVector op = obj->GetPosition();
							const float dx = op.x - cutAnchor.x;
							const float dy = op.y - cutAnchor.y;
							if(dx * dx + dy * dy > 10.0f * 10.0f)
								continue;
							CBaseModelInfo *omi = CModelInfo::GetModelInfo(obj->GetModelIndex());
							if(omi == nil || omi->GetModelName() == nil)
								continue;
							std::string s(omi->GetModelName());
							for(char &ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
							if(s.find("door") != std::string::npos || s.find("gate") != std::string::npos){
								obj->bIsVisible = false;
								gHiddenCutsceneStaticDoorRefs.push_back(oref);
							}
						}
					}
				}

				// 3. Reconstruct cutscene actors & lip-synced heads cleanly
				std::vector<CCutsceneObject *> spawnedActors(ce.actors.size(), nil);
				for(size_t ai = 0; ai < ce.actors.size(); ++ai){
					const auto &ae = ce.actors[ai];
					const int32 mid = static_cast<int32>(ae.modelId);
					CBaseModelInfo *mi = (mid >= 0) ? CModelInfo::GetModelInfo(mid) : nil;
					if(mi == nil || !CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil)
						continue;
					if(ae.isHead != 0u && ae.parentIdx >= 0 && static_cast<size_t>(ae.parentIdx) < spawnedActors.size() &&
					   spawnedActors[static_cast<size_t>(ae.parentIdx)] != nil){
						CCutsceneHead *hd = CCutsceneMgr::AddCutsceneHead(spawnedActors[static_cast<size_t>(ae.parentIdx)], mid);
						spawnedActors[ai] = hd;
						if(hd != nil && !ae.animName.empty())
							CCutsceneMgr::SetHeadAnim(ae.animName.c_str(), hd);
					}else{
						CCutsceneObject *obj = CCutsceneMgr::CreateCutsceneObject(mid);
						spawnedActors[ai] = obj;
						if(obj != nil && !ae.animName.empty())
							CCutsceneMgr::SetCutsceneAnim(ae.animName.c_str(), obj);
					}
				}
				// 4. Arm cutscene playback cleanly (matching COMMAND_START_CUTSCENE: ms_cutsceneLoadStatus = 1)
				//    and queue mid-cutscene timeframe seek for late joiners!
				gPendingCutsceneSeekMs = ce.cutsceneTimeMs;
				CCutsceneMgr::StartCutsceneProcessing();
				CCutsceneMgr::ms_cutsceneLoadStatus = 1;
				TheCamera.Fade(0.0f, FADE_IN);
			}else if(ce.action == CoopCutsceneAction::EndAndRegroup){
				gPendingCutsceneSeekMs = 0u;
				gHasLastCutsceneStreamCamPos = false;
				gLastCutsceneEndMissionSeq = ms.missionSeq;
				const bool mandatoryIntroOrReload =
					IsIntroCutsceneRequiringMandatoryRegroup(ce.cutsceneName) ||
					gPendingCoopReloadRegroup || ms.leadPlayingIntro;
				gPendingCoopReloadRegroup = false;
				gPendingCoopReloadIsNewGame = false;
				RestoreHiddenCutsceneStaticDoors();
				if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
					CCutsceneMgr::FinishCutscene();
				if(CCutsceneMgr::HasLoaded() || CCutsceneMgr::ms_cutsceneLoadStatus != 0u)
					CCutsceneMgr::DeleteCutsceneData();
				if(localPed != nil && (std::fabs(ce.regroupPos.x) > 0.1f || std::fabs(ce.regroupPos.y) > 0.1f)){
					const CoopObstructionZone joeyZone = MakeCiprianiChauffeurJoeyGarageCorridor();
					const bool isCipriani = IsCiprianiChauffeurCutscene(ce.cutsceneName, ms.missionTitle);
					const CoopObstructionZone *avoidZone = isCipriani ? &joeyZone : nullptr;
					ExecuteStoryCoopProximityRegroup(
						CoopRegroupTriggerReason::CutsceneEnd,
						ce.regroupPos, ce.regroupHeadingRad,
						avoidZone,
						gPreCutsceneSavedState.valid ? &gPreCutsceneSavedState : nullptr,
						nowMs,
						mandatoryIntroOrReload);
				}else if(gPreCutsceneSavedState.valid){
					RestoreSavedCutscenePositionOnly(localPed, gPreCutsceneSavedState, nowMs);
					gPreCutsceneSavedState = {};
				}
			}else if(ce.action == CoopCutsceneAction::SkipVote && CCutsceneMgr::IsRunning()){
				if(ce.senderPlayerId == gClient->ScriptLeadPlayerId())
					CCutsceneMgr::FinishCutscene();
			}
		}

		// 4c1. Apply pending mid-cutscene timeframe seek (camera, actors, AND MP3 audio stream!)
		//      and keep buildings streamed along moving cutscene camera splines (e.g. JB bridge flight).
		if(CCutsceneMgr::IsRunning()){
			const CVector camNow = TheCamera.GetPosition();
			if(!gHasLastCutsceneStreamCamPos ||
			   (camNow - gLastCutsceneStreamCamPos).MagnitudeSqr2D() >= 45.0f * 45.0f){
				gLastCutsceneStreamCamPos = camNow;
				gHasLastCutsceneStreamCamPos = true;
				CStreaming::AddModelsToRequestList(camNow);
				CStreaming::LoadRequestedModels();
			}
		}
		if(gPendingCutsceneSeekMs > 250u && CCutsceneMgr::IsRunning() && TheCamera.m_bStartingSpline){
			const float seekMsF = static_cast<float>(gPendingCutsceneSeekMs);
			const float seekSec = seekMsF * 0.001f;
			TheCamera.Cams[TheCamera.ActiveCam].m_fTimeElapsedFloat = seekMsF;
			const int32 nObjs = CCutsceneMgr::GetNumCutsceneObjects();
			for(int32 oi = 0; oi < nObjs; ++oi){
				CCutsceneObject *cobj = CCutsceneMgr::GetCutsceneObject(oi);
				if(RpClump *cl = SafeGetClump(cobj)){
					if(CAnimBlendAssociation *assoc = RpAnimBlendClumpGetFirstAssociation(cl)){
						const float clamped = (assoc->hierarchy != nil && assoc->hierarchy->totalLength > 0.0f)
							? std::min(seekSec, assoc->hierarchy->totalLength)
							: seekSec;
						assoc->SetCurrentTime(clamped);
					}
				}
			}
			if(MusicManager.m_nMusicMode == MUSICMODE_CUTSCENE &&
			   MusicManager.m_nNextTrack < TOTAL_STREAMED_SOUNDS){
				SampleManager.StartStreamedFile(MusicManager.m_nNextTrack, gPendingCutsceneSeekMs);
				SampleManager.SetStreamedVolumeAndPan(MAX_VOLUME, 63, TRUE);
			}
			gPendingCutsceneSeekMs = 0u;
		}

		// 4c2. Apply Lead's semi-cutscene scripted widescreen camera (SET_FIXED_CAMERA_POSITION)
		//      via native TakeControlNoEntity(MODE_FIXED) so TheCamera.Process() preserves it!
		const CoopScriptedCameraState &scam = gClient->CurrentStoryCoopScriptedCamera();
		if(scam.active && !CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing()){
			gLocalApplyingScriptedCam = true;
			if(CPad::GetPad(0) != nil)
				CPad::GetPad(0)->SetDisablePlayerControls(PLAYERCONTROL_CUTSCENE);
			CVector fwd(scam.forward.x, scam.forward.y, scam.forward.z);
			if(fwd.MagnitudeSqr() > 1e-6f) fwd.Normalise();
			else fwd = CVector(0.0f, 1.0f, 0.0f);
			const CVector pos = ClampToSafeWorldSectorBounds(scam.pos);
			const CVector lookAt = pos + fwd * 12.0f;
			TheCamera.SetWideScreenOn();
			TheCamera.SetCamPositionForFixedMode(pos, CVector(0.0f, 0.0f, 0.0f));
			TheCamera.TakeControlNoEntity(lookAt, JUMP_CUT, CAMCONTROL_SCRIPT);
			TheCamera.Cams[TheCamera.ActiveCam].FOV = std::clamp(scam.fovDeg, 20.0f, 120.0f);
		}else if(gLocalApplyingScriptedCam && (!scam.active || CCutsceneMgr::IsRunning())){
			gLocalApplyingScriptedCam = false;
			if(!CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing()){
				TheCamera.SetWideScreenOff();
				TheCamera.RestoreWithJumpCut();
				if(CPad::GetPad(0) != nil)
					CPad::GetPad(0)->SetEnablePlayerControls(PLAYERCONTROL_CUTSCENE);
			}
		}

		// 4d. Shared Mission/Package Cash Payouts
		CoopMoneyNotification mev{};
		while(gClient->PopCoopMoneyEvent(mev)){
			if(mev.targetPlayerId == kInvalidPlayerId || mev.targetPlayerId == localPid){
				if(mev.reason == CoopMoneyReason::ProfileRestore)
					CWorld::Players[0].m_nMoney = mev.deltaOrAmount;
				else
					CWorld::Players[0].m_nMoney += mev.deltaOrAmount;
				char mbuf[80]{};
				std::snprintf(mbuf, sizeof(mbuf), "+$%d %s",
				              mev.deltaOrAmount,
				              mev.label.empty() ? "CO-OP PAYOUT" : mev.label.c_str());
				ShowModeHudBanner(mbuf, 2400u, SOUND_CLOCK_TICK);
			}
		}

		// 4e. Synced Import/Export bitmasks & Hideout stored car inventory (live cars replicate via Lead vehicle sync)
		CoopHideoutGarageSnapshot gsnap{};
		while(gClient->PopCoopHideoutGarageEvent(gsnap)){
			CGarages::CarTypesCollected[0] = gsnap.importExportBitmask0;
			CGarages::CarTypesCollected[1] = gsnap.importExportBitmask1;
			CGarages::CarTypesCollected[2] = gsnap.craneBitmask;
		}

		// 4f. Receive & atomically persist chunked Co-op save mirror
		CoopSaveChunkMetaPacket rxMeta{};
		while(gClient->PopCoopSaveChunkMetaEvent(rxMeta)){
			gCoopSaveRxAssembler.Begin(rxMeta);
		}
		CoopSaveChunkDataPacket rxChunk{};
		while(gClient->PopCoopSaveChunkDataEvent(rxChunk)){
			bool complete = false, hashOk = false;
			if(gCoopSaveRxAssembler.AcceptChunk(rxChunk, complete, hashOk) && complete){
				bool savedOk = false;
				if(hashOk){
					coopsave::CoopSaveMetadata meta{};
					if(!coopsave::DeserializeMetadata(gCoopSaveRxAssembler.Meta().metadataText, meta)){
						meta.campaignId = gCoopSaveRxAssembler.Meta().campaignId;
						meta.lastMissionName = gCoopSaveRxAssembler.Meta().missionLabel;
					}
					savedOk = coopsave::WriteMirroredCoopSaveAtomic(
						GetActiveSavePrefixString(),
						gCoopSaveRxAssembler.Meta().campaignId,
						QuestUpstate::Active(),
						gCoopSaveRxAssembler.Buffer().data(),
						gCoopSaveRxAssembler.Buffer().size(),
						meta);
				}
				gClient->SendCoopSaveChunkAck({ gCoopSaveRxAssembler.Meta().transferId, localPid, savedOk });
				gCoopSaveRxAssembler.Reset();
				if(savedOk)
					ShowModeHudBanner("CO-OP PROGRESS SAVED & SYNCED!", 2200u, SOUND_CLOCK_TICK);
			}
		}

		// 4g. Drain Lead-broadcast objective triggers (CrewWarpToCoord & live CutsceneVehicleYield)
		CoopObjectiveTriggerEvent rxTrig{};
		while(gClient->PopCoopObjectiveTriggerEvent(rxTrig)){
			if(localPed == nil || gLocalCoopDowned || gLocalCoopSpectating)
				continue;
			if(rxTrig.kind == CoopObjectiveTriggerKind::CrewWarpToCoord){
				const bool targetedForceRegroup = (rxTrig.auxByte == static_cast<uint8_t>(localPid + 1u));
				if(rxTrig.auxByte != 0u && !targetedForceRegroup)
					continue;
				float leadYaw = localPed->m_fRotationCur;
				const uint8_t leadId = gClient->ScriptLeadPlayerId();
				if(auto lIt = gRemoteProxies.find(leadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u)
					leadYaw = lIt->second.lastSampled.bodyYawRad;
				ExecuteStoryCoopProximityRegroup(
					targetedForceRegroup ? CoopRegroupTriggerReason::GarageTrapForced
					                     : CoopRegroupTriggerReason::CrewWarpToCoord,
					rxTrig.pos, leadYaw,
					nullptr, nullptr, nowMs);
			}else if(rxTrig.kind == CoopObjectiveTriggerKind::CutsceneVehicleYield){
				const bool targetedMe = (rxTrig.auxByte == static_cast<uint8_t>(localPid + 1u));
				if(rxTrig.auxByte != 0u && !targetedMe)
					continue;
				float leadYaw = localPed->m_fRotationCur;
				const uint8_t leadId = gClient->ScriptLeadPlayerId();
				if(auto lIt = gRemoteProxies.find(leadId); lIt != gRemoteProxies.end() && lIt->second.lastSeenMs != 0u)
					leadYaw = lIt->second.lastSampled.bodyYawRad;
				const CoopObstructionZone joeyZone = MakeCiprianiChauffeurJoeyGarageCorridor();
				const bool nearJoey = IsPointInCoopObstructionZone(rxTrig.pos, 4.0f, joeyZone);
				CoopObstructionZone avoidZone = nearJoey
					? joeyZone
					: MakeScriptedVehicleCorridor(rxTrig.pos, { -std::sin(leadYaw), std::cos(leadYaw), 0.0f });
				ExecuteStoryCoopProximityRegroup(
					CoopRegroupTriggerReason::CutsceneVehicleObstruction,
					rxTrig.pos, leadYaw,
					&avoidZone, nullptr, nowMs, false, true);
			}
		}

		// Forward non-lead vehicle ramming of replicated MISSION_OBJECT props to Lead!
		if(localPed != nil && localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
		   !gSyncedCoopMissionObjectRefs.empty() &&
		   (gLastNonLeadMissionObjDmgMs == 0u || nowMs - gLastNonLeadMissionObjDmgMs >= 400u)){
			CVehicle *lv = localPed->m_pMyVehicle;
			const float spdSq = lv->m_vecMoveSpeed.MagnitudeSqr();
			if(spdSq > 0.04f){
				const CVector vp = lv->GetPosition();
				if(CObjectPool *oPool = CPools::GetObjectPool()){
					for(int32 oref : gSyncedCoopMissionObjectRefs){
						CObject *mo = oPool->GetAt(oref);
						if(mo == nil || !mo->bIsVisible || !mo->bUsesCollision) continue;
						const CVector op = mo->GetPosition();
						const float dx = op.x - vp.x, dy = op.y - vp.y, dz = op.z - vp.z;
						if(dx * dx + dy * dy <= 9.0f && std::fabs(dz) <= 2.5f){
							gLastNonLeadMissionObjDmgMs = nowMs;
							CoopObjectiveTriggerEvent dev{};
							dev.kind = CoopObjectiveTriggerKind::MissionObjectDamaged;
							dev.modelIndex = static_cast<uint16_t>(mo->GetModelIndex());
							dev.pos = { op.x, op.y, op.z };
							gClient->SendCoopObjectiveTrigger(dev);
							break;
						}
					}
				}
			}
		}

		// Periodically send personal wallet/loadout/avatar profile to Lead for sidecar persistence
		if(localPed != nil && nowMs - gLastCoopProfileSyncMs >= 5000u){
			gLastCoopProfileSyncMs = nowMs;
			const auto prof = CaptureLocalPlayerProfile();
			CoopObjectiveTriggerEvent pev{};
			pev.kind = CoopObjectiveTriggerKind::PlayerProfileSync;
			pev.money = prof.money;
			pev.health = prof.health;
			pev.armour = prof.armour;
			pev.weaponMask = prof.weaponMask;
			pev.avatarId = prof.avatarId;
			pev.weaponAmmo = prof.weaponAmmo;
			gClient->SendCoopObjectiveTrigger(pev);
		}
	}
}

void InstallDistributedWorldHooks()
{
	WorldSession::onWorldEntityAdded = &OnDistributedWorldEntityAdded;
	WorldSession::onWorldEntityRemoved = &OnDistributedWorldEntityRemoved;
	WorldSession::onPedSay = &OnDistributedPedSay;
	WorldSession::getBuiltCopReplicaCount = &GetDistributedBuiltCopReplicaCount;
	WorldSession::getTrafficPoliceRoom = &GetDistributedTrafficPoliceRoom;
	WorldSession::isSpawnSpotBlockedByUnbuilt = &IsDistributedSpawnSpotBlockedByUnbuilt;
	WorldSession::canRunCarAi = &OnDistributedCanRunCarAi;
	WorldSession::onPostWorldPhysics = &OnDistributedPostWorldPhysics;
	WorldSession::shouldBlockPedDamage = &OnDistributedShouldBlockPedDamage;
	WorldSession::shouldBlockPedSetDie = &OnDistributedShouldBlockPedSetDie;
	WorldSession::shouldBlockVehicleDamage = &OnDistributedShouldBlockVehicleDamage;
	WorldSession::shouldBlockVehicleCollisionDamage = &OnDistributedShouldBlockVehicleCollisionDamage;
	WorldSession::shouldBlockVehicleBlowUp = &OnDistributedShouldBlockVehicleBlowUp;
	WorldSession::onVehicleResprayed = &OnDistributedVehicleResprayed;
	WorldSession::onPickupTaken = &OnDistributedPickupTaken;
	WorldSession::onTryArrestLocalPassenger = &OnDistributedTryArrestLocalPassenger;
	WorldSession::onStoryCoopScriptOpcode = &OnStoryCoopScriptOpcode;
	WorldSession::onStoryCoopMissionPassedAutosave = &OnStoryCoopMissionPassedAutosave;
	WorldSession::onStoryCoopMissionRetry = &OnStoryCoopMissionRetry;
	WorldSession::onStoryCoopMissionTerminated = &OnStoryCoopMissionTerminated;
	WorldSession::onImportantAreaHighlighted = &OnImportantAreaHighlighted;
	WorldSession::onResolveNpcPassengerSeat = &OnResolveNpcPassengerSeat;
	WorldSession::onCutsceneHeadAdded = &OnCutsceneHeadAdded;
	WorldSession::onCutsceneHeadAnimSet = &OnCutsceneHeadAnimSet;
	WorldSession::areAllCoopPlayersOutsideGarage = &OnAreAllCoopPlayersOutsideGarage;
	WorldSession::shouldSuppressStoryCoopDeathArrest = &OnShouldSuppressStoryCoopDeathArrest;
}

void RemoveLocalAiDriverCleanly(CVehicle *v)
{
	if(v == nil || v->pDriver == nil || v->pDriver->IsPlayer())
		return;
	ScopedReplicaGuard replicaGuard;
	CPed *drv = v->pDriver;
	v->RemoveDriver();
	drv->bInVehicle = false;
	drv->m_pMyVehicle = nil;
	drv->m_pCollidingEntity = nil;
	CWorld::Remove(drv);
	delete drv;
}

bool PromoteProxyDriverForLocalCarjack(CVehicle *veh, SyncedWorldEntityProxy &proxy)
{
	if(veh == nil || proxy.driverPoolRef < 0)
		return false;
	CPedPool *pPool = CPools::GetPedPool();
	CPed *drv = (pPool != nil) ? pPool->GetAt(proxy.driverPoolRef) : nil;
	proxy.driverPoolRef = -1;
	proxy.driverModelId = 0;
	proxy.driverLastAnimId = -1;
	if(drv == nil)
		return false;
	if(veh->pDriver != nil){
		ScopedReplicaGuard replicaGuard;
		CWorld::Remove(drv);
		delete drv;
		return false;
	}
	// Promote visual proxy driver into a genuine GTA III RANDOM_CHAR driver on the hijacker's machine
	// so native CPed::SetCarJack() plays the authentic pull-out animation and StepDistributedAmbientWorld()
	// automatically claims & syncs the thrown-out ped back to all peers!
	drv->CharCreatedBy = RANDOM_CHAR;
	drv->bBulletProof = false;
	drv->bRespondsToThreats = true;
	drv->bUsesCollision = false;
	drv->bIsVisible = true;
	drv->SetIsStatic(false);
	if(drv->m_movingListNode == nil)
		drv->AddToMovingList();
	veh->SetDriver(drv);
	drv->m_pMyVehicle = veh;
	drv->m_pMyVehicle->RegisterReference((CEntity **)&drv->m_pMyVehicle);
	drv->bInVehicle = true;
	drv->SetPedState(PED_DRIVING);
	if(veh->bIsBus)
		drv->bRenderPedInCar = false;
	return true;
}

void StepDistributedAmbientWorld(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	CVehiclePool *vPool = CPools::GetVehiclePool();
	CPedPool *pPool = CPools::GetPedPool();
	CPlayerPed *localPed = FindPlayerPed();
	const uint8_t localPid = gClient->LocalPlayerId();

	// 1. Drain server-assigned NetIds for locally claimed ambient entities.
	EntityAssignNetIdEvent assignEv{};
	while(gClient->PopAssignedEntityNetId(assignEv)){
		auto it = gHostedByTempId.find(assignEv.tempId);
		if(it == gHostedByTempId.end()){
			// Entity already removed locally during the claim RTT; release immediately.
			gClient->ReleaseAmbientEntity(assignEv.entityId);
			continue;
		}
		HostedAmbientEntity &h = it->second;
		bool stillAlive = false;
		if(h.kind == NetEntityKind::Vehicle && vPool != nil && h.poolRef >= 0)
			stillAlive = (vPool->GetAt(h.poolRef) != nil);
		else if(h.kind == NetEntityKind::AmbientPed && pPool != nil && h.poolRef >= 0)
			stillAlive = (pPool->GetAt(h.poolRef) != nil);
		if(!stillAlive){
			EraseHostedRecordByTempId(assignEv.tempId, false);
			gClient->ReleaseAmbientEntity(assignEv.entityId);
			continue;
		}
		h.netId = assignEv.entityId;
		h.leaseEpoch = assignEv.leaseEpoch;
		h.neverSent = true;
		gHostedNetToTempId[assignEv.entityId] = assignEv.tempId;
		if(h.kind == NetEntityKind::Vehicle)
			gVehRefToNetId[h.poolRef] = assignEv.entityId;
	}

	// 1b. Drain deferred CWorld::Add claims now that AddPedInCar() / GenerateOneRandomCar() finished.
	if(!gPendingClaimVehRefs.empty() && vPool != nil){
		for(int32 ref : gPendingClaimVehRefs){
			if(CVehicle *v = vPool->GetAt(ref))
				ClaimLocalVehicleIfEligible(v);
		}
		gPendingClaimVehRefs.clear();
	}else{
		gPendingClaimVehRefs.clear();
	}
	if(!gPendingClaimPedRefs.empty() && pPool != nil){
		for(int32 ref : gPendingClaimPedRefs){
			if(CPed *p = pPool->GetAt(ref))
				ClaimLocalPedIfEligible(p);
		}
		gPendingClaimPedRefs.clear();
	}else{
		gPendingClaimPedRefs.clear();
	}

	// 2. Claim any pre-existing local ambient cars/peds (e.g. spawned just before connect),
	//    rate-limited per tick so initial join never bursts the control channel.
	if(gClient->ServerManifest().traffic != TrafficDensityMode::Off){
		int claimsThisTick = 0;
		if(vPool != nil){
			const int32 n = vPool->GetSize();
			for(int32 i = 0; i < n && claimsThisTick < 4; ++i){
				if(CVehicle *v = vPool->GetSlot(i)){
					if(ClaimLocalVehicleIfEligible(v))
						++claimsThisTick;
				}
			}
		}
		if(pPool != nil){
			const int32 n = pPool->GetSize();
			for(int32 i = 0; i < n && claimsThisTick < 8; ++i){
				if(CPed *p = pPool->GetSlot(i)){
					if(ClaimLocalPedIfEligible(p))
						++claimsThisTick;
				}
			}
		}
	}

	// 3. Drain ownership adoption events (distance-reap handoff / peer disconnect / cop handover).
	const bool inCutsceneAdoptBlock =
		CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
		CCutsceneMgr::HasLoaded() || CGame::playingIntro;
	EntityAdoptEvent adoptEv{};
	while(gClient->PopEntityAdoptEvent(adoptEv)){
		if(adoptEv.newOwnerPlayerId == localPid){
			if(gHostedNetToTempId.count(adoptEv.entityId))
				continue;
			if(inCutsceneAdoptBlock){
				gClient->ReleaseAmbientEntity(adoptEv.entityId);
				continue;
			}
			const ManagedNetEntity *me = gClient->FindEntity(adoptEv.entityId);
			auto wIt = gWorldEntities.find(adoptEv.entityId);
			const bool haveRow = (me != nullptr);
			if(haveRow && me->kind == NetEntityKind::Vehicle){
				CVehicle *v = (wIt != gWorldEntities.end() && wIt->second.poolRef >= 0 && vPool != nil)
					? vPool->GetAt(wIt->second.poolRef) : nil;
				const bool destroyed = (v == nil) || me->destroyed ||
					v->GetStatus() == STATUS_WRECKED || v->bRenderScorched;
				const bool localAtWheel = (localPed != nil && v != nil && v->pDriver == localPed);
				const AdoptPlan plan = PlanCarAdoption(haveRow, v != nil, destroyed, localAtWheel);
				if(plan == AdoptPlan::Convert){
					const bool hadRemoteDriver = (wIt->second.driverPoolRef >= 0);
					if(wIt->second.driverPoolRef >= 0 && pPool != nil){
						ScopedReplicaGuard guard;
						if(CPed *dp = pPool->GetAt(wIt->second.driverPoolRef)){
							CWorld::Remove(dp);
							delete dp;
						}
						wIt->second.driverPoolRef = -1;
					}
					if(pPool != nil){
						ScopedReplicaGuard guard;
						for(int s = 0; s < 3; ++s){
							if(wIt->second.passengerPoolRefs[s] >= 0){
								if(CPed *pp = pPool->GetAt(wIt->second.passengerPoolRefs[s])){
									CWorld::Remove(pp);
									delete pp;
								}
								wIt->second.passengerPoolRefs[s] = -1;
								wIt->second.passengerModelIds[s] = 0u;
								wIt->second.passengerLastAnimIds[s] = -1;
							}
						}
					}
					SetEntityKinematicMode(v, false, wIt->second.isKinematic);
					v->bIsLocked = false;
					if(!me->isMissionEntity)
						v->VehicleCreatedBy = RANDOM_VEHICLE;
					v->SetStatus(STATUS_PHYSICS);
					auto isPedModelReady = [](int32 mid) -> bool {
						CBaseModelInfo *pmi = CModelInfo::GetModelInfo(mid);
						return pmi != nil && CStreaming::HasModelLoaded(mid) && pmi->GetRwObject() != nil;
					};
					auto canSetUpDriverSafely = [&]() -> bool {
						if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
						   CCutsceneMgr::HasLoaded() || CGame::playingIntro)
							return false;
						switch(v->GetModelIndex()){
						case MI_FIRETRUCK: return isPedModelReady(MI_FIREMAN);
						case MI_AMBULAN:   return isPedModelReady(MI_MEDIC);
						case MI_FBICAR:    return isPedModelReady(MI_FBI);
						case MI_POLICE:    return isPedModelReady(MI_COP);
						case MI_ENFORCER:  return isPedModelReady(MI_SWAT);
						case MI_RHINO:
						case MI_BARRACKS:  return isPedModelReady(MI_ARMY);
						case MI_TAXI:
						case MI_CABBIE:
						case MI_BORGNINE:  return isPedModelReady(MI_TAXI_D) && isPedModelReady(MI_MALE01);
						default:           return isPedModelReady(MI_MALE01);
						}
					};
					// Only spawn a replacement AI driver if the vehicle actually had a moving AI driver
					// before adoption and is NOT an empty/parked, session, or mission vehicle!
					if(hadRemoteDriver && !me->isMissionEntity && !me->isSessionVehicle &&
					   v->pDriver == nil && me->seatOccupants[0] == kInvalidPlayerId && canSetUpDriverSafely()){
						ScopedReplicaGuard guard;
						v->SetUpDriver();
					}
					if(v->pDriver != nil)
						CCarCtrl::JoinCarWithRoadSystem(v);
					else
						v->SetStatus(STATUS_ABANDONED);
					const int32 ref = wIt->second.poolRef;
					const uint32_t tempId = gNextAmbientTempId++;
					HostedAmbientEntity h{};
					h.tempId = tempId;
					h.netId = adoptEv.entityId;
					h.leaseEpoch = adoptEv.newLeaseEpoch;
					h.kind = NetEntityKind::Vehicle;
					h.poolRef = ref;
					h.modelId = me->modelId;
					h.neverSent = true;
					h.urgent = true;
					h.lastHealth = static_cast<uint16_t>(std::clamp(v->m_fHealth, 0.0f, 1000.0f));
					h.lastDamageMask = ExtractVehicleDamageMask(v);
					gHostedByTempId[tempId] = h;
					gHostedNetToTempId[adoptEv.entityId] = tempId;
					gHostedVehRefToTempId[ref] = tempId;
					gVehRefToNetId[ref] = adoptEv.entityId;
					gWorldEntities.erase(wIt);
				}else if(plan == AdoptPlan::Release){
					gClient->ReleaseAmbientEntity(adoptEv.entityId);
				}
			}else if(haveRow && me->kind == NetEntityKind::AmbientPed){
				CPed *p = (wIt != gWorldEntities.end() && wIt->second.poolRef >= 0 && pPool != nil)
					? pPool->GetAt(wIt->second.poolRef) : nil;
				const bool dead = (p == nil) || me->destroyed || p->DyingOrDead() || p->m_fHealth <= 0.0f;
				const AdoptPlan plan = PlanPedAdoption(
					haveRow, p != nil, dead,
					static_cast<AmbientPedKind>(me->pedType), adoptEv.pursuitHandover,
					/*allowNonCivConvert=*/adoptEv.pursuitHandover);
				if(plan == AdoptPlan::Convert){
					SetEntityKinematicMode(p, false, wIt->second.isKinematic);
					p->SetIsStatic(false);
					if(p->m_movingListNode == nil)
						p->AddToMovingList();
					p->CharCreatedBy = RANDOM_CHAR;
					p->bUsesCollision = true;
					p->bRespondsToThreats = true;
					p->SetObjective(OBJECTIVE_NONE);
					p->SetMoveState(PEDMOVE_WALK);
					p->SetWanderPath(CGeneral::GetRandomNumber() & 7);
					const int32 ref = wIt->second.poolRef;
					const uint32_t tempId = gNextAmbientTempId++;
					HostedAmbientEntity h{};
					h.tempId = tempId;
					h.netId = adoptEv.entityId;
					h.leaseEpoch = adoptEv.newLeaseEpoch;
					h.kind = NetEntityKind::AmbientPed;
					h.poolRef = ref;
					h.modelId = me->modelId;
					h.pedType = me->pedType;
					h.neverSent = true;
					h.urgent = true;
					h.lastHealth = static_cast<uint16_t>(std::clamp(p->m_fHealth, 0.0f, 255.0f));
					gHostedByTempId[tempId] = h;
					gHostedNetToTempId[adoptEv.entityId] = tempId;
					gHostedPedRefToTempId[ref] = tempId;
					gWorldEntities.erase(wIt);
				}else if(plan == AdoptPlan::RebuildAsCop){
					const eCopType copType = CopTypeFromModelId(me->modelId);
					const int32 copModel = (copType == COP_SWAT) ? MI_SWAT
						: ((copType == COP_FBI) ? MI_FBI
						: ((copType == COP_ARMY) ? MI_ARMY : MI_COP));
					CBaseModelInfo *cmi = CModelInfo::GetModelInfo(copModel);
					if(cmi == nil || !CStreaming::HasModelLoaded(copModel) || cmi->GetRwObject() == nil){
						if(cmi != nil)
							CStreaming::RequestModel(copModel, 0);
						gClient->ReleaseAmbientEntity(adoptEv.entityId);
						continue;
					}
					const CVector pos = p->GetPosition();
					const float heading = p->m_fRotationCur;
					const float hp = std::clamp(p->m_fHealth, 1.0f, 255.0f);
					CCopPed *cop = nil;
					{
						ScopedReplicaGuard guard;
						CWorld::Remove(p);
						delete p;
						cop = new CCopPed(copType);
						if(cop != nil){
							cop->SetPosition(ClampToSafeWorldSectorBounds({ pos.x, pos.y, pos.z }));
							cop->SetHeading(heading);
							cop->m_fRotationCur = heading;
							cop->m_fRotationDest = heading;
							cop->m_fHealth = hp;
							cop->CharCreatedBy = RANDOM_CHAR;
							CWorld::Add(cop);
							cop->SetPursuit(false);
						}
					}
					gWorldEntities.erase(wIt);
					if(cop != nil){
						const int32 ref = CPools::GetPedRef(cop);
						const uint32_t tempId = gNextAmbientTempId++;
						HostedAmbientEntity h{};
						h.tempId = tempId;
						h.netId = adoptEv.entityId;
						h.leaseEpoch = adoptEv.newLeaseEpoch;
						h.kind = NetEntityKind::AmbientPed;
						h.poolRef = ref;
						h.modelId = static_cast<uint16_t>(cop->GetModelIndex());
						h.pedType = static_cast<uint8_t>(AmbientPedKind::Cop);
						h.neverSent = true;
						h.urgent = true;
						h.lastHealth = static_cast<uint16_t>(hp);
						gHostedByTempId[tempId] = h;
						gHostedNetToTempId[adoptEv.entityId] = tempId;
						gHostedPedRefToTempId[ref] = tempId;
					}else{
						gClient->ReleaseAmbientEntity(adoptEv.entityId);
					}
				}else{
					gClient->ReleaseAmbientEntity(adoptEv.entityId);
				}
			}else{
				gClient->ReleaseAmbientEntity(adoptEv.entityId);
			}
		}else{
			// Ownership moved to another peer: seamlessly demote our hosted entity into a remote replica.
			auto hnIt = gHostedNetToTempId.find(adoptEv.entityId);
			if(hnIt != gHostedNetToTempId.end()){
				auto tIt = gHostedByTempId.find(hnIt->second);
				if(tIt != gHostedByTempId.end()){
					const HostedAmbientEntity rec = tIt->second;
					EraseHostedRecordByTempId(rec.tempId, false);
					if(rec.kind == NetEntityKind::Vehicle && vPool != nil && rec.poolRef >= 0){
						if(CVehicle *v = vPool->GetAt(rec.poolRef)){
							v->bIsLocked = true;
							gWorldEntities[adoptEv.entityId] = {
								adoptEv.entityId, NetEntityKind::Vehicle, rec.poolRef,
								std::clamp(v->m_fHealth, 0.0f, 1000.0f), rec.lastDeadOrWrecked,
								-1, -1, 0, -1, false, ExtractVehicleDamageMask(v), 0, 0, 0, 0
							};
							gVehRefToNetId[rec.poolRef] = adoptEv.entityId;
						}
					}else if(rec.kind == NetEntityKind::AmbientPed && pPool != nil && rec.poolRef >= 0){
						if(CPed *p = pPool->GetAt(rec.poolRef)){
							p->CharCreatedBy = MISSION_CHAR;
							gWorldEntities[adoptEv.entityId] = {
								adoptEv.entityId, NetEntityKind::AmbientPed, rec.poolRef,
								std::clamp(p->m_fHealth, 0.0f, 255.0f), rec.lastDeadOrWrecked,
								-1, -1, 0, -1, false, 0, 0, 0, 0, 0
							};
						}
					}
				}
			}
		}
	}

	// 4. Drain incoming PedSpeech, CarPromoted, and VehicleCustody events.
	CarPromotedEvent promoEv{};
	while(gClient->PopCarPromotedEvent(promoEv)){
		auto hnIt = gHostedNetToTempId.find(promoEv.vehicleId);
		if(hnIt != gHostedNetToTempId.end()){
			auto htIt = gHostedByTempId.find(hnIt->second);
			if(htIt != gHostedByTempId.end()){
				const HostedAmbientEntity rec = htIt->second;
				EraseHostedRecordByTempId(rec.tempId, false);
				if(rec.kind == NetEntityKind::Vehicle && vPool != nil && rec.poolRef >= 0){
					if(CVehicle *v = vPool->GetAt(rec.poolRef)){
						if(promoEv.driverPlayerId != localPid || !ShouldPreserveLocalVehicleAutopilot(v, false)){
							v->AutoPilot.m_nCarMission = MISSION_NONE;
							v->AutoPilot.m_nTempAction = TEMPACT_NONE;
							v->AutoPilot.m_nCruiseSpeed = 0;
						}
						if(promoEv.driverPlayerId == localPid){
							v->bIsLocked = false;
							v->VehicleCreatedBy = MISSION_VEHICLE;
						}else{
							v->bIsLocked = true;
							// Remote player hijacked our ambient car: remove our local AI driver cleanly
							// (the hijacker plays native SetCarJack and syncs the thrown-out ped to us!).
							RemoveLocalAiDriverCleanly(v);
						}
						gWorldEntities[promoEv.vehicleId] = {
							promoEv.vehicleId, NetEntityKind::Vehicle, rec.poolRef,
							std::clamp(v->m_fHealth, 0.0f, 1000.0f), rec.lastDeadOrWrecked,
							-1, -1, 0, -1, false, ExtractVehicleDamageMask(v), 0, 0, 0, 0
						};
						gVehRefToNetId[rec.poolRef] = promoEv.vehicleId;
					}
				}
			}
		}else if(auto wIt = gWorldEntities.find(promoEv.vehicleId);
		         wIt != gWorldEntities.end() && wIt->second.poolRef >= 0 && vPool != nil){
			if(CVehicle *v = vPool->GetAt(wIt->second.poolRef)){
				if(promoEv.driverPlayerId != localPid || !ShouldPreserveLocalVehicleAutopilot(v, false)){
					v->AutoPilot.m_nCarMission = MISSION_NONE;
					v->AutoPilot.m_nTempAction = TEMPACT_NONE;
					v->AutoPilot.m_nCruiseSpeed = 0;
				}
				if(promoEv.driverPlayerId == localPid){
					v->bIsLocked = false;
					v->VehicleCreatedBy = MISSION_VEHICLE;
				}else{
					RemoveLocalAiDriverCleanly(v);
				}
			}
		}
	}

	VehicleCustodyEvent custEv{};
	while(gClient->PopVehicleCustodyEvent(custEv)){
		if(custEv.custodianPlayerId == localPid){
			int32 ref = -1;
			if(auto wIt = gWorldEntities.find(custEv.vehicleId); wIt != gWorldEntities.end())
				ref = wIt->second.poolRef;
			gCustodianVehicles[custEv.vehicleId] = { custEv.vehicleId, ref, nowMs, 0u };
		}else{
			gCustodianVehicles.erase(custEv.vehicleId);
		}
	}

	// Step active custodian vehicles: stream until grounded & still for >= 400 ms (or 6 s max), then settle.
	for(auto it = gCustodianVehicles.begin(); it != gCustodianVehicles.end(); ){
		CustodianVehicleState &cs = it->second;
		const ManagedNetEntity *me = gClient->FindEntity(cs.vehNetId);
		CVehicle *v = (vPool != nil && cs.poolRef >= 0) ? vPool->GetAt(cs.poolRef) : FindSyncedVehicleByNetId(cs.vehNetId);
		if(me == nullptr || me->custodianPlayerId != localPid){
			it = gCustodianVehicles.erase(it);
			continue;
		}
		if(v != nil && localPed != nil && v->pDriver == localPed){
			it = gCustodianVehicles.erase(it);
			continue;
		}
		if(v == nil || v->GetStatus() == STATUS_WRECKED || v->bRenderScorched){
			gClient->SendVehicleSettled(cs.vehNetId);
			it = gCustodianVehicles.erase(it);
			continue;
		}
		const float linSpd = v->GetMoveSpeed().Magnitude() * 50.0f;
		const float angSpd = v->GetTurnSpeed().Magnitude() * 50.0f;
		const bool isStill = (linSpd < 0.15f && angSpd < 0.15f);
		if(isStill){
			if(cs.stillSinceMs == 0u)
				cs.stillSinceMs = nowMs;
		}else{
			cs.stillSinceMs = 0u;
		}
		const bool settled = (cs.stillSinceMs != 0u && (nowMs - cs.stillSinceMs) >= 400u) ||
		                     ((nowMs - cs.startedMs) >= 6000u);
		if(settled){
			NetVehicleSnapshot restSnap{};
			restSnap.entityId = cs.vehNetId;
			restSnap.leaseEpoch = me->leaseEpoch;
			restSnap.modelId = me->modelId;
			restSnap.tickSeq = gLocalRigSeq;
			const CVector p = v->GetPosition();
			restSnap.position = { p.x, p.y, p.z };
			restSnap.orientation = MatrixToQuat(v->GetMatrix());
			restSnap.linearVel = {};
			restSnap.angularVel = {};
			restSnap.health = static_cast<uint16_t>(std::clamp(v->m_fHealth, 0.0f, 1000.0f));
			restSnap.flags = NetVehicleSnapshot::PackFlags(
				0u, v->m_bSirenOrAlarm != 0, false, v->bLightsOn != 0, false, false, false);
			restSnap.damageMask = ExtractVehicleDamageMask(v);
			gClient->SendVehicleSnapshot(restSnap);
			gClient->SendVehicleSettled(cs.vehNetId);
			if(v->pDriver == nil && v->GetStatus() == STATUS_PHYSICS)
				v->SetStatus(STATUS_ABANDONED);
			it = gCustodianVehicles.erase(it);
			continue;
		}
		++it;
	}

	PedSpeechNotification speechEv{};
	while(gClient->PopPedSpeechEvent(speechEv)){
		CPed *speaker = nil;
		if(speechEv.entityId == kInvalidEntityId){
			auto rIt = gRemoteProxies.find(speechEv.speakerPlayerId);
			if(rIt != gRemoteProxies.end())
				speaker = ResolveAvatarProxyPed(rIt->second);
		}else if(pPool != nil){
			auto wIt = gWorldEntities.find(speechEv.entityId);
			if(wIt != gWorldEntities.end()){
				if(wIt->second.kind == NetEntityKind::AmbientPed && wIt->second.poolRef >= 0)
					speaker = pPool->GetAt(wIt->second.poolRef);
				else if(wIt->second.kind == NetEntityKind::Vehicle && wIt->second.driverPoolRef >= 0)
					speaker = pPool->GetAt(wIt->second.driverPoolRef);
			}
		}
		if(speaker != nil && speaker->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised()){
			ScopedSpeechReplayGuard replayGuard;
			DMAudio.SetEntityStatus(speaker->m_audioEntityId, TRUE);
			speaker->Say(speechEv.soundId);
		}
	}

	// 4b. Drain Pay'n'Spray resprays & street Police Bribe / Health / Armour pickups.
	ResprayNotification resprayEv{};
	while(gClient->PopResprayEvent(resprayEv)){
		if(CVehicle *rv = FindSyncedVehicleByNetId(resprayEv.vehicleId)){
			ScopedAuthorizedReplicaDamageGuard authGuard;
			if(rv->IsCar()){
				CAutomobile *car = static_cast<CAutomobile *>(rv);
				ApplyVehicleVisualAppearance(car, resprayEv.colour1, resprayEv.colour2);
				car->m_fFireBlowUpTimer = 0.0f;
				car->Fix();
			}
			rv->m_fHealth = 1000.0f;
			if(auto wIt = gWorldEntities.find(resprayEv.vehicleId); wIt != gWorldEntities.end()){
				wIt->second.lastSyncedHealth = 1000.0f;
				wIt->second.appliedDamageMask = 0u;
			}
		}
		const bool clearOurStars =
			(gClient->ServerManifest().wanted == WantedPolicy::SharedCoop) ||
			(gClient->LocalVehicleId() != kInvalidEntityId && gClient->LocalVehicleId() == resprayEv.vehicleId);
		if(clearOurStars && localPed != nil && localPed->m_pWanted != nil &&
		   resprayEv.payerPlayerId != localPid){
			if(localPed->m_pWanted->GetWantedLevel() > 0){
				localPed->m_pWanted->SetWantedLevel(0);
				localPed->m_pWanted->ResetPolicePursuit();
				gLastAppliedWantedStars = 0;
				gOwnEarnedWantedStars = 0;
				gLocalWantedBorrowed = false;
				ArmAllWantedPeerHolds(0u, nowMs);
				const CVector lp = localPed->GetPosition();
				CWorld::CallOffChaseForArea(lp.x - 120.0f, lp.y - 120.0f, lp.x + 120.0f, lp.y + 120.0f);
				PushNetPager("PAY 'N' SPRAY - WANTED CLEARED");
			}
		}
	}

	PickupTakenNotification pickupEv{};
	while(gClient->PopPickupTakenEvent(pickupEv)){
		if(pickupEv.collectorPlayerId == localPid)
			continue;
		if(pickupEv.kind == SharedPickupKind::DroppedWeapon){
			// Phase V3-10: Spawn a lootable temporary weapon pickup where a peer died.
			const eWeaponType droppedWt = CPickups::WeaponForModel(static_cast<int32>(pickupEv.modelIndex));
			if(droppedWt >= WEAPONTYPE_BASEBALLBAT && droppedWt <= WEAPONTYPE_FLAMETHROWER){
				const CVector dropPos = ClampToSafeWorldSectorBounds(pickupEv.position);
				CPickups::GenerateNewOne_WeaponType(
					dropPos, droppedWt, PICKUP_ONCE_TIMEOUT,
					std::max<uint16_t>(1u, pickupEv.quantity));
			}
			continue;
		}
		if(pickupEv.pickupId != 0xFFu){
			gPickups.MarkPickupClaimedById(pickupEv.pickupId, nowMs);
		}else{
			for(const auto &slot : gPickups.Slots()){
				if(slot.available)
					gPickups.TryClaimPickup(slot.pickupId, pickupEv.position, nowMs);
			}
		}
		const int16 wantModel = (pickupEv.modelIndex != 0u)
			? static_cast<int16>(pickupEv.modelIndex)
			: ((pickupEv.kind == SharedPickupKind::PoliceBribe) ? MI_PICKUP_BRIBE :
			  ((pickupEv.kind == SharedPickupKind::Health) ? MI_PICKUP_HEALTH :
			  ((pickupEv.kind == SharedPickupKind::Armour) ? MI_PICKUP_BODYARMOUR :
			  ((pickupEv.kind == SharedPickupKind::HiddenPackage) ? MI_COLLECTABLE1 : 0))));
		// In Story Co-op, Lead removes & accounts for Hidden Packages authoritatively via
		// CoopObjectiveTrigger(MissionPickupCollected) in StepStoryCoopRuntime; do NOT delete
		// pk.m_pObject early here before StepStoryCoopRuntime runs on the same tick!
		const bool deferHiddenPackageToStoryLead =
			(pickupEv.kind == SharedPickupKind::HiddenPackage &&
			 gClient->ServerManifest().mode == GameModeId::StoryCoop &&
			 gClient->IsLocalScriptLead());
		if(wantModel != 0 && !deferHiddenPackageToStoryLead){
			for(int32 i = 0; i < NUMPICKUPS; ++i){
				CPickup &pk = CPickups::aPickUps[i];
				if(pk.m_bRemoved || pk.m_pObject == nil || pk.m_eModelIndex != wantModel)
					continue;
				const CVector op = pk.m_pObject->GetPosition();
				const float dx = op.x - pickupEv.position.x;
				const float dy = op.y - pickupEv.position.y;
				const float dz = op.z - pickupEv.position.z;
				if(dx * dx + dy * dy <= 2.5f * 2.5f && std::fabs(dz) <= 2.5f){
					CWorld::Remove(pk.m_pObject);
					delete pk.m_pObject;
					pk.m_pObject = nil;
					pk.m_bRemoved = true;
					const uint32 respawnMs =
						(wantModel == MI_PICKUP_BRIBE) ? 300000u :
						((pickupEv.kind == SharedPickupKind::Weapon ||
						  pickupEv.kind == SharedPickupKind::HiddenPackage) ? 720000u : 30000u);
					pk.m_nTimer = CTimer::GetTimeInMilliseconds() + respawnMs;
					break;
				}
			}
		}
		if(pickupEv.kind == SharedPickupKind::HiddenPackage &&
		   gClient->ServerManifest().mode == GameModeId::FreeRoamCoop){
			CWorld::Players[0].m_nMoney += 1000;
			char pkgMsg[72];
			std::snprintf(pkgMsg, sizeof(pkgMsg), "HIDDEN PACKAGE FOUND BY P%u (+$1000)",
			              unsigned(pickupEv.collectorPlayerId));
			PushNetPager(pkgMsg);
			ShowModeHudBanner(pkgMsg, 2200u, SOUND_CLOCK_TICK);
		}
		if(pickupEv.kind == SharedPickupKind::PoliceBribe && localPed != nil && localPed->m_pWanted != nil){
			bool shareDrop = (gClient->ServerManifest().wanted == WantedPolicy::SharedCoop);
			if(!shareDrop && gClient->LocalVehicleId() != kInvalidEntityId){
				if(auto rIt = gRemoteProxies.find(pickupEv.collectorPlayerId); rIt != gRemoteProxies.end()){
					if(rIt->second.lastSampled.inVehicle &&
					   rIt->second.lastSampled.vehicleNetId == gClient->LocalVehicleId())
						shareDrop = true;
				}
			}
			const int32 curLvl = localPed->m_pWanted->GetWantedLevel();
			if(shareDrop && curLvl > 0){
				const uint8_t newLvl = static_cast<uint8_t>(std::max<int32>(0, curLvl - 1));
				localPed->m_pWanted->SetWantedLevel(newLvl);
				gLastAppliedWantedStars = newLvl;
				gOwnEarnedWantedStars = std::min<uint8_t>(gOwnEarnedWantedStars, newLvl);
				ArmAllWantedPeerHolds(newLvl, nowMs);
				PushNetPager("POLICE BRIBE COLLECTED (-1 STAR)");
			}
		}
	}

	// 4c. CopHandover (30 m / 25 m rule, 10 s cooldown) at 2 Hz: hand over nearby hosted cops &
	//     their police cruisers to a wanted peer so that peer's native CCopPed chases them authentically.
	if(nowMs - gLastCopHandoverScanMs >= 500u && !gRemoteProxies.empty() && localPed != nil && pPool != nil){
		gLastCopHandoverScanMs = nowMs;
		std::vector<CopHandoverPeer> handoverPeers;
		handoverPeers.reserve(gRemoteProxies.size());
		for(const auto &kv : gRemoteProxies){
			CopHandoverPeer hp{};
			hp.playerId = kv.first;
			hp.position = kv.second.lastSampled.rootPos;
			hp.wantedStars = kv.second.lastSampled.WantedStars();
			hp.active = (kv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0;
			handoverPeers.push_back(hp);
		}
		const uint8_t localStars = (localPed->m_pWanted != nil)
			? static_cast<uint8_t>(std::clamp<int>(localPed->m_pWanted->GetWantedLevel(), 0, 6))
			: 0u;
		const CVector lp = localPed->GetPosition();
		const Vec3 hostPos{ lp.x, lp.y, lp.z };

		for(auto &kv : gHostedByTempId){
			HostedAmbientEntity &h = kv.second;
			if(h.kind != NetEntityKind::AmbientPed ||
			   h.pedType != static_cast<uint8_t>(AmbientPedKind::Cop) ||
			   h.netId == kInvalidEntityId || h.poolRef < 0)
				continue;
			CPed *cop = pPool->GetAt(h.poolRef);
			if(cop == nil || cop->DyingOrDead())
				continue;
			const CVector cp = cop->GetPosition();
			const uint8_t targetPid = DecideCopHandoverTarget(
				{ cp.x, cp.y, cp.z }, localPid, localStars, hostPos,
				handoverPeers, h.lastHandoverMs, nowMs);
			if(targetPid == kInvalidPlayerId)
				continue;
			uint16_t cruiserNetId = kInvalidEntityId;
			if(cop->m_pMyVehicle != nil){
				const int32 vRef = CPools::GetVehicleRef(cop->m_pMyVehicle);
				if(auto hvIt = gHostedVehRefToTempId.find(vRef); hvIt != gHostedVehRefToTempId.end()){
					if(auto htIt = gHostedByTempId.find(hvIt->second); htIt != gHostedByTempId.end())
						cruiserNetId = htIt->second.netId;
				}
			}
			if(gClient->SendCopHandover(h.netId, cruiserNetId, targetPid))
				h.lastHandoverMs = nowMs;
		}
	}

	// 5. Liveness sweep on hosted entities & urgent-state change detection.
	std::vector<uint32_t> tempIds;
	tempIds.reserve(gHostedByTempId.size());
	for(const auto &kv : gHostedByTempId)
		tempIds.push_back(kv.first);

	for(uint32_t tid : tempIds){
		auto it = gHostedByTempId.find(tid);
		if(it == gHostedByTempId.end())
			continue;
		HostedAmbientEntity &h = it->second;
		if(h.kind == NetEntityKind::Vehicle){
			CVehicle *v = (vPool != nil && h.poolRef >= 0) ? vPool->GetAt(h.poolRef) : nil;
			if(v == nil || !IsInsideSafeWorldSectorBounds(v->GetPosition())){
				EraseHostedRecordByTempId(tid, true);
				continue;
			}
			// If a player took the wheel (local or remote), hand off out of cruise ambient hosting
			// into gWorldEntities so the 45 Hz driver vehicle pipeline takes over cleanly.
			const ManagedNetEntity *me = (h.netId != kInvalidEntityId) ? gClient->FindEntity(h.netId) : nullptr;
			const bool playerClaimed =
				(localPed != nil && v->pDriver == localPed) ||
				(me != nullptr && (me->isSessionVehicle || me->seatOccupants[0] != kInvalidPlayerId || me->ownerPlayerId != localPid));
			if(playerClaimed && h.netId != kInvalidEntityId){
				const uint16_t nid = h.netId;
				const int32 ref = h.poolRef;
				const bool wasDead = h.lastDeadOrWrecked;
				EraseHostedRecordByTempId(tid, false);
				// Clear AI cruise autopilot immediately so a player-claimed ambient car never drives off
				// driverless, while preserving active mission/cutscene/garage scripted autopilot.
				const bool remoteOwnedNow = (me != nullptr && me->ownerPlayerId != localPid);
				const bool isMissionEnt = (me != nullptr && me->isMissionEntity);
				if(remoteOwnedNow || !ShouldPreserveLocalVehicleAutopilot(v, isMissionEnt)){
					v->AutoPilot.m_nCarMission = MISSION_NONE;
					v->AutoPilot.m_nTempAction = TEMPACT_NONE;
					v->AutoPilot.m_nCruiseSpeed = 0;
				}
				if(me != nullptr && me->ownerPlayerId != localPid){
					v->bIsLocked = true;
					v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
					v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
					RemoveLocalAiDriverCleanly(v);
				}
				gWorldEntities[nid] = {
					nid, NetEntityKind::Vehicle, ref,
					std::clamp(v->m_fHealth, 0.0f, 1000.0f), wasDead,
					-1, -1, 0, -1, false, ExtractVehicleDamageMask(v), 0, 0, 0, 0
				};
				gVehRefToNetId[ref] = nid;
				continue;
			}

			// If the server already despawned this wrecked car (e.g. 65 s safety backstop),
			// reap our local wreck in lockstep so owner and remote clients never diverge.
			if(h.netId != kInvalidEntityId && gClient->FindEntity(h.netId) == nullptr && h.lastDeadOrWrecked){
				EraseHostedRecordByTempId(tid, false);
				ScopedReplicaGuard replicaGuard;
				CWorld::Remove(v);
				delete v;
				continue;
			}
			const bool wreckedNow = (v->GetStatus() == STATUS_WRECKED || v->bRenderScorched || v->m_fHealth <= 0.0f);
			const uint16_t curHp = wreckedNow ? 0u : static_cast<uint16_t>(std::clamp(v->m_fHealth, 0.0f, 1000.0f));
			const bool sirenNow = (v->m_bSirenOrAlarm != 0);
			const bool hornNow = (v->m_nCarHornTimer != 0);
			const uint8_t dmgMask = ExtractVehicleDamageMask(v);
			if(wreckedNow && !h.lastDeadOrWrecked && h.netId != kInvalidEntityId){
				gClient->SendWorldEntityDamage(h.netId, 2000u, 0u);
				const CVector vp = v->GetPosition();
				gClient->SendWorldEffect(
					WorldEffectKind::Explosion, static_cast<uint8_t>(EXPLOSION_CAR), 0u,
					{ vp.x, vp.y, vp.z }, { 0.0f, 0.0f, 1.0f }, 1.0f);
				RecordCarExplosion(vp, nowMs);
				h.urgent = true;
			}
			if(wreckedNow != h.lastDeadOrWrecked || sirenNow != h.lastSiren ||
			   hornNow != h.lastHorn || dmgMask != h.lastDamageMask ||
			   (h.lastHealth > curHp + 15u)){
				h.urgent = true;
			}
			h.lastDeadOrWrecked = wreckedNow;
			h.lastHealth = curHp;
			h.lastSiren = sirenNow;
			h.lastHorn = hornNow;
			h.lastDamageMask = dmgMask;
		}else{
			CPed *p = (pPool != nil && h.poolRef >= 0) ? pPool->GetAt(h.poolRef) : nil;
			if(p == nil || p->IsPlayer() || p->bInVehicle || !IsInsideSafeWorldSectorBounds(p->GetPosition())){
				EraseHostedRecordByTempId(tid, true);
				continue;
			}
			if(h.netId != kInvalidEntityId && gClient->FindEntity(h.netId) == nullptr && h.lastDeadOrWrecked){
				EraseHostedRecordByTempId(tid, false);
				ScopedReplicaGuard replicaGuard;
				CWorld::Remove(p);
				delete p;
				continue;
			}
			const bool deadNow = p->DyingOrDead() || p->m_fHealth <= 0.0f;
			const uint16_t curHp = deadNow ? 0u : static_cast<uint16_t>(std::clamp(p->m_fHealth, 0.0f, 255.0f));
			if(deadNow && !h.lastDeadOrWrecked && h.netId != kInvalidEntityId){
				gClient->SendWorldEntityDamage(h.netId, 200u, 0u);
				h.urgent = true;
			}else if(!deadNow && h.lastDeadOrWrecked && curHp > 0u && h.netId != kInvalidEntityId){
				// Native Paramedic finished CPR and revived this locally hosted ped!
				gClient->SendPedRevived(h.netId, static_cast<uint8_t>(std::min<uint16_t>(255u, curHp)));
				h.urgent = true;
			}
			if(deadNow != h.lastDeadOrWrecked || (h.lastHealth > curHp + 5u))
				h.urgent = true;
			h.lastDeadOrWrecked = deadNow;
			h.lastHealth = curHp;
		}
	}

	// 6. Credit-based round-robin ambient streaming at 12.5 Hz (every 80 ms),
	//    ranked by distance to the NEAREST OTHER PLAYER so close entities stream smoothly
	//    and distant entities take fair turns without saturating Quest Wi-Fi bandwidth.
	if(nowMs - gLastDistributedStreamMs < 80u)
		return;
	gLastDistributedStreamMs = nowMs;

	std::vector<Vec3> otherPlayers;
	otherPlayers.reserve(gRemoteProxies.size());
	for(const auto &kv : gRemoteProxies)
		otherPlayers.push_back(kv.second.lastSampled.rootPos);
	if(otherPlayers.empty())
		return; // Nobody else connected yet: zero ambient upstream bandwidth!

	std::vector<AmbientStreamCandidate> pedCands;
	std::vector<uint32_t> pedCandTemps;
	std::vector<AmbientStreamCandidate> carCands;
	std::vector<uint32_t> carCandTemps;
	pedCands.reserve(gHostedByTempId.size());
	carCands.reserve(gHostedByTempId.size());

	for(const auto &kv : gHostedByTempId){
		const HostedAmbientEntity &h = kv.second;
		if(h.netId == kInvalidEntityId)
			continue;
		if(h.kind == NetEntityKind::Vehicle && vPool != nil){
			CVehicle *v = vPool->GetAt(h.poolRef);
			if(v == nil) continue;
			const CVector vp = v->GetPosition();
			AmbientStreamCandidate c{};
			c.entityId = h.netId;
			c.position = { vp.x, vp.y, vp.z };
			c.credit = h.credit;
			c.neverSent = h.neverSent;
			c.urgentStateChanged = h.urgent;
			c.lowPriority = h.lastDeadOrWrecked && !h.urgent;
			carCands.push_back(c);
			carCandTemps.push_back(h.tempId);
		}else if(h.kind == NetEntityKind::AmbientPed && pPool != nil){
			CPed *p = pPool->GetAt(h.poolRef);
			if(p == nil) continue;
			const CVector pp = p->GetPosition();
			AmbientStreamCandidate c{};
			c.entityId = h.netId;
			c.position = { pp.x, pp.y, pp.z };
			c.credit = h.credit;
			c.neverSent = h.neverSent;
			c.urgentStateChanged = h.urgent;
			c.lowPriority = h.lastDeadOrWrecked && !h.urgent;
			pedCands.push_back(c);
			pedCandTemps.push_back(h.tempId);
		}
	}

	const auto pickedPeds = PickAmbientStreamBatch(pedCands, otherPlayers, 12u);
	const auto pickedCars = PickAmbientStreamBatch(carCands, otherPlayers, 8u);

	for(size_t i = 0; i < pedCands.size(); ++i){
		if(auto it = gHostedByTempId.find(pedCandTemps[i]); it != gHostedByTempId.end()){
			it->second.credit = pedCands[i].credit;
			it->second.neverSent = pedCands[i].neverSent;
			it->second.urgent = pedCands[i].urgentStateChanged;
		}
	}
	for(size_t i = 0; i < carCands.size(); ++i){
		if(auto it = gHostedByTempId.find(carCandTemps[i]); it != gHostedByTempId.end()){
			it->second.credit = carCands[i].credit;
			it->second.neverSent = carCands[i].neverSent;
			it->second.urgent = carCands[i].urgentStateChanged;
		}
	}

	std::vector<NetAmbientPedSnapshot> pedBatch;
	std::vector<NetVehicleSnapshot> carBatch;
	pedBatch.reserve(pickedPeds.size());
	carBatch.reserve(pickedCars.size());

	for(size_t idx : pickedPeds){
		auto it = gHostedByTempId.find(pedCandTemps[idx]);
		if(it == gHostedByTempId.end() || pPool == nil) continue;
		HostedAmbientEntity &h = it->second;
		CPed *p = pPool->GetAt(h.poolRef);
		if(p == nil) continue;
		NetAmbientPedSnapshot ps{};
		ps.entityId = h.netId;
		ps.leaseEpoch = h.leaseEpoch;
		ps.modelId = static_cast<uint16_t>(p->GetModelIndex());
		const CVector pos = p->GetPosition();
		const CVector vel = p->GetMoveSpeed();
		ps.position = { pos.x, pos.y, pos.z };
		ps.velocity = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
		ps.headingRad = p->m_fRotationCur;
		ps.animState = ClassifyPedAnimState(p, nowMs < h.lastHitUntilMs);
		ps.health = h.lastDeadOrWrecked ? 0u : static_cast<uint8_t>(std::clamp(p->m_fHealth, 0.0f, 255.0f));
		const eWeaponType wt = p->GetWeapon()->m_eWeaponType;
		ps.weaponAndFlags = static_cast<uint16_t>(std::clamp<int>(static_cast<int>(wt), 0, 255));
		anim_sync::CaptureLivePedAnimStack(p, ps);
		pedBatch.push_back(ps);
	}

	for(size_t idx : pickedCars){
		auto it = gHostedByTempId.find(carCandTemps[idx]);
		if(it == gHostedByTempId.end() || vPool == nil) continue;
		HostedAmbientEntity &h = it->second;
		CVehicle *v = vPool->GetAt(h.poolRef);
		if(v == nil) continue;
		NetVehicleSnapshot vs{};
		vs.entityId = h.netId;
		vs.leaseEpoch = h.leaseEpoch;
		vs.modelId = static_cast<uint16_t>(v->GetModelIndex());
		vs.tickSeq = gLocalRigSeq;
		const CVector pos = v->GetPosition();
		const CVector vel = v->GetMoveSpeed();
		const CVector ang = v->GetTurnSpeed();
		vs.position = { pos.x, pos.y, pos.z };
		vs.orientation = MatrixToQuat(v->GetMatrix());
		vs.linearVel = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
		vs.angularVel = { ang.x * 50.0f, ang.y * 50.0f, ang.z * 50.0f };
		vs.health = h.lastDeadOrWrecked ? 0u : static_cast<uint16_t>(std::clamp(v->m_fHealth, 0.0f, 1000.0f));
		vs.steerAngle = std::clamp(v->m_fSteerAngle, -1.0f, 1.0f);
		vs.throttleBrake = std::clamp(v->m_fGasPedal - v->m_fBrakePedal, -1.0f, 1.0f);
		const uint16_t drvModel = (v->pDriver != nil && !v->pDriver->IsPlayer())
			? static_cast<uint16_t>(v->pDriver->GetModelIndex())
			: 0u;
		vs.flags = NetVehicleSnapshot::PackFlags(
			drvModel, v->m_bSirenOrAlarm != 0,
			v->pDriver != nil && v->pDriver->DyingOrDead(),
			v->bLightsOn != 0, v->bEngineOn != 0,
			v->m_nCarHornTimer != 0,
			v->m_fBrakePedal > 0.1f || v->bIsHandbrakeOn != 0);
		vs.damageMask = ExtractVehicleDamageMask(v);
		carBatch.push_back(vs);
		SyncOwnedVehicleNpcPassengers(h.netId, v);
	}

	if(!pedBatch.empty() || !carBatch.empty())
		gClient->SendAmbientBatch(pedBatch, carBatch);
}

void SyncWorldEntitiesAndPassengers(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;

	CVehiclePool *vPool = CPools::GetVehiclePool();
	CPedPool *pPool = CPools::GetPedPool();
	const auto &known = gClient->KnownEntities();
	const uint32_t renderServerMs = gClient->EstimatedServerTimeMs(nowMs);
	const float dtSec = std::clamp(CTimer::GetTimeStepInSeconds(), 0.001f, 0.05f);
	CPlayerPed *localPed = FindPlayerPed();
	const uint8_t localWeapon = (localPed != nil)
		? static_cast<uint8_t>(std::clamp<int>(static_cast<int>(localPed->GetWeapon()->m_eWeaponType), 0, 255))
		: 0u;

	// 0. Drain authoritative WorldEntityDamage, EntityInteraction, and SeatTransition events from coordinator.
	WorldEntityDamageEvent dmgEv{};
	while(gClient->PopWorldEntityDamageEvent(dmgEv)){
		// First check if this entity is a locally hosted native ambient ped or car.
		if(auto hnIt = gHostedNetToTempId.find(dmgEv.entityId); hnIt != gHostedNetToTempId.end()){
			auto htIt = gHostedByTempId.find(hnIt->second);
			if(htIt != gHostedByTempId.end()){
				HostedAmbientEntity &h = htIt->second;
				h.urgent = true;
				if(h.kind == NetEntityKind::AmbientPed && pPool != nil && h.poolRef >= 0){
					if(CPed *p = pPool->GetAt(h.poolRef)){
						p->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
						h.lastHealth = dmgEv.remainingHealth;
						// Story Co-op: attribute non-lead mission ped damage to Lead's FindPlayerPed()
						// so main.scm HAS_CHAR_BEEN_DAMAGED_BY_* and IS_CHAR_DEAD fire authentically!
						if(p->CharCreatedBy == MISSION_CHAR && gClient->IsLocalScriptLead() && FindPlayerPed() != nil){
							p->m_pDamageEntity = FindPlayerPed();
							p->m_lastWepDam = static_cast<int8>(std::clamp<int>(dmgEv.weaponType, 0, WEAPONTYPE_FLAMETHROWER));
						}
						if(dmgEv.destroyed && !p->DyingOrDead()){
							const AnimationId dieAnim = (dmgEv.weaponType <= WEAPONTYPE_BASEBALLBAT)
								? ANIM_STD_KO_FRONT
								: ANIM_STD_KO_SHOT_FACE;
							p->SetDie(dieAnim, 4.0f, 1.0f);
							h.lastDeadOrWrecked = true;
						}else if(!dmgEv.destroyed && dmgEv.remainingHealth > 0 &&
						         (p->DyingOrDead() || h.lastDeadOrWrecked)){
							// Paramedic CPR revive arrived from a peer!
							RevivePedCleanlyForMultiplayer(p, static_cast<float>(dmgEv.remainingHealth), true);
							h.lastDeadOrWrecked = false;
						}else if(!dmgEv.destroyed && !p->DyingOrDead()){
							h.lastHitUntilMs = nowMs + 420u;
						}
					}
				}else if(h.kind == NetEntityKind::Vehicle && vPool != nil && h.poolRef >= 0){
					if(CVehicle *v = vPool->GetAt(h.poolRef)){
						v->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
						h.lastHealth = dmgEv.remainingHealth;
						if(!dmgEv.destroyed && v->m_fHealth < 400.0f && v->GetStatus() == STATUS_SIMPLE){
							v->SetStatus(STATUS_PHYSICS);
							CCarCtrl::SwitchVehicleToRealPhysics(v);
						}
						if(dmgEv.destroyed){
							CEntity *culprit = (v->VehicleCreatedBy == MISSION_VEHICLE && gClient->IsLocalScriptLead())
								? static_cast<CEntity *>(FindPlayerPed()) : nil;
							TriggerFullVehicleBlowUp(v, culprit, nowMs);
							h.lastDeadOrWrecked = true;
						}
					}
				}
			}
			continue;
		}
		auto it = gWorldEntities.find(dmgEv.entityId);
		if(it == gWorldEntities.end() || it->second.poolRef < 0)
			continue;
		const bool wasDestroyed = it->second.destroyed;
		it->second.lastSyncedHealth = static_cast<float>(dmgEv.remainingHealth);
		it->second.destroyed = dmgEv.destroyed;
		if(it->second.kind == NetEntityKind::AmbientPed && pPool != nil){
			if(CPed *p = pPool->GetAt(it->second.poolRef)){
				ScopedAuthorizedReplicaDamageGuard authDmgGuard;
				p->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
				if(dmgEv.destroyed && !p->DyingOrDead()){
					p->SetDead();
					p->bFadeOut = false;
					p->m_bloodyFootprintCountOrDeathTime = CTimer::GetTimeInMilliseconds();
					if(RpClump *clump = SafeGetClump(p); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
						if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
							CAnimBlendLink *link = clumpData->link.next;
							while(link != nil){
								CAnimBlendLink *nextLink = link->next;
								CAnimBlendAssociation *a = CAnimBlendAssociation::FromLink(link);
								if(a != nil && !anim_sync::IsDeathOrFloorAnimId(a->animId))
									delete a;
								link = nextLink;
							}
						}
						const AnimationId dieAnim = (dmgEv.weaponType <= WEAPONTYPE_BASEBALLBAT)
							? ANIM_STD_KO_FRONT
							: ANIM_STD_KO_SHOT_FACE;
						if(CAnimBlendAssociation *assoc = CAnimManager::AddAnimation(clump, ASSOCGRP_STD, dieAnim)){
							assoc->blendAmount = 1.0f;
							assoc->blendDelta = 0.0f;
							assoc->speed = 1.0f;
							assoc->flags |= ASSOC_RUNNING;
							assoc->flags &= ~(ASSOC_REPEAT | ASSOC_FADEOUTWHENDONE);
						}
						RpAnimBlendClumpUpdateAnimations(clump, 0.001f);
					}
				}else if(!dmgEv.destroyed && (wasDestroyed || p->DyingOrDead()) && dmgEv.remainingHealth > 0){
					// Paramedic CPR revive!
					RevivePedCleanlyForMultiplayer(p, static_cast<float>(dmgEv.remainingHealth), false);
					it->second.lastAnimId = -1;
				}
			}
		}else if(it->second.kind == NetEntityKind::Vehicle && vPool != nil){
			if(CVehicle *v = vPool->GetAt(it->second.poolRef)){
				ScopedAuthorizedReplicaDamageGuard authDmgGuard;
				v->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
				if(dmgEv.destroyed){
					TriggerFullVehicleBlowUp(v, nil, nowMs);
					if(const ManagedNetEntity *me = gClient->FindEntity(dmgEv.entityId);
					   me != nullptr && me->ownerPlayerId != gClient->LocalPlayerId()){
						// Remote wreck lifetime is controlled strictly by the owner's EntityDespawn
						// so the wreck disappears at the exact same moment on all clients.
						v->m_nTimeOfDeath = 0;
					}
				}
			}
		}
	}

	EntityInteractionNotification cliInterEv{};
	while(gClient->PopEntityInteractionEvent(cliInterEv)){
		if(auto hnIt = gHostedNetToTempId.find(cliInterEv.entityId); hnIt != gHostedNetToTempId.end()){
			auto htIt = gHostedByTempId.find(hnIt->second);
			if(htIt != gHostedByTempId.end()){
				HostedAmbientEntity &h = htIt->second;
				h.urgent = true;
				if(h.kind == NetEntityKind::AmbientPed && pPool != nil && h.poolRef >= 0){
					if(CPed *p = pPool->GetAt(h.poolRef)){
						ApplyAuthoritativePedInteraction(p, cliInterEv);
						h.lastHitUntilMs = nowMs + 420u;
					}
				}else if(h.kind == NetEntityKind::Vehicle &&
				         cliInterEv.kind == EntityInteractionKind::VehicleRam && vPool != nil && h.poolRef >= 0){
					if(CVehicle *v = vPool->GetAt(h.poolRef)){
						if(!v->GetIsStatic() && v->GetStatus() != STATUS_WRECKED){
							const float imp = std::clamp(cliInterEv.intensity * 0.0085f, 0.02f, 0.14f);
							v->m_vecMoveSpeed.x += cliInterEv.impulseDir.x * imp;
							v->m_vecMoveSpeed.y += cliInterEv.impulseDir.y * imp;
						}
					}
				}
			}
			continue;
		}
		auto it = gWorldEntities.find(cliInterEv.entityId);
		const ManagedNetEntity *me = gClient->FindEntity(cliInterEv.entityId);
		if(it != gWorldEntities.end() && me != nullptr &&
		   me->ownerPlayerId == gClient->LocalPlayerId() &&
		   it->second.poolRef >= 0){
			if(it->second.kind == NetEntityKind::AmbientPed && pPool != nil){
				if(CPed *p = pPool->GetAt(it->second.poolRef))
					ApplyAuthoritativePedInteraction(p, cliInterEv);
			}else if(it->second.kind == NetEntityKind::Vehicle &&
			         cliInterEv.kind == EntityInteractionKind::VehicleRam && vPool != nil){
				if(CVehicle *v = vPool->GetAt(it->second.poolRef)){
					if(!v->GetIsStatic() && v->GetStatus() != STATUS_WRECKED){
						const float imp = std::clamp(cliInterEv.intensity * 0.0085f, 0.02f, 0.14f);
						v->m_vecMoveSpeed.x += cliInterEv.impulseDir.x * imp;
						v->m_vecMoveSpeed.y += cliInterEv.impulseDir.y * imp;
					}
				}
			}
		}
	}

	const auto &seatEvs = gClient->ReceivedSeatEvents();
	while(gProcessedSeatEvents < seatEvs.size()){
		const SeatTransitionEvent &sev = seatEvs[gProcessedSeatEvents++];
		if(sev.claimantPlayerId == gClient->LocalPlayerId()){
			if(sev.granted && sev.assignedSeat < 4){
				gSeatGrantedAtMs = nowMs;
				if(sev.vehicleId == gOptimisticHijackVehId)
					gOptimisticHijackVehId = kInvalidEntityId;
			}else if(!sev.granted && sev.vehicleId == gOptimisticHijackVehId){
				gOptimisticHijackVehId = kInvalidEntityId;
				if(localPed != nil && localPed->m_pMyVehicle != nil){
					auto it = gVehRefToNetId.find(CPools::GetVehicleRef(localPed->m_pMyVehicle));
					if(it != gVehRefToNetId.end() && it->second == sev.vehicleId)
						DetachLocalPlayerFromVehicle(localPed);
				}
			}
		}
	}
	if(gOptimisticHijackVehId != kInvalidEntityId && nowMs >= gOptimisticHijackUntilMs)
		gOptimisticHijackVehId = kInvalidEntityId;

	// 1. Remove local proxies whose NetEntityId was despawned by the coordinator.
	auto destroyProxyDriver = [&](SyncedWorldEntityProxy &sp) {
		if(sp.driverPoolRef >= 0 && pPool != nil){
			ScopedReplicaGuard replicaGuard;
			if(CPed *dp = pPool->GetAt(sp.driverPoolRef)){
				CWorld::Remove(dp);
				delete dp;
			}
		}
		sp.driverPoolRef = -1;
		sp.driverModelId = 0;
		sp.driverLastAnimId = -1;
		if(pPool != nil){
			ScopedReplicaGuard replicaGuard;
			for(int s = 0; s < 3; ++s){
				if(sp.passengerPoolRefs[s] >= 0){
					if(CPed *pp = pPool->GetAt(sp.passengerPoolRefs[s])){
						CWorld::Remove(pp);
						delete pp;
					}
					sp.passengerPoolRefs[s] = -1;
					sp.passengerModelIds[s] = 0u;
					sp.passengerLastAnimIds[s] = -1;
				}
			}
		}
	};

	// 1b. Hook standard button car entry (not just VR door grab) for 0 ms optimistic hijack & clean exit release.
	// Note: in GTA III, CPed::m_pMyVehicle persists after exiting a car until death/respawn, so we MUST gate on
	// bInVehicle / EnteringCar / entry states rather than checking m_pMyVehicle != nil alone.
	if(localPed != nil && !IsLocalPlayerPassenger()){
		const bool activelyEnteringOrInCar =
			localPed->bInVehicle || localPed->EnteringCar() ||
			localPed->m_nPedState == PED_ENTER_CAR || localPed->m_nPedState == PED_CARJACK ||
			localPed->m_nPedState == PED_OPEN_DOOR || localPed->m_nPedState == PED_DRIVING;
		const bool exitingCar = (localPed->m_nPedState == PED_EXIT_CAR);
		CVehicle *enterVeh = nil;
		if(activelyEnteringOrInCar && !exitingCar && localPed->m_pMyVehicle != nil){
			enterVeh = localPed->m_pMyVehicle;
		}else if((localPed->EnteringCar() || localPed->m_nPedState == PED_SEEK_CAR ||
		          localPed->m_nPedState == PED_ENTER_CAR || localPed->m_nPedState == PED_CARJACK ||
		          localPed->m_nPedState == PED_OPEN_DOOR) &&
		         !exitingCar &&
		         localPed->m_pSeekTarget != nil && localPed->m_pSeekTarget->IsVehicle()){
			enterVeh = static_cast<CVehicle *>(localPed->m_pSeekTarget);
		}
		if(enterVeh != nil){
			const int32 ref = CPools::GetVehicleRef(enterVeh);
			auto vIt = gVehRefToNetId.find(ref);
			if(vIt != gVehRefToNetId.end()){
				const uint16_t netId = vIt->second;
				const ManagedNetEntity *me = gClient->FindEntity(netId);
				if(me != nullptr &&
				   gClient->LocalVehicleId() != netId && gOptimisticHijackVehId != netId){
					// In Co-op/Team modes, if a friendly teammate is already driving this car, automatically
					// board as a passenger (seat 1..3) instead of trying to carjack our own teammate!
					const uint8_t curDriver = me->seatOccupants[0];
					bool friendlyDriver = false;
					if(curDriver != kInvalidPlayerId && curDriver != gClient->LocalPlayerId()){
						auto rIt = gRemoteProxies.find(curDriver);
						if(rIt != gRemoteProxies.end()){
							friendlyDriver = ShouldAutoBoardFriendlyPassenger(
								IsTeamGameMode(gClient->ServerManifest().mode),
								gClient->LocalTeamId(), rIt->second.teamId, true);
						}
					}
					if(friendlyDriver){
						const uint8_t maxSeats = MaxTotalSeatsForVehicle(enterVeh);
						uint8_t openSeat = 7u;
						for(uint8_t s = 1u; s < maxSeats; ++s){
							if(me->seatOccupants[s] == kInvalidPlayerId && !me->IsSeatBlockedByNpc(s)){
								openSeat = s;
								break;
							}
						}
						if(localPed->EnteringCar())
							localPed->QuitEnteringCar();
						localPed->ClearObjective();
						localPed->SetPedState(PED_IDLE);
						localPed->SetMoveState(PEDMOVE_STILL);
						if(openSeat < maxSeats){
							gClient->RequestVehicleSeat(netId, openSeat, maxSeats);
							PushNetPager("BOARDING TEAMMATE VEHICLE (PASSENGER)");
						}else{
							ShowModeHudBanner("VEHICLE FULL - MISSION CREW", 1800u, SOUND_FRONTEND_FAIL);
						}
					}else{
						gOptimisticHijackVehId = netId;
						gOptimisticHijackUntilMs = nowMs + 750u;
						gClient->RequestVehicleSeat(netId, 0, MaxTotalSeatsForVehicle(enterVeh));
						auto wIt = gWorldEntities.find(netId);
						if(wIt != gWorldEntities.end()){
							SetEntityKinematicMode(enterVeh, false, wIt->second.isKinematic);
							if(me->ownerPlayerId != gClient->LocalPlayerId() ||
							   !ShouldPreserveLocalVehicleAutopilot(enterVeh, me->isMissionEntity)){
								enterVeh->AutoPilot.m_nCarMission = MISSION_NONE;
								enterVeh->AutoPilot.m_nTempAction = TEMPACT_NONE;
								enterVeh->AutoPilot.m_nCruiseSpeed = 0;
							}
							if(me->ownerPlayerId != gClient->LocalPlayerId()){
								enterVeh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
								enterVeh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
							}
							if(wIt->second.driverPoolRef >= 0)
								PromoteProxyDriverForLocalCarjack(enterVeh, wIt->second);
						}
					}
				}
			}
		}else if(gClient->LocalVehicleId() != kInvalidEntityId &&
		         gClient->LocalVehicleSeat() == 0 &&
		         (nowMs - gSeatGrantedAtMs >= 350u) &&
		         (!activelyEnteringOrInCar || exitingCar)){
			gClient->RequestLeaveVehicleSeat(gClient->LocalVehicleId());
		}
	}

	for(auto it = gWorldEntities.begin(); it != gWorldEntities.end(); ){
		if(known.find(it->first) == known.end()){
			ScopedReplicaGuard replicaGuard;
			destroyProxyDriver(it->second);
			if(it->second.kind == NetEntityKind::Vehicle && vPool && it->second.poolRef >= 0){
				gVehRefToNetId.erase(it->second.poolRef);
				if(CVehicle *v = vPool->GetAt(it->second.poolRef)){
					if(localPed != nil && (localPed->m_pSeekTarget == v || localPed->m_pMyVehicle == v)){
						if(localPed->EnteringCar())
							localPed->QuitEnteringCar();
						localPed->ClearObjective();
					}
					CWorld::Remove(v);
					delete v;
				}
			}else if(it->second.kind == NetEntityKind::AmbientPed && pPool && it->second.poolRef >= 0){
				if(CPed *p = pPool->GetAt(it->second.poolRef)){
					CWorld::Remove(p);
					delete p;
				}
			}
			it = gWorldEntities.erase(it);
		}else{
			++it;
		}
	}

	// 2. Materialize & apply snapshots for remote-owned entities (with 160m build / 200m drop hysteresis),
	//    rebuild unbuilt-spot collision guards, and stream owned session vehicles.
	gUnbuiltCarSpots.clear();
	gUnbuiltPedSpots.clear();
	const CVector anchorCenter =
		(CCutsceneMgr::IsRunning() || gLocalApplyingScriptedCam)
			? TheCamera.GetPosition()
			: FindPlayerCentreOfWorld(CWorld::PlayerInFocus);
	std::vector<NetAmbientPedSnapshot> ownedCruisePeds;
	std::vector<NetVehicleSnapshot> ownedCruiseCars;
	std::vector<uint16_t> entitiesToRelease;
	const bool sendAmbientTick = (nowMs - gLastAmbientSendMs) >= 125u; // 8 Hz cruise sync
	if(sendAmbientTick)
		gLastAmbientSendMs = nowMs;
	const bool sendDriverVehTick = (nowMs - gLastDriverVehSendMs) >= 22u; // ~45 Hz driver vehicle relay
	if(sendDriverVehTick)
		gLastDriverVehSendMs = nowMs;

	for(const auto &kv : known){
		const ManagedNetEntity &ent = kv.second;
		if(gHostedNetToTempId.count(ent.entityId) ||
		   gBridgedHostNetToVehRef.count(ent.entityId) || gBridgedHostNetToPedRef.count(ent.entityId))
			continue; // Already backed by a live locally hosted native GTA III entity

		auto pIt = gWorldEntities.find(ent.entityId);
		const bool remoteOwned = (ent.ownerPlayerId != gClient->LocalPlayerId());
		const bool localPinVeh = (ent.kind == NetEntityKind::Vehicle) &&
			(ent.entityId == gClient->LocalVehicleId() || ent.entityId == gOptimisticHijackVehId);

		// V3 160 m Build / 200 m Drop Hysteresis:
		// Keep distant remote replicas unbuilt so local CCarCtrl::NumRandomCars & CPopulation::ms_nTotalPeds
		// stay free for full native street density on our own island, while recording unbuilt spots up to 300 m.
		if(remoteOwned && !localPinVeh){
			Vec3 checkPos = ent.position;
			if(ent.kind == NetEntityKind::Vehicle){
				NetVehicleSnapshot latestVs{};
				if(gClient->GetVehicleSnapshot(ent.entityId, latestVs))
					checkPos = latestVs.position;
			}else if(ent.kind == NetEntityKind::AmbientPed){
				NetAmbientPedSnapshot latestPs{};
				if(gClient->GetAmbientPedSnapshot(ent.entityId, latestPs))
					checkPos = latestPs.position;
			}
			const bool wasBuilt = (pIt != gWorldEntities.end() && pIt->second.poolRef >= 0);
			const float dx = checkPos.x - anchorCenter.x;
			const float dy = checkPos.y - anchorCenter.y;
			const bool inRange = ent.isMissionEntity
				? (dx * dx + dy * dy <= 420.0f * 420.0f)
				: ReplicaInRange(wasBuilt, dx, dy);
			if(!inRange){
				if(wasBuilt){
					ScopedReplicaGuard replicaGuard;
					destroyProxyDriver(pIt->second);
					if(pIt->second.kind == NetEntityKind::Vehicle && vPool != nil){
						gVehRefToNetId.erase(pIt->second.poolRef);
						if(CVehicle *v = vPool->GetAt(pIt->second.poolRef)){
							if(localPed != nil && (localPed->m_pSeekTarget == v || localPed->m_pMyVehicle == v)){
								if(localPed->EnteringCar())
									localPed->QuitEnteringCar();
								localPed->ClearObjective();
							}
							CWorld::Remove(v);
							delete v;
						}
					}else if(pIt->second.kind == NetEntityKind::AmbientPed && pPool != nil){
						if(CPed *p = pPool->GetAt(pIt->second.poolRef)){
							CWorld::Remove(p);
							delete p;
						}
					}
					gWorldEntities.erase(pIt);
				}
				const bool isVeh = (ent.kind == NetEntityKind::Vehicle);
				if(UnbuiltWorthNoting(isVeh, dx, dy)){
					if(isVeh && gUnbuiltCarSpots.size() < kMaxUnbuiltNotedSpots)
						gUnbuiltCarSpots.push_back(checkPos);
					else if(!isVeh && gUnbuiltPedSpots.size() < kMaxUnbuiltNotedSpots)
						gUnbuiltPedSpots.push_back(checkPos);
				}
				continue;
			}
		}

		if(ent.kind == NetEntityKind::Vehicle && vPool){
			CVehicle *veh = nullptr;
			if(pIt != gWorldEntities.end() && pIt->second.poolRef >= 0)
				veh = vPool->GetAt(pIt->second.poolRef);
			if(veh == nil){
				// If WE own this vehicle on the server, our native GTA III engine already reaped it
				// (e.g. after 60 s wrecked or pool cleanup). Defer release until after iterating `known`
				// so ReleaseAmbientEntity() never invalidates the active unordered_map iterator!
				if(!remoteOwned){
					entitiesToRelease.push_back(ent.entityId);
					if(pIt != gWorldEntities.end())
						gWorldEntities.erase(pIt);
					continue;
				}
				veh = SpawnSyncedVehicle(ent.modelId, ent.position, ent.colour1, ent.colour2, ent.extra0, ent.extra1, !ent.isSessionVehicle);
				if(veh != nil){
					const int32 ref = CPools::GetVehicleRef(veh);
					gWorldEntities[ent.entityId] = { ent.entityId, NetEntityKind::Vehicle, ref, float(ent.health), ent.destroyed, -1, -1, 0, -1, false, 0, 0, 0 };
					gVehRefToNetId[ref] = ent.entityId;
					if(ent.destroyed){
						TriggerFullVehicleBlowUp(veh, nil, nowMs);
						veh->m_nTimeOfDeath = 0;
					}
				}
			}
			if(veh != nil){
				auto &proxy = gWorldEntities[ent.entityId];
				if(ent.ownerPlayerId == gClient->LocalPlayerId()){
					proxy.hasPendingPostPhysicsPose = false;
					if(gOptimisticHijackVehId == ent.entityId)
						gOptimisticHijackVehId = kInvalidEntityId;
					SetEntityKinematicMode(veh, false, proxy.isKinematic);
					const bool isCustodian = (ent.custodianPlayerId == gClient->LocalPlayerId()) ||
						(gCustodianVehicles.find(ent.entityId) != gCustodianVehicles.end());
					if(ent.isSessionVehicle || ent.seatOccupants[0] != kInvalidPlayerId || isCustodian ||
					   (localPed != nil && veh->pDriver == localPed)){
						if(!ShouldPreserveLocalVehicleAutopilot(veh, ent.isMissionEntity)){
							veh->AutoPilot.m_nCarMission = MISSION_NONE;
							veh->AutoPilot.m_nTempAction = TEMPACT_NONE;
							veh->AutoPilot.m_nCruiseSpeed = 0;
							if(veh->pDriver == nil && !isCustodian && veh->GetStatus() == STATUS_PHYSICS)
								veh->SetStatus(STATUS_ABANDONED);
						}
					}
					if(proxy.driverPoolRef >= 0)
						destroyProxyDriver(proxy);
					NetVehicleSnapshot vs{};
					vs.entityId = ent.entityId;
					vs.leaseEpoch = ent.leaseEpoch;
					vs.modelId = ent.modelId;
					vs.tickSeq = gLocalRigSeq;
					const CVector p = veh->GetPosition();
					const CVector v = veh->GetMoveSpeed();
					const CVector ang = veh->GetTurnSpeed();
					vs.position = { p.x, p.y, p.z };
					vs.orientation = MatrixToQuat(veh->GetMatrix());
					vs.linearVel = { v.x * 50.0f, v.y * 50.0f, v.z * 50.0f };
					vs.angularVel = { ang.x * 50.0f, ang.y * 50.0f, ang.z * 50.0f };
					vs.health = (veh->GetStatus() == STATUS_WRECKED || veh->bRenderScorched || veh->m_fHealth <= 0.0f)
						? 0u
						: static_cast<uint16_t>(std::clamp(veh->m_fHealth, 0.0f, 1000.0f));
					if(vs.health == 0u && !proxy.destroyed){
						proxy.destroyed = true;
						gClient->SendWorldEntityDamage(ent.entityId, 2000u, localWeapon);
						const CVector vp = veh->GetPosition();
						gClient->SendWorldEffect(
							WorldEffectKind::Explosion, static_cast<uint8_t>(EXPLOSION_CAR), 0u,
							{ vp.x, vp.y, vp.z }, { 0.0f, 0.0f, 1.0f }, 1.0f);
						RecordCarExplosion(vp, nowMs);
					}
					vs.steerAngle = std::clamp(veh->m_fSteerAngle, -1.0f, 1.0f);
					vs.throttleBrake = std::clamp(veh->m_fGasPedal - veh->m_fBrakePedal, -1.0f, 1.0f);
					const uint16_t drvModel = (veh->pDriver != nil && !veh->pDriver->IsPlayer())
						? static_cast<uint16_t>(veh->pDriver->GetModelIndex())
						: 0u;
					vs.flags = NetVehicleSnapshot::PackFlags(
						drvModel, veh->m_bSirenOrAlarm != 0,
						veh->pDriver != nil && veh->pDriver->DyingOrDead(),
						veh->bLightsOn != 0, veh->bEngineOn != 0,
						veh->m_nCarHornTimer != 0,
						veh->m_fBrakePedal > 0.1f || veh->bIsHandbrakeOn != 0);
					vs.damageMask = ExtractVehicleDamageMask(veh);
					proxy.lastSyncedHealth = static_cast<float>(vs.health);
					const bool highRateDriverVeh = (ent.tier == OwnershipTier::PromotedActive) ||
						(ent.seatOccupants[0] == gClient->LocalPlayerId()) ||
						(ent.custodianPlayerId == gClient->LocalPlayerId()) ||
						(gCustodianVehicles.find(ent.entityId) != gCustodianVehicles.end()) ||
						(localPed != nil && veh->pDriver == localPed);
					if(highRateDriverVeh){
						if(sendDriverVehTick)
							gClient->SendVehicleSnapshot(vs);
					}else if(sendAmbientTick){
						ownedCruiseCars.push_back(vs);
					}
					SyncOwnedVehicleNpcPassengers(ent.entityId, veh);
					// Player-to-player vehicle ramming reconciliation: when our driven car impacts another
					// player-driven vehicle at closing speed > 3.5 m/s, forward a VehicleRam impulse.
					if(localPed != nil && veh->pDriver == localPed && (nowMs - gLastVehRamSendMs) >= 280u){
						const CVector myVel = veh->GetMoveSpeed() * 50.0f;
						const float mySpeed = std::hypot(myVel.x, myVel.y);
						if(mySpeed > 3.5f){
							for(const auto &okv : known){
								const ManagedNetEntity &oEnt = okv.second;
								if(oEnt.entityId == ent.entityId || oEnt.kind != NetEntityKind::Vehicle ||
								   oEnt.destroyed || oEnt.ownerPlayerId == gClient->LocalPlayerId() ||
								   oEnt.seatOccupants[0] == kInvalidPlayerId)
									continue;
								auto oIt = gWorldEntities.find(oEnt.entityId);
								if(oIt == gWorldEntities.end() || oIt->second.poolRef < 0)
									continue;
								CVehicle *oVeh = vPool->GetAt(oIt->second.poolRef);
								if(oVeh == nil) continue;
								const CVector op = oVeh->GetPosition();
								const float rdx = op.x - p.x;
								const float rdy = op.y - p.y;
								const float rdz = op.z - p.z;
								const float dist2 = rdx * rdx + rdy * rdy;
								if(dist2 <= 3.6f * 3.6f && std::fabs(rdz) < 2.2f){
									const float dist = std::max(0.05f, std::sqrt(dist2));
									const Vec3 dir{ rdx / dist, rdy / dist, 0.0f };
									const CVector oVel = oVeh->GetMoveSpeed() * 50.0f;
									const float closing = (myVel.x - oVel.x) * dir.x + (myVel.y - oVel.y) * dir.y;
									if(closing > 3.5f){
										gClient->SendEntityInteraction(
											oEnt.entityId, EntityInteractionKind::VehicleRam,
											{ p.x, p.y, p.z }, dir, closing);
										gLastVehRamSendMs = nowMs;
										break;
									}
								}
							}
						}
					}
				}else{
					const bool optimisticHijack = (gOptimisticHijackVehId == ent.entityId && nowMs < gOptimisticHijackUntilMs);
					const bool localPlayerDriving =
						optimisticHijack ||
						(localPed != nil && !IsLocalPlayerPassenger() &&
						 (veh->pDriver == localPed ||
						  ((localPed->bInVehicle || localPed->EnteringCar()) && localPed->m_pMyVehicle == veh)));
					// V3-4 Native STATUS_PHYSICS Remote Vehicles:
					// Keep remote vehicles non-static (STATUS_PHYSICS when driven/moving, STATUS_ABANDONED when parked)
					// so authentic carjacking, sirens, horn, brake lights, and ped evasion work natively while
					// OnDistributedPostWorldPhysics() pins the interpolated transform AFTER physics every frame!
					SetEntityKinematicMode(veh, false, proxy.isKinematic);

					if(localPlayerDriving){
						proxy.hasPendingPostPhysicsPose = false;
						if(proxy.driverPoolRef >= 0)
							PromoteProxyDriverForLocalCarjack(veh, proxy);
						// Optimistic 0 ms hijack control: hold local physics while server lease handoff finishes.
						continue;
					}

					// If a remote player owns/drives this session car, ensure no stale local AI driver remains inside.
					if((ent.isSessionVehicle || ent.seatOccupants[0] != kInvalidPlayerId) &&
					   veh->pDriver != nil && !veh->pDriver->IsPlayer()){
						RemoveLocalAiDriverCleanly(veh);
					}

					// Suppress local AI autopilot on remote-owned vehicles; CarAI/SteerAI hooks also gate on CarAiMayRun.
					veh->AutoPilot.m_nCarMission = MISSION_NONE;
					veh->AutoPilot.m_nTempAction = TEMPACT_NONE;
					veh->AutoPilot.m_nCruiseSpeed = 0;

					const bool playerDrivenRemote = (ent.seatOccupants[0] != kInvalidPlayerId);
					bool nearLocalPlayer = false;
					if(localPed != nil){
						const CVector lp = localPed->GetPosition();
						const CVector vp = veh->GetPosition();
						const float dx = vp.x - lp.x;
						const float dy = vp.y - lp.y;
						nearLocalPlayer = (dx * dx + dy * dy <= 35.0f * 35.0f);
					}
					const uint32_t vehInterpMs = playerDrivenRemote
						? 55u
						: ((ent.tier == OwnershipTier::PromotedActive || nearLocalPlayer)
							? 75u
							: VehicleSnapshotBuffer::kDefaultInterpDelayMs);
					NetVehicleSnapshot remoteSnap{};
					if(gClient->SampleVehicleSnapshot(ent.entityId, renderServerMs, remoteSnap, vehInterpMs)){
						const bool hasDriverOrCustodian =
							(ent.seatOccupants[0] != kInvalidPlayerId) ||
							(ent.custodianPlayerId != kInvalidPlayerId) ||
							(remoteSnap.DriverModelId() != 0u);
						const float remoteSpeed = std::hypot(remoteSnap.linearVel.x, remoteSnap.linearVel.y);
						const bool shouldRest = !hasDriverOrCustodian && remoteSpeed < 0.15f;

						veh->SetPosition(ClampToSafeWorldSectorBounds(remoteSnap.position));
						veh->m_pCurGroundEntity = nil;
						VrRemoteBodyIK::Vec3 r{}, f{}, u{};
						VrRemoteBodyIK::QuatToBasis(NormalizeQuat(remoteSnap.orientation), r, f, u);
						veh->GetMatrix().GetRight() = CVector(r.x, r.y, r.z);
						veh->GetMatrix().GetForward() = CVector(f.x, f.y, f.z);
						veh->GetMatrix().GetUp() = CVector(u.x, u.y, u.z);
						if(shouldRest){
							veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
							veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
						}else{
							veh->SetMoveSpeed(CVector(remoteSnap.linearVel.x / 50.0f,
							                          remoteSnap.linearVel.y / 50.0f,
							                          remoteSnap.linearVel.z / 50.0f));
							veh->SetTurnSpeed(remoteSnap.angularVel.x / 50.0f,
							                  remoteSnap.angularVel.y / 50.0f,
							                  remoteSnap.angularVel.z / 50.0f);
						}
						veh->m_bSirenOrAlarm = remoteSnap.SirenOn();
						veh->bLightsOn = remoteSnap.LightsOn() ? 1 : 0;
						veh->bEngineOn = remoteSnap.EngineOn() ? 1 : 0;
						veh->m_nCarHornTimer = remoteSnap.HornOn() ? 42 : 0;
						AdvanceRemoteVehicleWheelVisuals(veh, remoteSnap, dtSec);
						if(remoteSnap.Braking())
							veh->m_fBrakePedal = 1.0f;
						{
							ScopedAuthorizedReplicaDamageGuard authDmgGuard;
							ApplyVehicleDamageMask(veh, remoteSnap.damageMask, proxy.appliedDamageMask);
						}
						if(ent.destroyed || remoteSnap.health == 0){
							if(!proxy.destroyed || !veh->bRenderScorched)
								TriggerFullVehicleBlowUp(veh, nil, nowMs);
							proxy.destroyed = true;
							proxy.lastSyncedHealth = 0.0f;
							proxy.hasPendingPostPhysicsPose = false;
							veh->m_fHealth = 0.0f;
							veh->SetStatus(STATUS_WRECKED);
							veh->m_nTimeOfDeath = 0; // Owner controls 60 s singleplayer lifetime & EntityDespawn
						}else if(!proxy.destroyed){
							const uint8_t targetStatus = shouldRest
								? kVehStatusAbandoned
								: StatusAfterSeating(veh->GetStatus(), true);
							if(veh->GetStatus() != targetStatus)
								veh->SetStatus(targetStatus);
							veh->m_fHealth = static_cast<float>(remoteSnap.health);
							proxy.lastSyncedHealth = static_cast<float>(remoteSnap.health);
							proxy.pendingPostPhysicsSnap = remoteSnap;
							proxy.postPhysicsRestMode = shouldRest;
							proxy.hasPendingPostPhysicsPose = true;
							EmitRemoteVehicleBurningParticles(veh, nowMs, proxy.lastFireParticleMs);
						}
						veh->GetMatrix().UpdateRW();
						veh->UpdateRwFrame();
						veh->RemoveAndAdd();

						// Materialize visible seated AI driver inside ambient/police synced vehicles.
						const uint16_t wantDriverModel = (!proxy.destroyed && !ent.destroyed &&
							ent.seatOccupants[0] == kInvalidPlayerId &&
							(veh->pDriver == nil || !veh->pDriver->IsPlayer()) && !veh->bIsBus)
							? remoteSnap.DriverModelId()
							: 0u;
						if(wantDriverModel == 0u){
							if(proxy.driverPoolRef >= 0)
								destroyProxyDriver(proxy);
						}else if(pPool != nil){
							CPed *drv = (proxy.driverPoolRef >= 0) ? pPool->GetAt(proxy.driverPoolRef) : nil;
							if(drv != nil && proxy.driverModelId != wantDriverModel){
								destroyProxyDriver(proxy);
								drv = nil;
							}
							if(drv == nil){
								drv = SpawnSeatedVehicleDriverProxy(wantDriverModel, veh->GetPosition());
								if(drv != nil){
									proxy.driverPoolRef = CPools::GetPedRef(drv);
									proxy.driverModelId = wantDriverModel;
									proxy.driverLastAnimId = -1;
								}
							}
							if(drv != nil){
								PositionPedInVehicleSeat(drv, veh, 0u, proxy.driverLastAnimId, dtSec, !remoteSnap.DriverDead());
							}
						}
						// Render synchronized NPC passengers (e.g. 8-Ball, Misty, gang crew) locked to seats 1..3!
						if(pPool != nil){
							for(int s = 0; s < 3; ++s){
								const uint16_t wantPaxModel = ent.npcPassengerModels[static_cast<size_t>(s)];
								const bool paxDead = (ent.npcPassengerDeadMask & (1u << s)) != 0u;
								CPed *pax = (proxy.passengerPoolRefs[s] >= 0) ? pPool->GetAt(proxy.passengerPoolRefs[s]) : nil;
								if(wantPaxModel == 0u){
									if(pax != nil){
										ScopedReplicaGuard guard;
										CWorld::Remove(pax);
										delete pax;
									}
									proxy.passengerPoolRefs[s] = -1;
									proxy.passengerModelIds[s] = 0u;
									proxy.passengerLastAnimIds[s] = -1;
									continue;
								}
								if(pax != nil && proxy.passengerModelIds[s] != wantPaxModel){
									ScopedReplicaGuard guard;
									CWorld::Remove(pax);
									delete pax;
									pax = nil;
									proxy.passengerPoolRefs[s] = -1;
									proxy.passengerModelIds[s] = 0u;
									proxy.passengerLastAnimIds[s] = -1;
								}
								if(pax == nil){
									pax = SpawnSeatedVehicleDriverProxy(wantPaxModel, veh->GetPosition());
									if(pax != nil){
										proxy.passengerPoolRefs[s] = CPools::GetPedRef(pax);
										proxy.passengerModelIds[s] = wantPaxModel;
										proxy.passengerLastAnimIds[s] = -1;
									}
								}
								if(pax != nil){
									PositionPedInVehicleSeat(pax, veh, static_cast<uint8_t>(s + 1), proxy.passengerLastAnimIds[s], dtSec, !paxDead);
								}
							}
						}
					}
				}
			}
		}else if(ent.kind == NetEntityKind::AmbientPed && pPool){
			CPed *ped = nullptr;
			if(pIt != gWorldEntities.end() && pIt->second.poolRef >= 0)
				ped = pPool->GetAt(pIt->second.poolRef);
			if(ped == nil){
				if(!remoteOwned){
					if(ent.pedType == static_cast<uint8_t>(AmbientPedKind::WaveEnemy) && pIt == gWorldEntities.end()){
						// Server-directed Wave Survival combatant assigned to this client.
						ped = SpawnOwnedWaveCombatantPed(ent);
						if(ped != nil){
							SyncedWorldEntityProxy wp{};
							wp.entityId = ent.entityId;
							wp.kind = NetEntityKind::AmbientPed;
							wp.poolRef = CPools::GetPedRef(ped);
							wp.lastSyncedHealth = ped->m_fHealth;
							wp.destroyed = false;
							wp.isWaveEnemy = true;
							wp.lastWaveOrderMs = nowMs;
							gWorldEntities[ent.entityId] = wp;
						}
						continue;
					}
					// If WE own this ped on the server (not in gHostedByTempId), our native GTA III
					// engine already reaped it. Defer release until after iterating `known` so
					// ReleaseAmbientEntity() never invalidates the active unordered_map iterator!
					entitiesToRelease.push_back(ent.entityId);
					if(pIt != gWorldEntities.end())
						gWorldEntities.erase(pIt);
					continue;
				}
				ped = SpawnRemoteProxyPed(ent.position, ent.modelId ? ent.modelId : MI_MALE01);
				if(ped != nil){
					SyncedWorldEntityProxy rp{};
					rp.entityId = ent.entityId;
					rp.kind = NetEntityKind::AmbientPed;
					rp.poolRef = CPools::GetPedRef(ped);
					rp.lastSyncedHealth = float(ent.health);
					rp.destroyed = ent.destroyed;
					rp.isWaveEnemy = (ent.pedType == static_cast<uint8_t>(AmbientPedKind::WaveEnemy));
					if(rp.isWaveEnemy && !ent.destroyed &&
					   ent.extra0 >= static_cast<int8_t>(WEAPONTYPE_COLT45) &&
					   ent.extra0 <= static_cast<int8_t>(WEAPONTYPE_M16)){
						const eWeaponType wt = static_cast<eWeaponType>(ent.extra0);
						const int32 wModel = CWeaponInfo::GetWeaponInfo(wt)->m_nModelId;
						if(wModel <= 0 || CStreaming::HasModelLoaded(wModel)){
							ped->GiveWeapon(wt, 9999);
							ped->SetCurrentWeapon(wt);
							rp.equippedWeaponType = static_cast<int32>(wt);
						}else{
							CStreaming::RequestModel(wModel, 0);
						}
					}
					gWorldEntities[ent.entityId] = rp;
					if(ent.destroyed){
						ped->m_fHealth = 0.0f;
						ped->SetDead();
						ped->bFadeOut = false;
					}
				}
			}
			if(ped != nil){
				auto &proxy = gWorldEntities[ent.entityId];
				if(ent.ownerPlayerId == gClient->LocalPlayerId()){
					SetEntityKinematicMode(ped, false, proxy.isKinematic);
					const bool deadNow = ped->DyingOrDead() || ped->m_fHealth <= 0.0f;
					if(proxy.isWaveEnemy && !deadNow && (nowMs - proxy.lastWaveOrderMs >= 1200u)){
						proxy.lastWaveOrderMs = nowMs;
						if(CPed *target = FindNearestAlivePlayerPed(ped->GetPosition())){
							const CVector tp = target->GetPosition();
							const CVector pp = ped->GetPosition();
							const float distSq = (tp.x - pp.x) * (tp.x - pp.x) + (tp.y - pp.y) * (tp.y - pp.y);
							if(distSq > 95.0f * 95.0f){
								if(proxy.waveFarSinceMs == 0u)
									proxy.waveFarSinceMs = nowMs;
								else if(nowMs - proxy.waveFarSinceMs >= 25000u){
									// Relocate stuck straggler onto a closer street path node (55 m away) so waves never stall.
									const float ang = static_cast<float>(ent.entityId % 16u) * (kTwoPi / 16.0f);
									CVector reloc(tp.x + std::cos(ang) * 55.0f, tp.y + std::sin(ang) * 55.0f, tp.z);
									const int32 nodeIdx = ThePaths.FindNodeClosestToCoors(reloc, PATH_PED, 40.0f, false, false);
									if(nodeIdx >= 0 && nodeIdx < ThePaths.m_numPathNodes)
										reloc = ThePaths.m_pathNodes[nodeIdx].GetPosition();
									bool foundZ = false;
									const float gz = CWorld::FindGroundZFor3DCoord(reloc.x, reloc.y, reloc.z + 18.0f, &foundZ);
									if(foundZ) reloc.z = gz + 1.0f;
									ped->Teleport(ClampToSafeWorldSectorBounds({ reloc.x, reloc.y, reloc.z }));
									proxy.waveFarSinceMs = 0u;
								}
							}else{
								proxy.waveFarSinceMs = 0u;
							}
							if(ped->m_objective != OBJECTIVE_KILL_CHAR_ON_FOOT || ped->m_pedInObjective != target){
								ped->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, target);
								ped->SetAttack(target);
							}
						}
					}
					if(deadNow && !proxy.destroyed){
						proxy.destroyed = true;
						proxy.lastSyncedHealth = 0.0f;
						gClient->SendWorldEntityDamage(ent.entityId, 200u, 0u);
						if(gClient->ServerManifest().mode == GameModeId::WaveSurvival)
							gClient->ReportWaveEnemyKilled(ent.entityId);
					}else if(!deadNow && proxy.destroyed && ped->m_fHealth > 0.0f){
						const uint8_t hp = static_cast<uint8_t>(std::clamp(ped->m_fHealth, 1.0f, 255.0f));
						proxy.destroyed = false;
						proxy.lastSyncedHealth = static_cast<float>(hp);
						gClient->SendPedRevived(ent.entityId, hp);
					}
					if(sendAmbientTick){
						NetAmbientPedSnapshot ps{};
						ps.entityId = ent.entityId;
						ps.leaseEpoch = ent.leaseEpoch;
						ps.modelId = ent.modelId;
						const CVector p = ped->GetPosition();
						const CVector v = ped->GetMoveSpeed();
						ps.position = { p.x, p.y, p.z };
						ps.velocity = { v.x * 50.0f, v.y * 50.0f, v.z * 50.0f };
						ps.headingRad = ped->m_fRotationCur;
						ps.animState = ClassifyPedAnimState(ped, false);
						ps.health = deadNow ? 0u : static_cast<uint8_t>(std::clamp(ped->m_fHealth, 0.0f, 255.0f));
						const uint16_t wepLow = static_cast<uint16_t>(std::clamp<int>(static_cast<int>(ped->GetWeapon()->m_eWeaponType), 0, 255));
						const bool firingNow = !deadNow && (ped->m_nPedState == PED_ATTACK);
						ps.weaponAndFlags = static_cast<uint16_t>(wepLow | (firingNow ? 0x0100u : 0u));
						anim_sync::CaptureLivePedAnimStack(ped, ps);
						proxy.lastSyncedHealth = static_cast<float>(ps.health);
						ownedCruisePeds.push_back(ps);
					}
				}else{
					SetEntityKinematicMode(ped, true, proxy.isKinematic);

					// Detect local weapon/melee/car kills & non-lethal hits inflicted by this client before applying remote snapshot.
					// Hitscan firearms (Colt45..SniperRifle) are validated authoritatively via server-rewind on WeaponFireEvent;
					// melee, flamethrower, car hits, and explosions forward directly while hitscan still gives instant 0 ms local audio/flinch.
					const bool recentHitscanPed =
						(nowMs - gLastLocalHitscanFireMs <= 180u) &&
						(localWeapon >= WEAPONTYPE_COLT45 && localWeapon <= WEAPONTYPE_SNIPERRIFLE);
					if(!proxy.destroyed && proxy.lastSyncedHealth > 0.0f){
						const CVector pedPos = ped->GetPosition();
						const Vec3 srcPos = (localPed != nil)
							? Vec3{ localPed->GetPosition().x, localPed->GetPosition().y, localPed->GetPosition().z }
							: Vec3{ pedPos.x, pedPos.y, pedPos.z };
						const float hdx = pedPos.x - srcPos.x;
						const float hdy = pedPos.y - srcPos.y;
						const float hlen = std::max(0.01f, std::hypot(hdx, hdy));
						const Vec3 hitDir{ hdx / hlen, hdy / hlen, 0.0f };

						if(ped->DyingOrDead() || ped->m_fHealth <= 0.0f){
							// Always notify the server on a local ped kill if the server hasn't marked it dead yet
							// so Studio and VR clients never desync (dead on client, still running on server).
							if(!ent.destroyed){
								gClient->SendWorldEntityDamage(ent.entityId, 200u, localWeapon);
								if(localWeapon <= WEAPONTYPE_BASEBALLBAT){
									gClient->SendWeaponFire(localWeapon, 1u, srcPos, hitDir,
										{ pedPos.x, pedPos.y, pedPos.z }, true,
										gClient->EstimatedServerTimeMs(nowMs), 0u, WEAPON_HIT_PED, ent.entityId);
								}
							}
							if(ped->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised() && (nowMs - proxy.lastSpeechMs) >= 350u){
								proxy.lastSpeechMs = nowMs;
								DMAudio.SetEntityStatus(ped->m_audioEntityId, TRUE);
								DMAudio.PlayOneShot(ped->m_audioEntityId, SOUND_PED_DEATH, 1.0f);
							}
							proxy.destroyed = true;
							proxy.lastSyncedHealth = 0.0f;
						}else if(ped->m_fHealth + 2.0f < proxy.lastSyncedHealth){
							const uint16_t delta = static_cast<uint16_t>(
								std::clamp(proxy.lastSyncedHealth - ped->m_fHealth, 1.0f, 255.0f));
							const EntityInteractionKind hitKind = (localWeapon <= WEAPONTYPE_BASEBALLBAT)
								? EntityInteractionKind::MeleeHit
								: EntityInteractionKind::BulletHit;
							if(!recentHitscanPed){
								gClient->SendWorldEntityDamage(ent.entityId, delta, localWeapon);
								gClient->SendEntityInteraction(ent.entityId, hitKind, srcPos, hitDir, static_cast<float>(delta));
								if(localWeapon <= WEAPONTYPE_BASEBALLBAT){
									gClient->SendWeaponFire(localWeapon, 1u, srcPos, hitDir,
										{ pedPos.x, pedPos.y, pedPos.z }, true,
										gClient->EstimatedServerTimeMs(nowMs), 0u, WEAPON_HIT_PED, ent.entityId);
								}
							}
							if(ped->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised() && (nowMs - proxy.lastSpeechMs) >= 350u){
								proxy.lastSpeechMs = nowMs;
								DMAudio.SetEntityStatus(ped->m_audioEntityId, TRUE);
								DMAudio.PlayOneShot(
									ped->m_audioEntityId,
									hitKind == EntityInteractionKind::BulletHit ? SOUND_PED_BULLET_HIT : SOUND_PED_HIT,
									1.0f);
							}
							proxy.lastInteractionSentMs = nowMs;
							proxy.localHitPredictUntilMs = nowMs + 220u;
							proxy.lastSyncedHealth = ped->m_fHealth;
						}

						// Detect local player vehicle nudges/impacts against kinematic remote peds.
						if(!proxy.destroyed && localPed != nil && localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
						   (nowMs - proxy.lastInteractionSentMs >= 650u)){
							CVehicle *lveh = localPed->m_pMyVehicle;
							const CVector vp = lveh->GetPosition();
							const CVector vv = lveh->GetMoveSpeed();
							const float carSpeed = std::hypot(vv.x * 50.0f, vv.y * 50.0f);
							const float dx = pedPos.x - vp.x;
							const float dy = pedPos.y - vp.y;
							const float dz = pedPos.z - vp.z;
							if(carSpeed > 1.4f && (dx * dx + dy * dy <= 2.35f * 2.35f) && std::fabs(dz) < 2.2f){
								const float dlen = std::max(0.01f, std::hypot(dx, dy));
								gClient->SendEntityInteraction(
									ent.entityId, EntityInteractionKind::VehicleBump,
									{ vp.x, vp.y, vp.z }, { dx / dlen, dy / dlen, 0.0f }, carSpeed);
								if(carSpeed >= 7.0f){
									gClient->SendWorldEntityDamage(
										ent.entityId,
										static_cast<uint16_t>(std::clamp(carSpeed * 12.0f, 35.0f, 200.0f)),
										0u);
								}
								if(ped->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised() && (nowMs - proxy.lastSpeechMs) >= 350u){
									proxy.lastSpeechMs = nowMs;
									DMAudio.SetEntityStatus(ped->m_audioEntityId, TRUE);
									DMAudio.PlayOneShot(ped->m_audioEntityId, carSpeed >= 3.2f ? SOUND_PED_DAMAGE : SOUND_PED_EVADE, 1.0f);
								}
								proxy.lastInteractionSentMs = nowMs;
								proxy.localHitPredictUntilMs = nowMs + 250u;
							}
						}else if(!proxy.destroyed && localPed != nil && !localPed->bInVehicle &&
						         (nowMs - proxy.lastSpeechMs >= 2500u)){
							// Sidewalk brush/bump vocal reaction on foot like singleplayer.
							const CVector lp = localPed->GetPosition();
							const CVector lv = localPed->GetMoveSpeed();
							const float walkSpeed = std::hypot(lv.x * 50.0f, lv.y * 50.0f);
							const float dx = pedPos.x - lp.x;
							const float dy = pedPos.y - lp.y;
							const float dz = pedPos.z - lp.z;
							if(walkSpeed > 0.6f && (dx * dx + dy * dy <= 0.72f * 0.72f) && std::fabs(dz) < 1.2f &&
							   ped->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised()){
								proxy.lastSpeechMs = nowMs;
								DMAudio.SetEntityStatus(ped->m_audioEntityId, TRUE);
								DMAudio.PlayOneShot(ped->m_audioEntityId, SOUND_PED_EVADE, 1.0f);
							}
						}
					}

					// If a local Paramedic finished CPR on this dead replica corpse (jumping health
					// from 0 -> 100 and clearing DyingOrDead), propagate the revive to the coordinator
					// so all peers stay synchronized instead of leaving it dead on other clients.
					if(proxy.destroyed && !ped->DyingOrDead() && ped->m_fHealth >= 50.0f){
						const uint8_t hp = static_cast<uint8_t>(std::clamp(ped->m_fHealth, 1.0f, 255.0f));
						proxy.destroyed = false;
						proxy.lastSyncedHealth = static_cast<float>(hp);
						proxy.lastAnimId = -1;
						gClient->SendPedRevived(ent.entityId, hp);
					}

					NetAmbientPedSnapshot rps{};
					const bool hasPedSnap = gClient->SampleAmbientPedSnapshot(ent.entityId, renderServerMs, rps);
					// Authoritative death takes strict precedence over 60 ms-delayed interpolation samples:
					// never un-kill a dead ped from a stale pre-death snapshot (true Ambulance revives
					// arrive authoritatively via WorldEntityDamage with destroyed=false).
					const bool deadNow = ent.destroyed || proxy.destroyed || (hasPedSnap && rps.health == 0);
					if(deadNow){
						proxy.destroyed = true;
						proxy.lastSyncedHealth = 0.0f;
						ped->m_fHealth = 0.0f;
						ped->bUsesCollision = false;
						ped->bIsVisible = true;
						ped->m_pCurSurface = nil;
						ped->m_pCurrentPhysSurface = nil;
						// Prevent remote client's CPopulation from fading out/deleting this corpse
						// independently of the owner's 60 s singleplayer lifetime & EntityDespawn.
						ped->bFadeOut = false;
						ped->m_bloodyFootprintCountOrDeathTime = CTimer::GetTimeInMilliseconds();
						if(!ped->DyingOrDead())
							ped->SetDead();
						const bool snapIsDead = hasPedSnap && ((rps.health == 0) ||
							(rps.animState == static_cast<uint8_t>(NetPedAnimState::Dead)));
						if(snapIsDead){
							ped->SetPosition(ClampToSafeWorldSectorBounds(rps.position));
							ped->m_fRotationCur = rps.headingRad;
							ped->m_fRotationDest = rps.headingRad;
							ped->SetHeading(rps.headingRad);
						}
						const bool appliedDeadStack = snapIsDead &&
							anim_sync::ApplyReplicatedPedAnimStack(ped, rps, proxy.lastAnimId, dtSec);
						if(!appliedDeadStack){
							if(RpClump *clump = SafeGetClump(ped); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
								bool hasDeathAnim = false;
								if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
									CAnimBlendLink *link = clumpData->link.next;
									while(link != nil){
										CAnimBlendLink *nextLink = link->next;
										CAnimBlendAssociation *a = CAnimBlendAssociation::FromLink(link);
										if(a != nil && anim_sync::IsDeathOrFloorAnimId(a->animId) && !hasDeathAnim){
											hasDeathAnim = true;
											a->blendAmount = 1.0f;
											a->blendDelta = 0.0f;
											a->flags |= ASSOC_RUNNING;
											a->flags &= ~(ASSOC_REPEAT | ASSOC_FADEOUTWHENDONE);
										}else if(a != nil){
											delete a;
										}
										link = nextLink;
									}
								}
								if(!hasDeathAnim){
									if(CAnimBlendAssociation *assoc = CAnimManager::AddAnimation(clump, ASSOCGRP_STD, ANIM_STD_KO_SHOT_FACE)){
										assoc->blendAmount = 1.0f;
										assoc->blendDelta = 0.0f;
										assoc->speed = 1.0f;
										assoc->flags |= ASSOC_RUNNING;
										assoc->flags &= ~(ASSOC_REPEAT | ASSOC_FADEOUTWHENDONE);
									}
								}
								RpAnimBlendClumpUpdateAnimations(clump, std::clamp(dtSec, 0.001f, 0.05f));
							}
						}
						ped->GetMatrix().UpdateRW();
						ped->UpdateRwFrame();
#ifdef PED_SKIN
						if(SafeGetClump(ped) != nil && IsClumpSkinned(SafeGetClump(ped)))
							ped->UpdateRpHAnim();
#endif
						ped->RemoveAndAdd();
					}else if(hasPedSnap){
							const CVector safePedPos = ClampToSafeWorldSectorBounds(rps.position);
							ped->SetPosition(safePedPos);
							ped->m_pCurSurface = nil;
							ped->m_pCurrentPhysSurface = nil;
							ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
							ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
							ped->SetObjective(OBJECTIVE_NONE);
							float angDiff = std::fmod(rps.headingRad - ped->m_fRotationCur + kPi, kTwoPi);
							if(angDiff < 0.0f) angDiff += kTwoPi;
							angDiff -= kPi;
							const float maxTurn = 14.0f * dtSec;
							const float smoothYaw = (std::fabs(angDiff) > 2.2f)
								? rps.headingRad
								: (ped->m_fRotationCur + std::clamp(angDiff, -maxTurn, maxTurn));
							ped->m_fRotationCur = smoothYaw;
							ped->m_fRotationDest = rps.headingRad;
							ped->SetHeading(smoothYaw);
							ped->m_fHealth = static_cast<float>(rps.health);
							proxy.lastSyncedHealth = static_cast<float>(rps.health);
							// Equip authentic weapons on synced police / SWAT / FBI / Army officers and Wave Survival enemies.
							int32 desiredWep = static_cast<int32>(rps.weaponAndFlags & 0xFFu);
							if(desiredWep == WEAPONTYPE_UNARMED &&
							   ent.pedType == static_cast<uint8_t>(AmbientPedKind::WaveEnemy) &&
							   ent.extra0 >= static_cast<int8_t>(WEAPONTYPE_COLT45) &&
							   ent.extra0 <= static_cast<int8_t>(WEAPONTYPE_M16)){
								desiredWep = static_cast<int32>(ent.extra0);
							}
							if(desiredWep != proxy.equippedWeaponType &&
							   desiredWep >= WEAPONTYPE_UNARMED && desiredWep < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS){
								if(desiredWep == WEAPONTYPE_UNARMED){
									ped->SetCurrentWeapon(WEAPONTYPE_UNARMED);
									proxy.equippedWeaponType = WEAPONTYPE_UNARMED;
								}else{
									const eWeaponType wt = static_cast<eWeaponType>(desiredWep);
									const int32 wModel = CWeaponInfo::GetWeaponInfo(wt)->m_nModelId;
									if(wModel <= 0 || CStreaming::HasModelLoaded(wModel)){
										ped->GiveWeapon(wt, 9999);
										ped->SetCurrentWeapon(wt);
										proxy.equippedWeaponType = desiredWep;
									}else{
										CStreaming::RequestModel(wModel, 0);
									}
								}
							}
							// Play gunfire audio & muzzle flash on remote armed Wave/NPC combatants when firing.
							const bool remoteFiring = (rps.weaponAndFlags & 0x0100u) != 0u;
							if(remoteFiring && desiredWep >= WEAPONTYPE_COLT45 && desiredWep <= WEAPONTYPE_M16){
								const uint32_t cadenceMs =
									(desiredWep == WEAPONTYPE_SHOTGUN) ? 720u :
									((desiredWep == WEAPONTYPE_COLT45) ? 420u : 150u);
								if(nowMs - proxy.lastRemoteFireFxMs >= cadenceMs){
									proxy.lastRemoteFireFxMs = nowMs;
									if(ped->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised()){
										DMAudio.SetEntityStatus(ped->m_audioEntityId, TRUE);
										DMAudio.PlayOneShot(ped->m_audioEntityId, SOUND_WEAPON_SHOT_FIRED, 0.0f);
									}
									const float fwdX = -std::sin(smoothYaw);
									const float fwdY = std::cos(smoothYaw);
									const CVector muzzle(safePedPos.x + fwdX * 0.65f, safePedPos.y + fwdY * 0.65f, safePedPos.z + 0.35f);
									CParticle::AddParticle(PARTICLE_GUNFLASH, muzzle, CVector(fwdX * 0.1f, fwdY * 0.1f, 0.02f), nil, 0.12f);
								}
							}
							const float spd = std::hypot(rps.velocity.x, rps.velocity.y);
							proxy.lastAnimState = rps.animState;
							const uint8_t effAnim = (nowMs < proxy.localHitPredictUntilMs &&
							                         rps.animState <= static_cast<uint8_t>(NetPedAnimState::SprintFlee))
								? static_cast<uint8_t>(NetPedAnimState::HitStagger)
								: rps.animState;
							const bool pedDownOrGettingUp =
								effAnim == static_cast<uint8_t>(NetPedAnimState::Knockdown) ||
								effAnim == static_cast<uint8_t>(NetPedAnimState::GetUp);
							bool nearEnteringPlayer = false;
							if(localPed != nil &&
							   (localPed->EnteringCar() ||
							    localPed->m_nPedState == PED_ENTER_CAR ||
							    localPed->m_nPedState == PED_CARJACK ||
							    localPed->m_nPedState == PED_OPEN_DOOR)){
								const CVector lp = localPed->GetPosition();
								const float edx = safePedPos.x - lp.x;
								const float edy = safePedPos.y - lp.y;
								nearEnteringPlayer = (edx * edx + edy * edy) <= (2.4f * 2.4f);
							}
							// Keep alive kinematic ped proxies in PED_IDLE with collision enabled (except when
							// blocking a car door the local player is actively entering) so local baseball-bat
							// knockdowns (SetFall -> PED_FALL) never make the ped immune to gunshots afterwards.
							if(ped->m_nPedState != PED_IDLE)
								ped->SetPedState(PED_IDLE);
							ped->bBulletProof = false;
							ped->bIsStanding = !pedDownOrGettingUp;
							ped->bUsesCollision = !nearEnteringPlayer;
							const bool localHitPredicting =
								(nowMs < proxy.localHitPredictUntilMs) &&
								(rps.animState <= static_cast<uint8_t>(NetPedAnimState::SprintFlee));
							if(localHitPredicting ||
							   !anim_sync::ApplyReplicatedPedAnimStack(ped, rps, proxy.lastAnimId, dtSec)){
								UpdatePedLocomotionAnim(ped, proxy.lastAnimId, spd, true, spd >= 5.6f, dtSec, false, 0, false, effAnim);
							}
							ped->GetMatrix().UpdateRW();
							ped->UpdateRwFrame();
							ped->RemoveAndAdd();
						}
				}
			}
		}
	}

	for(uint16_t eid : entitiesToRelease)
		gClient->ReleaseAmbientEntity(eid);

	if(sendAmbientTick && (!ownedCruisePeds.empty() || !ownedCruiseCars.empty()))
		gClient->SendAmbientBatch(ownedCruisePeds, ownedCruiseCars);

	// 3. Shared local VR passenger lifecycle (entry/seated/exit, NPC ride-along, police/ped drag-out,
	//    car explosion death/hospital respawn, and smooth door closing — shared by MP & Singleplayer!).
	StepLocalPassengerLifecycle(localPed, nowMs);

	// 4. Handle PvP comfort carjack ejection (zero forced VR horizon roll/pitch).
	SeatTransitionEvent ejectEv{};
	while(gClient->PopPendingEjectEvent(ejectEv)){
		if(localPed != nil && vPool){
			auto it = gWorldEntities.find(ejectEv.vehicleId);
			if(it != gWorldEntities.end() && it->second.poolRef >= 0){
				if(CVehicle *veh = vPool->GetAt(it->second.poolRef)){
					const bool actuallyInThatVeh =
						(localPed->bInVehicle && localPed->m_pMyVehicle == veh) ||
						(localPed->EnteringCar() && (localPed->m_pMyVehicle == veh || localPed->m_pSeekTarget == veh)) ||
						(IsLocalPlayerPassenger() && gClient->LocalVehicleId() == ejectEv.vehicleId);
					if(!actuallyInThatVeh)
						continue;
					const CVector vp = veh->GetPosition();
					const CVector vr = veh->GetRight();
					const CVector vu = veh->GetUp();
					const auto curb = ComputeCurbEjectPose(
						{ vp.x, vp.y, vp.z }, { vr.x, vr.y, vr.z }, { vu.x, vu.y, vu.z },
						0, localPed->m_fRotationCur);
					TeleportLocalPlayerToSafeStreet(
						gSelectedArena, gClient->LocalPlayerId(),
						&curb.worldPos, &curb.preservedYawRad);
				}
			}
			PushNetPager("CARJACKED - EJECTED TO CURB");
		}
	}
}

void SaveSinglePlayerWantedCapIfNeeded()
{
	if(!gSavedSinglePlayerWantedCapValid){
		gSavedSinglePlayerWantedCap = std::clamp<int32>(CWanted::MaximumWantedLevel, 0, 6);
		gSavedSinglePlayerWantedCapValid = true;
	}
}

void EnforceMultiplayerCheatPolicy(bool allowCheats)
{
	if(allowCheats){
		gDisallowedCheatsResetDone = false;
		return;
	}
	if(!gDisallowedCheatsResetDone){
		CPad::ResetCheats();
		CTimer::SetTimeScale(1.0f);
		gDisallowedCheatsResetDone = true;
	}
	const int cheatCount = GetVrCheatCount();
	for(int i = 0; i < cheatCount; ++i){
		bool enabled = false;
		if(GetVrCheatToggleState(i, &enabled) && enabled)
			ActivateVrCheat(i);
	}
	if(CVehicle::bWheelsOnlyCheat || CVehicle::bAllDodosCheat || CVehicle::bCheat3 ||
	   CTimer::GetTimeScale() != 1.0f){
		CPad::ResetCheats();
		CTimer::SetTimeScale(1.0f);
	}
}

void ApplyUnlockAllIslandsIfNeeded(bool unlockAllIslands)
{
	if(!unlockAllIslands || gAllIslandsUnlockedApplied)
		return;
	gAllIslandsUnlockedApplied = true;

	ScopedReplicaGuard guard;

	// 1. Mark all 3 islands open so CBridge (Shoreside Lift Bridge) & world fluff activate.
	CStats::IndustrialPassed = 1;
	CStats::CommercialPassed = 1;
	CStats::SuburbanPassed = 1;

	// 2. Undo any main.scm building swaps / invisibility overrides (repairs Callahan Bridge).
	CTheScripts::UndoBuildingSwaps();
	CTheScripts::UndoEntityInvisibilitySettings();

	auto findModelId = [](const char *name) -> int32 {
		int32 mi = -1;
		if(CModelInfo::GetModelInfo(name, &mi) != nil)
			return mi;
		return -1;
	};

	struct SwapPair { int32 fromId; int32 toId; };
	const SwapPair bridgeRepairs[] = {
		{ findModelId("damgbbridgerda"), findModelId("nbbridgerda") },
		{ findModelId("damgbridgerdb"),  findModelId("nbbridgerdb") },
		{ findModelId("LODgbbridgerda"), findModelId("LODridgerda") },
		{ findModelId("LODgbbridgerdb"), findModelId("LODridgerdb") },
	};
	const int32 blockerModels[] = {
		findModelId("indhelix_barrier"),
		findModelId("helix_barrier"),
		findModelId("tunnelentrance"),
		findModelId("bridgefuka"),
		findModelId("bridgefukb"),
		findModelId("nbbridgfk2"),
	};
	auto isBlockerModel = [&](int32 mid) -> bool {
		if(mid < 0) return false;
		for(int32 b : blockerModels){
			if(b >= 0 && mid == b)
				return true;
		}
		return false;
	};
	auto processBuilding = [&](CBuilding *b, int32 poolRef) {
		if(b == nil) return;
		const int32 mid = b->GetModelIndex();
		for(const auto &sp : bridgeRepairs){
			if(sp.fromId >= 0 && sp.toId >= 0 && mid == sp.fromId){
				if(poolRef >= 0)
					gSpSwappedBridgeBuildings.push_back({ poolRef, sp.fromId });
				b->ReplaceWithNewModel(sp.toId);
				return;
			}
		}
		if(isBlockerModel(mid)){
			b->bIsVisible = false;
			b->bUsesCollision = false;
			if(poolRef >= 0)
				gHiddenIslandBarrierBuildings.push_back(poolRef);
		}
	};

	if(CBuildingPool *bPool = CPools::GetBuildingPool()){
		for(int32 i = bPool->GetSize() - 1; i >= 0; --i){
			if(CBuilding *b = bPool->GetSlot(i))
				processBuilding(b, bPool->GetIndex(b));
		}
	}
	for(int lvl = LEVEL_GENERIC; lvl <= LEVEL_SUBURBAN; ++lvl){
		CPtrList &bigList = CWorld::GetBigBuildingList(static_cast<eLevelName>(lvl));
		for(CPtrNode *node = bigList.first; node != nil; ){
			CPtrNode *next = node->next;
			CEntity *ent = static_cast<CEntity *>(node->item);
			if(ent != nil && ent->IsBuilding()){
				CBuilding *b = static_cast<CBuilding *>(ent);
				processBuilding(b, -1);
			}
			node = next;
		}
	}
	if(CObjectPool *oPool = CPools::GetObjectPool()){
		for(int32 i = oPool->GetSize() - 1; i >= 0; --i){
			CObject *obj = oPool->GetSlot(i);
			if(obj == nil) continue;
			if(isBlockerModel(obj->GetModelIndex())){
				obj->bIsVisible = false;
				obj->bUsesCollision = false;
				gHiddenIslandBarrierObjects.push_back(CPools::GetObjectRef(obj));
			}
		}
	}

	// 3. Re-enable all car & pedestrian path nodes across Callahan Bridge, Porter Tunnel, and Shoreside Lift Bridge.
	ThePaths.SwitchRoadsOffInArea(-2000.0f, 2000.0f, -2000.0f, 2000.0f, -100.0f, 200.0f, false);
	ThePaths.SwitchPedRoadsOffInArea(-2000.0f, 2000.0f, -2000.0f, 2000.0f, -100.0f, 200.0f, false);

	// 4. Lower Shoreside Lift Bridge immediately into its operational cycle.
	if(CBridge::State == STATE_BRIDGE_LOCKED){
		const uint32 nowGameMs = CTimer::GetTimeInMilliseconds();
		CBridge::TimeOfBridgeBecomingOperational = (nowGameMs > 15000u) ? (nowGameMs - 15000u) : 1u;
		CBridge::Update();
	}
}

void SyncPoliceHeliVisualAndListenHost(uint32_t nowMs, float /*dtSec*/)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;

	const uint8_t localPid = gClient->LocalPlayerId();

	// Drain remote teammates' hits on our locally simulated native CHeli::pHelis[0..1]
	// so crewmates can damage and shoot down each other's pursuing police helicopters!
	PoliceHeliDamageEvent heliDmg{};
	while(gClient->PopPoliceHeliDamageEvent(heliDmg)){
		for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
			CHeli *nativeHeli = CHeli::pHelis[slot];
			if(nativeHeli == nil || !gLocalNativeHeliWasActive[slot] ||
			   gLocalNativeHeliSeqIds[slot] != heliDmg.heliId)
				continue;
			const uint32_t addDmg = (heliDmg.weaponType == static_cast<uint8_t>(WEAPONTYPE_ROCKETLAUNCHER))
				? 750u : static_cast<uint32_t>(heliDmg.damageAmount);
			nativeHeli->m_nBulletDamage += addDmg;
			break;
		}
	}

	const bool publishNativeHelis = (nowMs - gLastNativeHeliBroadcastMs >= 50u);
	if(publishNativeHelis)
		gLastNativeHeliBroadcastMs = nowMs;

	// 1. V3 Distributed Native CHeli::pHelis[0..1] Publisher:
	//    Every wanted client runs genuine singleplayer GTA III CHeli::pHelis[0..1] and relays its live
	//    transform, spotlight target, intensity, and shootdown/tail-off state to peers at 20 Hz.
	for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
		CHeli *nativeHeli = CHeli::pHelis[slot];
		const bool isActive = (nativeHeli != nil && nativeHeli->m_heliType == HELI_TYPE_RANDOM);
		if(isActive){
			const bool justSpawned = !gLocalNativeHeliWasActive[slot];
			if(justSpawned){
				gLocalNativeHeliWasActive[slot] = true;
				++gLocalNativeHeliSeqIds[slot];
			}
			if(justSpawned || publishNativeHelis){
				NetPoliceHeliState hs{};
				hs.heliSlot = slot;
				hs.targetPlayerId = localPid;
				hs.heliId = gLocalNativeHeliSeqIds[slot];
				const CVector hp = nativeHeli->GetPosition();
				const CVector hv = nativeHeli->GetMoveSpeed();
				const CMatrix &hm = nativeHeli->GetMatrix();
				hs.position = { hp.x, hp.y, hp.z };
				hs.velocity = { hv.x * 50.0f, hv.y * 50.0f, hv.z * 50.0f };
				const CVector fwd = hm.GetForward();
				const CVector right = hm.GetRight();
				hs.yawRad = std::atan2(-fwd.x, fwd.y);
				hs.pitchRad = std::asin(std::clamp(fwd.z, -1.0f, 1.0f));
				hs.rollRad = std::atan2(-right.z, std::max(0.01f, hm.GetUp().z));
				hs.spotlightTarget = { nativeHeli->m_fSearchLightX, nativeHeli->m_fSearchLightY, hp.z - 25.0f };
				hs.searchLightIntensity = std::clamp(nativeHeli->m_fSearchLightIntensity, 0.0f, 1.0f);
				hs.rotorAngle = nativeHeli->m_fRotorRotation;
				const uint32_t bulletDmg = nativeHeli->m_nBulletDamage;
				hs.maxHealth = 700u;
				hs.health = (bulletDmg >= 700u) ? 0u : static_cast<uint16_t>(700u - bulletDmg);
				// GTA III Heli.cpp internal enum: 2 = HELI_STATUS_FLY_AWAY, 3 = HELI_STATUS_SHOT_DOWN
				constexpr int8 kHeliStatusFlyAway = 2;
				constexpr int8 kHeliStatusShotDown = 3;
				if(nativeHeli->m_heliStatus == kHeliStatusShotDown || nativeHeli->bRenderScorched){
					hs.phase = HELI_PHASE_TAIL_OFF;
					hs.flags |= HELI_FLAG_SCORCHED;
				}else if(nativeHeli->m_heliStatus == kHeliStatusFlyAway){
					hs.phase = HELI_PHASE_FLY_AWAY;
				}else if(bulletDmg >= 350u){
					hs.phase = HELI_PHASE_SMOKING;
				}else{
					hs.phase = HELI_PHASE_ACTIVE;
				}
				if(hs.searchLightIntensity > 0.05f)
					hs.flags |= HELI_FLAG_SPOTLIGHT;
				if(CTimer::GetTimeInMilliseconds() - nativeHeli->m_nLastShotTime < 250u)
					hs.flags |= HELI_FLAG_FIRING;
				gClient->SendPoliceHeliUpdate(hs, justSpawned);
			}
		}else if(gLocalNativeHeliWasActive[slot]){
			gLocalNativeHeliWasActive[slot] = false;
			NetPoliceHeliState off{};
			off.heliSlot = slot;
			off.phase = HELI_PHASE_INACTIVE;
			off.targetPlayerId = localPid;
			off.heliId = gLocalNativeHeliSeqIds[slot];
			gClient->SendPoliceHeliUpdate(off, true);
		}
	}

	// 2. Render remote peers' replicated Police Helicopters (never overlapping our own native CHeli::pHelis[slot]).
	for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
		const bool localNativeOwnsSlot = (CHeli::pHelis[slot] != nil);
		if(localNativeOwnsSlot || !gClient->HasPoliceHeliState(slot) ||
		   !gClient->CurrentPoliceHeliState(slot).IsActive() ||
		   gClient->CurrentPoliceHeliState(slot).targetPlayerId == localPid){
			DestroyRemotePoliceHeliSlot(slot);
			continue;
		}
		const NetPoliceHeliState &hs = gClient->CurrentPoliceHeliState(slot);
		if(GetRemotePoliceHeli(slot) != nil && gRemotePoliceHeliIds[slot] != hs.heliId)
			DestroyRemotePoliceHeliSlot(slot);

		if(GetRemotePoliceHeli(slot) == nil){
			if(!CStreaming::HasModelLoaded(MI_CHOPPER)){
				CStreaming::RequestModel(MI_CHOPPER, 0);
				continue;
			}
			if(CPools::GetVehiclePool() != nil && CPools::GetVehiclePool()->GetNoOfFreeSpaces() > 2){
				ScopedReplicaGuard replicaGuard;
				CHeli *heli = new CHeli(MI_CHOPPER, PERMANENT_VEHICLE);
				if(heli != nil){
					heli->m_heliType = HELI_TYPE_RANDOM;
					heli->m_nHeliId = static_cast<int8>(slot);
					heli->bIsLocked = true;
					heli->bUsesCollision = false;
					heli->SetStatus(STATUS_HELI);
					heli->SetPosition(ClampToSafeWorldSectorBounds(hs.position));
					heli->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
					CWorld::Add(heli);
					heli->RemoveFromMovingList();
					heli->SetIsStatic(true);
					gRemotePoliceHeliPoolRefs[slot] = CPools::GetVehicleRef(heli);
					gRemotePoliceHeliIds[slot] = hs.heliId;
					gRemotePoliceHeliTailDetached[slot] = false;
					gRemotePoliceHeliLastShoutMs[slot] = nowMs;
				}
			}
		}

		CHeli *heli = GetRemotePoliceHeli(slot);
		if(heli != nil){
			const uint32_t lastUpd = gClient->PoliceHeliLastUpdateMs(slot);
			const float ageSec = std::clamp(
				static_cast<float>(nowMs >= lastUpd ? (nowMs - lastUpd) : 0u) * 0.001f,
				0.0f, 0.12f);
			const Vec3 smoothPos{
				hs.position.x + hs.velocity.x * ageSec,
				hs.position.y + hs.velocity.y * ageSec,
				hs.position.z + hs.velocity.z * ageSec
			};
			const CVector safePos = ClampToSafeWorldSectorBounds(smoothPos);
			const float cy = std::cos(hs.yawRad);
			const float sy = std::sin(hs.yawRad);
			const float cp = std::cos(hs.pitchRad);
			const float sp = std::sin(hs.pitchRad);
			const float cr = std::cos(hs.rollRad);
			const float sr = std::sin(hs.rollRad);
			const CVector fwd(-sy * cp, cy * cp, sp);
			const CVector r0(cy, sy, 0.0f);
			const CVector u0(sy * sp, -cy * sp, cp);
			const CVector rightV = r0 * cr - u0 * sr;
			const CVector upV = r0 * sr + u0 * cr;

			CMatrix &hm = heli->GetMatrix();
			hm.GetRight() = rightV;
			hm.GetForward() = fwd;
			hm.GetUp() = upV;
			hm.GetPosition() = safePos;
			heli->m_vecMoveSpeed = CVector(hs.velocity.x / 50.0f, hs.velocity.y / 50.0f, hs.velocity.z / 50.0f);
			heli->m_fSearchLightX = hs.spotlightTarget.x;
			heli->m_fSearchLightY = hs.spotlightTarget.y;
			heli->m_fSearchLightIntensity = std::clamp(hs.searchLightIntensity, 0.0f, 1.0f);
			if(hs.Scorched() || hs.phase == HELI_PHASE_TAIL_OFF)
				heli->bRenderScorched = true;
			hm.UpdateRW();
			heli->UpdateRwFrame();
			heli->RemoveAndAdd();

			// Render authentic GTA III CHeli searchlight shadow disc, nose headlight flare & blinking red tail strobe.
			heli->PreRenderAlways();

			// Stage-1 authentic GTA III tail-break & scorch when shot down.
			if(hs.phase == HELI_PHASE_TAIL_OFF && !gRemotePoliceHeliTailDetached[slot]){
				gRemotePoliceHeliTailDetached[slot] = true;
				heli->SpawnFlyingComponent(HELI_BACKROTOR);
				heli->SpawnFlyingComponent(HELI_TAIL);
				heli->bRenderScorched = true;
				CExplosion::AddExplosion(nil, nil, EXPLOSION_HELI, safePos - fwd * 2.5f, 0);
			}

			// Authentic megaphone shout when the sweeping spotlight locks onto the local player.
			if(hs.searchLightIntensity >= 0.9f && heli->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised()){
				if(CPlayerPed *lp = FindPlayerPed()){
					const CVector lpPos = lp->GetPosition();
					const float dx = lpPos.x - hs.spotlightTarget.x;
					const float dy = lpPos.y - hs.spotlightTarget.y;
					if(dx * dx + dy * dy <= 49.0f && (nowMs - gRemotePoliceHeliLastShoutMs[slot]) >= 6500u){
						gRemotePoliceHeliLastShoutMs[slot] = nowMs;
						DMAudio.PlayOneShot(heli->m_audioEntityId, SOUND_PED_HELI_PLAYER_FOUND, 0.0f);
					}
				}
			}

			if((hs.phase == HELI_PHASE_SMOKING || hs.phase == HELI_PHASE_CRASHING || hs.phase == HELI_PHASE_TAIL_OFF) &&
			   (nowMs - gLastRemoteHeliSmokeMs) >= 65u){
				gLastRemoteHeliSmokeMs = nowMs;
				CParticle::AddParticle(PARTICLE_CARFLAME_SMOKE, safePos, CVector(0.0f, 0.0f, 0.35f));
				if(hs.phase == HELI_PHASE_CRASHING || hs.phase == HELI_PHASE_TAIL_OFF)
					CParticle::AddParticle(PARTICLE_CARFLAME, safePos, CVector(0.0f, 0.0f, 0.12f), nil, 1.4f);
			}
		}
	}
}

void DisengageLocalPolicePursuit(CPlayerPed *localPed)
{
	if(localPed != nil && localPed->m_pWanted != nil)
		localPed->m_pWanted->ResetPolicePursuit();

	const uint8_t localPid = gClient ? gClient->LocalPlayerId() : kInvalidPlayerId;
	if(CPedPool *pPool = CPools::GetPedPool()){
		const int32 n = pPool->GetSize();
		for(int32 i = 0; i < n; ++i){
			CPed *p = pPool->GetSlot(i);
			if(p == nil || p->m_nPedType != PEDTYPE_COP || p->CharCreatedBy != RANDOM_CHAR || p->DyingOrDead())
				continue;
			CCopPed *cop = static_cast<CCopPed *>(p);
			if(cop->m_bIsInPursuit ||
			   cop->m_objective == OBJECTIVE_KILL_CHAR_ON_FOOT ||
			   cop->m_objective == OBJECTIVE_KILL_CHAR_ANY_MEANS ||
			   cop->m_nPedState == PED_ARREST_PLAYER ||
			   cop->m_nPedState == PED_ATTACK){
				cop->ClearPursuit();
				cop->ClearObjective();
				if(!cop->bInVehicle){
					cop->SetIdle();
					cop->SetWanderPath(CGeneral::GetRandomNumber() & 7);
				}
			}
		}
	}
	if(CVehiclePool *vPool = CPools::GetVehiclePool()){
		const int32 n = vPool->GetSize();
		for(int32 i = 0; i < n; ++i){
			CVehicle *v = vPool->GetSlot(i);
			if(v == nil || !v->bIsLawEnforcer || !v->IsCar() || v->GetStatus() == STATUS_WRECKED)
				continue;
			if(VehicleHasPlayerOccupant(v))
				continue;
			const int32 ref = CPools::GetVehicleRef(v);
			if(auto it = gVehRefToNetId.find(ref); it != gVehRefToNetId.end()){
				const ManagedNetEntity *me = gClient ? gClient->FindEntity(it->second) : nullptr;
				if(me != nullptr && me->ownerPlayerId != localPid)
					continue; // Don't overwrite a remote player's police cruiser.
			}
			v->m_bSirenOrAlarm = false;
			if(v->pDriver != nil && !v->pDriver->IsPlayer() && !v->pDriver->DyingOrDead()){
				const uint8 msn = v->AutoPilot.m_nCarMission;
				if(msn == MISSION_RAMPLAYER_FARAWAY || msn == MISSION_RAMPLAYER_CLOSE ||
				   msn == MISSION_BLOCKPLAYER_FARAWAY || msn == MISSION_BLOCKPLAYER_CLOSE ||
				   msn == MISSION_BLOCKCAR_FARAWAY || msn == MISSION_STOP_FOREVER ||
				   msn == MISSION_NONE){
					CCarCtrl::JoinCarWithRoadSystem(v);
					v->AutoPilot.m_nCarMission = MISSION_CRUISE;
					v->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_STOP_FOR_CARS;
					v->AutoPilot.m_nCruiseSpeed = 14;
				}
			}
		}
	}
}

void SyncWantedAndWaveState(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	const SessionManifest &m = gClient->ServerManifest();
	CPlayerPed *localPed = FindPlayerPed();
	WorldSession::allowHighStarEvasionDecay = m.highStarEvasionDecay;

	if(m.wanted == WantedPolicy::Disabled || m.mode == GameModeId::WaveSurvival){
		if(CWanted::MaximumWantedLevel != 0)
			CWanted::SetMaximumWantedLevel(0);
		if(localPed != nil && localPed->m_pWanted != nil &&
		   (localPed->m_pWanted->GetWantedLevel() > 0 || localPed->m_pWanted->m_CurrentCops > 0)){
			localPed->m_pWanted->SetWantedLevel(0);
			DisengageLocalPolicePursuit(localPed);
		}
		gLastAppliedWantedStars = 0;
		gOwnEarnedWantedStars = 0;
		gLocalWantedBorrowed = false;
	}else{
		const uint8_t capStars = std::clamp<uint8_t>(m.maxWantedStars, 1u, 6u);
		if(CWanted::MaximumWantedLevel != static_cast<int32>(capStars))
			CWanted::SetMaximumWantedLevel(static_cast<int32>(capStars));
		if(localPed != nil && localPed->m_pWanted != nil){
			const uint8_t curWbState = CWorld::Players[CWorld::PlayerInFocus].m_WBState;
			const bool localBusted = (localPed->m_nPedState == PED_ARRESTED) || (curWbState == WBSTATE_BUSTED);
			const bool localDead = localPed->DyingOrDead() || localPed->m_fHealth <= 0.0f || (curWbState == WBSTATE_WASTED);
			if(localDead){
				if(localPed->m_pWanted->GetWantedLevel() > 0 || localPed->m_pWanted->m_CurrentCops > 0 ||
				   gLastAppliedWantedStars > 0){
					localPed->m_pWanted->SetWantedLevel(0);
					DisengageLocalPolicePursuit(localPed);
					ArmAllWantedPeerHolds(0u, nowMs);
				}
				gLastAppliedWantedStars = 0;
				gOwnEarnedWantedStars = 0;
				gLocalWantedBorrowed = false;
				if(gLastReportedWantedStars != 0){
					gLastReportedWantedStars = 0;
					gClient->ReportLocalWantedLevel(0u);
				}
			}else if(localBusted){
				// Hold wanted level steady during the 4s native WBSTATE_BUSTED fade so
				// CGameLogic::Update() computes the authentic bail fine and then resets stars to 0.
				ArmAllWantedPeerHolds(0u, nowMs);
				gLocalWantedBorrowed = false;
				if(gLastReportedWantedStars != 0){
					gLastReportedWantedStars = 0;
					gClient->ReportLocalWantedLevel(0u);
				}
			}else{
				const uint8_t engineStars = static_cast<uint8_t>(
					std::clamp<int>(localPed->m_pWanted->GetWantedLevel(), 0, 6));

				// If local death/bust/bribe/respray just lowered our stars, hold remote peers for 3 s
				// so stale in-flight 40 ms snapshots cannot resurrect cleared stars.
				if(engineStars < gLastAppliedWantedStars){
					ArmAllWantedPeerHolds(engineStars, nowMs);
					if(engineStars == 0u)
						DisengageLocalPolicePursuit(localPed);
				}

				uint8_t vehicleCoOccupantMax = 0;
				uint8_t sessionNonBorrowedMax = 0;
				const uint16_t myVehId = gClient->LocalVehicleId();
				for(const auto &kv : gRemoteProxies){
					const NetVrRigSnapshot &rig = kv.second.lastSampled;
					const uint8_t counted = CountedWantedLevel(
						gWantedPeerHolds[kv.first], rig.WantedStars(), nowMs);
					if(!rig.WantedBorrowed())
						sessionNonBorrowedMax = std::max<uint8_t>(sessionNonBorrowedMax, counted);
					if(myVehId != kInvalidEntityId && rig.inVehicle && rig.vehicleNetId == myVehId)
						vehicleCoOccupantMax = std::max<uint8_t>(vehicleCoOccupantMax, counted);
				}
				if(m.wanted == WantedPolicy::SharedCoop){
					const uint8_t serverStars = CountedWantedLevel(
						gServerWantedHold, gClient->EffectiveWantedStars(), nowMs);
					sessionNonBorrowedMax = std::max<uint8_t>(sessionNonBorrowedMax, serverStars);
				}

				WantedPlanInput planIn{};
				planIn.policy = m.wanted;
				planIn.engineStars = engineStars;
				planIn.lastAppliedStars = gLastAppliedWantedStars;
				planIn.ownEarnedStars = gOwnEarnedWantedStars;
				planIn.maxWantedStars = capStars;
				planIn.vehicleCoOccupantMaxStars = vehicleCoOccupantMax;
				planIn.sessionNonBorrowedMaxStars = sessionNonBorrowedMax;

				const WantedPlanOutput plan = PlanWanted(planIn);
				if(plan.shouldWriteEngine){
					localPed->m_pWanted->SetWantedLevel(plan.targetStars);
					if(plan.targetStars == 0u)
						DisengageLocalPolicePursuit(localPed);
				}else if(plan.targetStars == 0u && localPed->m_pWanted->m_CurrentCops > 0){
					DisengageLocalPolicePursuit(localPed);
				}
				gLastAppliedWantedStars = plan.newAppliedStars;
				gOwnEarnedWantedStars = plan.newOwnEarnedStars;
				gLocalWantedBorrowed = plan.isBorrowed;

				if(plan.targetStars != gLastReportedWantedStars){
					gLastReportedWantedStars = plan.targetStars;
					gClient->ReportLocalWantedLevel(plan.targetStars);
				}
			}
		}
	}

	// Stealth ruleset atmospheric default: Nighttime (23:00) + Foggy weather for ambush tension.
	if(IsStealthRadarMode(m.mode) && !gStealthAtmosphereApplied){
		gStealthAtmosphereApplied = true;
		CClock::SetGameClock(23, 0);
		CWeather::ForceWeatherNow(WEATHER_FOGGY);
		ShowModeHudBanner("STEALTH RULESET - SILENT BAT TAKEDOWNS +25", 3200u, SOUND_PART_MISSION_COMPLETE);
	}

	if(m.mode == GameModeId::WaveSurvival){
		const WaveState &ws = gClient->CurrentWaveState();
		if(ws.waveNumber > 0 && ws.waveNumber != gLastNotifiedWave){
			gLastNotifiedWave = ws.waveNumber;
			gLastNotifiedIntermission = false;
			gLastNotifiedWaveWiped = false;
			char msg[96];
			std::snprintf(msg, sizeof(msg), "WAVE %u - %s (%u ENEMIES | %u LIVES)",
			              static_cast<unsigned>(ws.waveNumber),
			              WaveFactionName(ws.faction),
			              static_cast<unsigned>(ws.totalEnemies),
			              static_cast<unsigned>(ws.teamLivesRemaining));
			PushNetPager(msg);
			ShowModeHudBanner(msg, 3200u, SOUND_PART_MISSION_COMPLETE);
		}else if(ws.intermission && !gLastNotifiedIntermission){
			gLastNotifiedIntermission = true;
			if(ws.teamWiped){
				gLastNotifiedWaveWiped = true;
				char wmsg[96];
				std::snprintf(wmsg, sizeof(wmsg), "TEAM WIPED ON WAVE %u - RESTARTING!",
				              static_cast<unsigned>(ws.waveNumber));
				PushNetPager(wmsg);
				ShowModeHudBanner(wmsg, 4500u, SOUND_FRONTEND_FAIL);
				if(localPed != nil){
					localPed->m_fHealth = 100.0f;
					localPed->m_fArmour = 50.0f;
					GrantModeStarterLoadout(m.mode, gClient->LocalTeamId(), localPed, false);
				}
			}else{
				if(ws.resupplyGranted && localPed != nil){
					localPed->m_fHealth = 100.0f;
					localPed->m_fArmour = 100.0f;
					GrantModeStarterLoadout(m.mode, gClient->LocalTeamId(), localPed, false);
				}
				PushNetPager("WAVE CLEARED - HEALTH, ARMOUR & AMMO RESUPPLIED");
				ShowModeHudBanner("WAVE CLEARED - FULL RESUPPLY!", 3000u, SOUND_PART_MISSION_COMPLETE);
				VrScripting::NotifyMultiplayerEvent("wave_cleared", static_cast<int>(ws.waveNumber), 0);
			}
		}

		// Red radar blips for all active Wave Survival combatants so stragglers are always trackable.
		if(gLastMultiBlipRefreshMs == 0u || nowMs - gLastMultiBlipRefreshMs >= 1000u){
			gLastMultiBlipRefreshMs = nowMs;
			for(int32 b : gExtraObjectiveBlips){
				if(b != 0) CRadar::ClearBlip(b);
			}
			gExtraObjectiveBlips.clear();
			CPedPool *pPool = CPools::GetPedPool();
			for(const auto &ekv : gClient->KnownEntities()){
				const ManagedNetEntity &ent = ekv.second;
				if(ent.destroyed || ent.kind != NetEntityKind::AmbientPed ||
				   ent.pedType != static_cast<uint8_t>(AmbientPedKind::WaveEnemy))
					continue;
				CVector blipPos(ent.position.x, ent.position.y, ent.position.z);
				if(auto wIt = gWorldEntities.find(ent.entityId); wIt != gWorldEntities.end() && wIt->second.poolRef >= 0 && pPool != nil){
					if(CPed *ep = pPool->GetAt(wIt->second.poolRef))
						blipPos = ep->GetPosition();
				}
				gExtraObjectiveBlips.push_back(CRadar::SetCoordBlip(
					BLIP_COORD, blipPos, 0, BLIP_DISPLAY_BLIP_ONLY));
			}
		}
	}

	// Handle player team-change confirmation from server (TeamSelectRequest / Auto-Balance).
	uint8_t newLocalTeam = 0u;
	if(gClient->PopLocalTeamChanged(newLocalTeam)){
		const char *teamLabel = (m.mode == GameModeId::CopsAndCrooks)
			? ((newLocalTeam % 2u) == 0u ? "CROOKS" : "COPS")
			: ((newLocalTeam % 2u) == 0u ? "RED TEAM" : "BLUE TEAM");
		char tmsg[64];
		std::snprintf(tmsg, sizeof(tmsg), "JOINED %s", teamLabel);
		ShowModeHudBanner(tmsg, 2200u, SOUND_CLOCK_TICK);
		if(gInitialArenaSpawnDone && localPed != nil){
			SpawnLocalPlayerForMode(m.mode, m.arena, gClient->LocalPlayerId(), newLocalTeam);
		}
	}

	// Auto-seat Cops 'n' Crooks crew passengers (including The Boss in Seat 1!) into their team's crew car.
	if(gPendingCrewPassengerUntilMs != 0u && localPed != nil){
		if(IsLocalPlayerPassenger() || localPed->bInVehicle || nowMs >= gPendingCrewPassengerUntilMs){
			gPendingCrewPassengerUntilMs = 0u;
			gPendingCrewPassengerModel = 0;
			gPendingCrewPassengerSeat = 7;
		}else if(nowMs - gLastCrewSeatReqMs >= 250u){
			gLastCrewSeatReqMs = nowMs;
			const CVector lp = localPed->GetPosition();
			CVehiclePool *vPool = CPools::GetVehiclePool();
			uint16_t bestVehId = kInvalidEntityId;
			float bestDistSq = 45.0f * 45.0f;
			for(const auto &wkv : gWorldEntities){
				if(wkv.second.kind != NetEntityKind::Vehicle || wkv.second.poolRef < 0 || vPool == nil)
					continue;
				CVehicle *v = vPool->GetAt(wkv.second.poolRef);
				if(v == nil || v->GetModelIndex() != gPendingCrewPassengerModel || v->GetStatus() == STATUS_WRECKED)
					continue;
				if(const ManagedNetEntity *me = gClient->FindEntity(wkv.first)){
					const uint8_t occ = me->seatOccupants[gPendingCrewPassengerSeat];
					if(occ != kInvalidPlayerId && occ != gClient->LocalPlayerId())
						continue;
				}
				const CVector vp = v->GetPosition();
				const float d2 = (vp.x - lp.x) * (vp.x - lp.x) + (vp.y - lp.y) * (vp.y - lp.y);
				if(d2 < bestDistSq){
					bestDistSq = d2;
					bestVehId = wkv.first;
				}
			}
			if(bestVehId != kInvalidEntityId){
				gClient->RequestVehicleSeat(bestVehId, gPendingCrewPassengerSeat, 4u);
			}
		}
	}

	// Unified match lifecycle banners, staging wait notices, countdown audio, grid/head-start freeze & round reset.
	if(IsPvpCombatMode(m.mode)){
		const MatchLifecycleState &ms = gClient->CurrentMatchState();
		if(ms.phase == MatchPhase::WaitingForTeams){
			if(gLastNotifiedMatchPhase != MatchPhase::WaitingForTeams ||
			   ms.waitReason != gLastNotifiedWaitReason ||
			   ms.connectedPlayers != gLastNotifiedWaitCount){
				gLastNotifiedWaitReason = ms.waitReason;
				gLastNotifiedWaitCount = ms.connectedPlayers;
				char wmsg[96];
				if(ms.waitReason == MatchWaitReason::NeedCrewMembers){
					std::snprintf(wmsg, sizeof(wmsg), "STAGING: NEED 2+ CROOKS & 2+ COPS (CRK %u / COP %u)",
					              unsigned(ms.team0Count), unsigned(ms.team1Count));
				}else if(ms.waitReason == MatchWaitReason::TeamsUnbalanced){
					if(m.mode == GameModeId::CopsAndCrooks)
						std::snprintf(wmsg, sizeof(wmsg), "TEAMS UNBALANCED (CRK %u vs COP %u) - SWITCH TEAM",
						              unsigned(ms.team0Count), unsigned(ms.team1Count));
					else
						std::snprintf(wmsg, sizeof(wmsg), "TEAMS UNBALANCED (RED %u vs BLU %u) - SWITCH TEAM",
						              unsigned(ms.team0Count), unsigned(ms.team1Count));
				}else{
					std::snprintf(wmsg, sizeof(wmsg), "WAITING FOR PLAYERS (%u/%u) TO START MATCH",
					              unsigned(ms.connectedPlayers), unsigned(ms.minPlayersRequired));
				}
				ShowModeHudBanner(wmsg, 3500u, SOUND_CLOCK_TICK);
			}
		}else if(ms.phase == MatchPhase::Countdown){
			if(gLastNotifiedMatchPhase != MatchPhase::Countdown || ms.roundNumber != gLastNotifiedMatchRound){
				gPendingCountdownRoundSpawn = true;
				gLastMatchCountdownSec = 0xFFFFu;
			}
			if(gPendingCountdownRoundSpawn && localPed != nil){
				const auto &os = gClient->CurrentObjectiveState();
				bool objReady = !IsObjectiveGameMode(m.mode);
				if(!objReady && gClient->HasReceivedObjectiveState() &&
				   !os.roundEnded && os.roundNumber == ms.roundNumber){
					objReady = (m.mode != GameModeId::CopsAndCrooks) || !os.crewAssignments.empty();
				}
				if(objReady){
					gPendingCountdownRoundSpawn = false;
					gLastNotifiedMatchRound = ms.roundNumber;
					if(IsObjectiveGameMode(m.mode)){
						gLastNotifiedObjectiveRound = os.roundNumber;
						gLastNotifiedObjectiveEnded = false;
					}
					// Always clear the once-per-round crew car guard when a fresh round's Countdown spawns players,
					// so Round 2+, Bonus Tiebreakers, and 1-round Series Restarts ALWAYS spawn fresh crew cars!
					gCrewCarSpawnedForRound = 0u;
					gModeRoleIntroShown = false;
					gPrevCaptainAlive = true;
					gPrevBossIntelStale = false;
					localPed->m_fHealth = 100.0f;
					SpawnLocalPlayerForMode(m.mode, m.arena, gClient->LocalPlayerId(), gClient->LocalTeamId());
				}
			}
			// Freeze GTA Race cars on the starting grid, hold Cops for the full 5 s Crooks head start,
			// and briefly hold Crooks during the first ~1-2 s of Countdown (remainingSec >= 4) so Seat 1..3
			// passengers (including the Boss!) finish auto-seating before the Crooks Driver can pull away!
			const bool isCnCCrooks = (m.mode == GameModeId::CopsAndCrooks && (gClient->LocalTeamId() % 2u) == 0u);
			const bool isCnCCops = (m.mode == GameModeId::CopsAndCrooks && (gClient->LocalTeamId() % 2u) == 1u);
			const bool holdCrooksBoarding = isCnCCrooks && (ms.remainingSec >= 4u || gPendingCrewPassengerModel != 0u);
			const bool holdGridCar = (m.mode == GameModeId::GtaRace) || isCnCCops || holdCrooksBoarding;
			if(holdGridCar && localPed != nil){
				if(localPed->bInVehicle && localPed->m_pMyVehicle != nil){
					localPed->m_pMyVehicle->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
					localPed->m_pMyVehicle->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
					localPed->m_pMyVehicle->m_fGasPedal = 0.0f;
					localPed->m_pMyVehicle->m_fBrakePedal = 1.0f;
				}else if(m.mode == GameModeId::CopsAndCrooks){
					localPed->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
				}
			}else if(isCnCCrooks && localPed != nil && localPed->bInVehicle && localPed->m_pMyVehicle != nil){
				localPed->m_pMyVehicle->m_fBrakePedal = 0.0f;
				localPed->m_pMyVehicle->SetStatus(STATUS_PLAYER);
			}
			if(ms.remainingSec != gLastMatchCountdownSec){
				gLastMatchCountdownSec = ms.remainingSec;
				char msg[96];
				if(isCnCCops)
					std::snprintf(msg, sizeof(msg), "CROOKS HEAD START - COPS RELEASE IN %u...", unsigned(ms.remainingSec));
				else if(isCnCCrooks && ms.remainingSec >= 4u)
					std::snprintf(msg, sizeof(msg), "CREW BOARDING... HEAD START IN %u", unsigned(ms.remainingSec - 3u));
				else if(isCnCCrooks && ms.remainingSec == 3u)
					std::snprintf(msg, sizeof(msg), "GO! CROOKS HEAD START (%us BEFORE COPS)!", unsigned(ms.remainingSec));
				else if(isCnCCrooks)
					std::snprintf(msg, sizeof(msg), "COPS RELEASE IN %u...", unsigned(ms.remainingSec));
				else if(m.mode == GameModeId::GtaRace)
					std::snprintf(msg, sizeof(msg), "RACE STARTING IN %u...", unsigned(ms.remainingSec));
				else
					std::snprintf(msg, sizeof(msg), "ROUND %u STARTING IN %u...", unsigned(ms.roundNumber), unsigned(ms.remainingSec));
				ShowModeHudBanner(msg, 1100u, SOUND_CLOCK_TICK);
			}
		}else if(ms.phase == MatchPhase::Active && gLastNotifiedMatchPhase == MatchPhase::Countdown){
			if(localPed != nil && localPed->bInVehicle && localPed->m_pMyVehicle != nil){
				localPed->m_pMyVehicle->m_fBrakePedal = 0.0f;
				localPed->m_pMyVehicle->SetStatus(STATUS_PLAYER);
			}
			gLastActiveMatchRemSec = ms.remainingSec;
			ShowModeHudBanner(m.mode == GameModeId::GtaRace ? "GO! GO! GO!" : "FIGHT!", 1800u, SOUND_PART_MISSION_COMPLETE);
		}else if(ms.phase == MatchPhase::Active){
			if(gLastActiveMatchRemSec <= 5u && ms.remainingSec >= 55u){
				PushNetPager("TIED! +60s OVERTIME!");
				ShowModeHudBanner("OVERTIME! +60 SECONDS!", 3500u, SOUND_PART_MISSION_COMPLETE);
			}
			gLastActiveMatchRemSec = ms.remainingSec;
		}else if(!IsObjectiveGameMode(m.mode) && ms.phase == MatchPhase::PostMatch && gLastNotifiedMatchPhase != MatchPhase::PostMatch){
			char msg[96];
			if(ms.winnerIdOrTeam == kInvalidPlayerId){
				std::snprintf(msg, sizeof(msg), "MATCH OVER - DRAW! (%u PTS)",
				              static_cast<unsigned>(ms.winnerScore));
			}else if(ms.winnerIsTeam){
				std::snprintf(msg, sizeof(msg), "MATCH OVER - %s TEAM WINS (%u PTS)",
				              (ms.winnerIdOrTeam == 0u) ? "RED" : "BLUE",
				              static_cast<unsigned>(ms.winnerScore));
			}else{
				std::snprintf(msg, sizeof(msg), "MATCH OVER - P%u WINS (%u PTS)",
				              static_cast<unsigned>(ms.winnerIdOrTeam),
				              static_cast<unsigned>(ms.winnerScore));
			}
			PushNetPager(msg);
			ShowModeHudBanner(msg, 5000u, SOUND_PART_MISSION_COMPLETE);
		}
		gLastNotifiedMatchPhase = ms.phase;
	}

	// Render ground-snapped 3D GTA III cylinders, event alerts & multi-blip radar for all objective modes.
	if(IsObjectiveGameMode(m.mode)){
		const auto &os = gClient->CurrentObjectiveState();
		const uint8_t localPid = gClient->LocalPlayerId();
		const uint8_t localTeam = gClient->LocalTeamId();

		// One-time role intro banner per round so every player immediately knows their rotated role.
		if(!gModeRoleIntroShown && gInitialArenaSpawnDone &&
		   gClient->CurrentMatchState().phase != MatchPhase::WaitingForTeams){
			gModeRoleIntroShown = true;
			if(os.mode == GameModeId::CopsAndCrooks){
				const char *prefix = os.isBonusTiebreakerRound ? "BONUS TIEBREAKER! " : "";
				char roleBuf[112];
				if((localTeam % 2u) == 0u){
					if(localPid == os.bossPlayerId)
						std::snprintf(roleBuf, sizeof(roleBuf), "%sYOU ARE THE BOSS - REACH GREEN GETAWAY!", prefix);
					else
						std::snprintf(roleBuf, sizeof(roleBuf), "%sCROOKS - DRIVE & ESCORT THE BOSS!", prefix);
				}else{
					if(localPid == os.captainPlayerId)
						std::snprintf(roleBuf, sizeof(roleBuf), "%sYOU ARE POLICE CAPTAIN - STAY ALIVE TO TRACK BOSS!", prefix);
					else
						std::snprintf(roleBuf, sizeof(roleBuf), "%sCOPS - PROTECT CAPTAIN & ELIMINATE THE BOSS!", prefix);
				}
				ShowModeHudBanner(roleBuf, 4200u, SOUND_PART_MISSION_COMPLETE);
			}else if(os.mode == GameModeId::FenTy5_CaptureTheFlag){
				ShowModeHudBanner((localTeam % 2u) == 0u
					? "RED TEAM: STEAL THE BLUE FLAG & RETURN HOME!"
					: "BLUE TEAM: STEAL THE RED FLAG & RETURN HOME!", 3500u, SOUND_PART_MISSION_COMPLETE);
			}else if(os.mode == GameModeId::FenTy7_Domination){
				ShowModeHudBanner("DOMINATION: CAPTURE ZONES A-E! HOLD ALL 5 FOR 30s TO WIN!", 3800u, SOUND_PART_MISSION_COMPLETE);
			}else if(os.mode == GameModeId::FenTy4_StashTheCash){
				ShowModeHudBanner("STASH THE CASH: GRAB BRIEFCASES & BANK AT YELLOW STASH!", 3500u, SOUND_PART_MISSION_COMPLETE);
			}else if(os.mode == GameModeId::FenTy6_RatRace){
				char rbuf[88];
				std::snprintf(rbuf, sizeof(rbuf), "RAT RACE: HOLD THE GOLDEN BULLION FOR %u SECONDS!",
				              unsigned(os.ratTargetScore));
				ShowModeHudBanner(rbuf, 3500u, SOUND_PART_MISSION_COMPLETE);
			}else if(os.mode == GameModeId::GtaRace){
				ShowModeHudBanner("GTA RACE: HIT ALL CHECKPOINTS - WEAPONS ALLOWED!", 3500u, SOUND_PART_MISSION_COMPLETE);
			}
		}

		// Live mode event transitions (CTF alerts + persistent Classic/Immersive flag HUD,
		// 5-zone Battlefront Domination progress/lockdown, Stash rotation, Race checkpoints).
		if(os.mode == GameModeId::FenTy5_CaptureTheFlag){
			for(int t = 0; t < 2; ++t){
				const char *flagName = (t == 0) ? "RED" : "BLUE";
				const char *enemyName = (t == 0) ? "BLUE" : "RED";
				const bool isMyTeamFlag = (static_cast<uint8_t>(t) == (localTeam % 2u));
				if(os.teamCaptures[t] > gPrevCtfCaptures[t]){
					char cmsg[96];
					std::snprintf(cmsg, sizeof(cmsg), "%s TEAM CAPTURED THE FLAG! (%u/%u)",
					              flagName, unsigned(os.teamCaptures[t]), unsigned(os.captureLimit));
					ShowModeHudBanner(cmsg, 3000u, SOUND_PART_MISSION_COMPLETE);
				}else if(os.flagStatus[t] != gPrevCtfFlagStatus[t]){
					char fmsg[96];
					int snd = SOUND_CLOCK_TICK;
					if(os.flagStatus[t] == CtfFlagStatus::Carried){
						std::snprintf(fmsg, sizeof(fmsg), "%s TEAM TOOK THE %s FLAG!", enemyName, flagName);
						snd = isMyTeamFlag ? SOUND_FRONTEND_FAIL : SOUND_PART_MISSION_COMPLETE;
					}else if(os.flagStatus[t] == CtfFlagStatus::Dropped){
						std::snprintf(fmsg, sizeof(fmsg), "%s FLAG DROPPED!", flagName);
					}else{
						std::snprintf(fmsg, sizeof(fmsg), "%s FLAG RETURNED TO BASE!", flagName);
					}
					ShowModeHudBanner(fmsg, 2800u, snd);
				}
				gPrevCtfFlagStatus[t] = os.flagStatus[t];
				gPrevCtfCaptures[t] = os.teamCaptures[t];
			}
			// Clear persistent flag-taken HUD indicator in BOTH Classic HUD & Immersive VR HUD!
			const uint8_t myTeam = static_cast<uint8_t>(localTeam % 2u);
			const uint8_t enemyTeam = static_cast<uint8_t>(1u - myTeam);
			const bool bothFlagsTaken =
				(os.flagStatus[0] == CtfFlagStatus::Carried && os.flagStatus[1] == CtfFlagStatus::Carried);
			if(os.flagStatus[enemyTeam] == CtfFlagStatus::Carried && os.carrierPlayerId[enemyTeam] == localPid){
				if(bothFlagsTaken){
					ShowPersistentModeHudTip("BOTH FLAGS TAKEN! KILL ENEMY CARRIER TO SCORE!", nowMs, 550u);
				}else{
					ShowPersistentModeHudTip(myTeam == 0u
						? "YOU HAVE THE BLUE FLAG! RETURN TO RED BASE!"
						: "YOU HAVE THE RED FLAG! RETURN TO BLUE BASE!", nowMs, 550u);
				}
			}else if(os.flagStatus[myTeam] == CtfFlagStatus::Carried){
				char hmsg[112];
				std::snprintf(hmsg, sizeof(hmsg), "ALERT: %s FLAG TAKEN BY P%u! STOP THEM!",
					myTeam == 0u ? "RED" : "BLUE", unsigned(os.carrierPlayerId[myTeam]));
				ShowPersistentModeHudTip(hmsg, nowMs, 550u);
			}else if(os.flagStatus[enemyTeam] == CtfFlagStatus::Carried){
				char hmsg[112];
				std::snprintf(hmsg, sizeof(hmsg), "ESCORT P%u CARRYING THE %s FLAG!",
					unsigned(os.carrierPlayerId[enemyTeam]), enemyTeam == 0u ? "RED" : "BLUE");
				ShowPersistentModeHudTip(hmsg, nowMs, 650u);
			}else if(os.flagStatus[0] == CtfFlagStatus::Dropped || os.flagStatus[1] == CtfFlagStatus::Dropped){
				const bool rDrop = (os.flagStatus[0] == CtfFlagStatus::Dropped);
				ShowPersistentModeHudTip(rDrop
					? "RED FLAG DROPPED ON THE STREET!"
					: "BLUE FLAG DROPPED ON THE STREET!", nowMs, 750u);
			}
		}else if(os.mode == GameModeId::FenTy7_Domination){
			static constexpr char kZoneLetters[ObjectiveStateSnapshot::kDomZoneCount] = { 'A', 'B', 'C', 'D', 'E' };
			for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
				if(os.domOwnerTeam[z] != gPrevDomOwner[z]){
					char dmsg[96];
					if(os.domOwnerTeam[z] < 2u){
						std::snprintf(dmsg, sizeof(dmsg), "%s TEAM CAPTURED ZONE %c!",
						              os.domOwnerTeam[z] == 0u ? "RED" : "BLUE", kZoneLetters[z]);
						ShowModeHudBanner(dmsg, 2600u, SOUND_PART_MISSION_COMPLETE);
					}else if(gPrevDomOwner[z] < 2u){
						std::snprintf(dmsg, sizeof(dmsg), "ZONE %c NEUTRALIZED!", kZoneLetters[z]);
						ShowModeHudBanner(dmsg, 2200u, SOUND_CLOCK_TICK);
					}
				}
				gPrevDomOwner[z] = os.domOwnerTeam[z];
				if(localPed != nil && !localPed->DyingOrDead()){
					const CVector lp = localPed->GetPosition();
					const float dx = lp.x - os.domZonePos[z].x;
					const float dy = lp.y - os.domZonePos[z].y;
					if(dx * dx + dy * dy <= 6.8f * 6.8f && nowMs - gLastDomProgressBannerMs >= 600u){
						gLastDomProgressBannerMs = nowMs;
						const uint8_t myT = static_cast<uint8_t>(localTeam % 2u);
						const int prog = static_cast<int>(os.domProgress[z]);
						const int pct = std::abs(prog);
						const bool contested = (os.domContestedMask & static_cast<uint8_t>(1u << z)) != 0u;
						char pmsg[96];
						if(contested){
							std::snprintf(pmsg, sizeof(pmsg), "ZONE %c CONTESTED! (%d%%)", kZoneLetters[z], pct);
						}else if(os.domOwnerTeam[z] == myT && pct >= 100){
							std::snprintf(pmsg, sizeof(pmsg), "HOLDING ZONE %c (SECURED)", kZoneLetters[z]);
						}else if((myT == 0u && prog > 0) || (myT == 1u && prog < 0)){
							// Draining enemy zone from 100% -> 0% (Neutral) first!
							std::snprintf(pmsg, sizeof(pmsg), "NEUTRALIZING ZONE %c... %d%% LEFT", kZoneLetters[z], pct);
						}else{
							std::snprintf(pmsg, sizeof(pmsg), "CAPTURING ZONE %c... %d%%", kZoneLetters[z], pct);
						}
						ShowModeHudBanner(pmsg, 850u, SOUND_CLOCK_TICK);
					}
				}
			}
			// 5-Zone Total Domination 30-second Lockdown Countdown!
			if(os.domLockdownTeam < 2u && !os.roundEnded){
				if(os.domLockdownTeam != gPrevDomLockdownTeam || os.domLockdownRemainingSec != gPrevDomLockdownSec){
					char lmsg[112];
					const char *holdName = (os.domLockdownTeam == 0u) ? "RED" : "BLUE";
					if(os.domLockdownTeam == (localTeam % 2u))
						std::snprintf(lmsg, sizeof(lmsg), "ALL 5 ZONES HELD! VICTORY IN %us!", unsigned(os.domLockdownRemainingSec));
					else
						std::snprintf(lmsg, sizeof(lmsg), "%s HOLDS ALL 5 ZONES! NEUTRALIZE 1 IN %us!", holdName, unsigned(os.domLockdownRemainingSec));
					ShowPersistentModeHudTip(lmsg, nowMs, 400u);
					if(os.domLockdownRemainingSec <= 10u || os.domLockdownTeam != gPrevDomLockdownTeam)
						ShowModeHudBanner(lmsg, 1200u, SOUND_CLOCK_TICK);
				}
			}else if(gPrevDomLockdownTeam < 2u && !os.roundEnded){
				ShowModeHudBanner("LOCKDOWN BROKEN! A ZONE WAS NEUTRALIZED!", 2800u, SOUND_PART_MISSION_COMPLETE);
			}
			gPrevDomLockdownTeam = os.domLockdownTeam;
			gPrevDomLockdownSec = os.domLockdownRemainingSec;
		}else if(os.mode == GameModeId::FenTy6_RatRace){
			// Dynamic hunter warnings at 75% / 85% / 92% of custom ratTargetScore (30..180 s)!
			if(os.ratCarrierPlayerId < 32u && !os.roundEnded){
				const uint16_t tgt = std::max<uint16_t>(10u, os.ratTargetScore);
				const uint16_t w1 = static_cast<uint16_t>((tgt * 75u) / 100u);
				const uint16_t w2 = static_cast<uint16_t>((tgt * 85u) / 100u);
				const uint16_t w3 = static_cast<uint16_t>((tgt * 92u) / 100u);
				const uint16_t held = os.ratHoldScores[os.ratCarrierPlayerId];
				uint16_t thresh = 0u;
				if(held >= w3) thresh = w3;
				else if(held >= w2) thresh = w2;
				else if(held >= w1) thresh = w1;
				if(thresh > gLastRatWarnThreshold){
					gLastRatWarnThreshold = thresh;
					char wmsg[96];
					if(os.ratCarrierPlayerId == localPid)
						std::snprintf(wmsg, sizeof(wmsg), "HOLD ON! %us / %us - ALMOST THERE!", unsigned(held), unsigned(os.ratTargetScore));
					else
						std::snprintf(wmsg, sizeof(wmsg), "STOP P%u! RAT HELD %us / %us!", unsigned(os.ratCarrierPlayerId), unsigned(held), unsigned(os.ratTargetScore));
					ShowModeHudBanner(wmsg, 2400u, SOUND_CLOCK_TICK);
				}
			}else if(os.ratCarrierPlayerId == kInvalidPlayerId){
				gLastRatWarnThreshold = 0u;
			}
		}else if(os.mode == GameModeId::FenTy4_StashTheCash){
			if(gHasPrevStashZonePos){
				const float sdx = os.stashZonePos.x - gPrevStashZonePos.x;
				const float sdy = os.stashZonePos.y - gPrevStashZonePos.y;
				if(sdx * sdx + sdy * sdy > 9.0f){
					ShowModeHudBanner("CASH BANKED - STASH DROP MOVED!", 2600u, SOUND_PART_MISSION_COMPLETE);
				}
			}
			gPrevStashZonePos = os.stashZonePos;
			gHasPrevStashZonePos = true;
		}else if(os.mode == GameModeId::GtaRace){
			// GTA Online style wreck/explosion recovery: bypass hospital respawn & warp right back
			// onto the asphalt road at the last passed checkpoint inside a fresh Banshee!
			if(gClient->CurrentMatchState().phase == MatchPhase::Active && localPed != nil && !os.roundEnded){
				const bool vehWrecked = localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
					(localPed->m_pMyVehicle->GetStatus() == STATUS_WRECKED ||
					 localPed->m_pMyVehicle->bRenderScorched ||
					 localPed->m_pMyVehicle->m_fHealth <= 0.0f);
				const bool pedDeadOrWasted = localPed->DyingOrDead() || localPed->m_fHealth <= 0.0f ||
					CWorld::Players[CWorld::PlayerInFocus].m_WBState == WBSTATE_WASTED;
				if((vehWrecked || pedDeadOrWasted) && gRaceWreckRespawnAtMs == 0u){
					gRaceWreckRespawnAtMs = nowMs + 2400u;
					ShowModeHudBanner("WRECKED! RESPAWNING AT LAST CHECKPOINT...", 2400u, SOUND_FRONTEND_FAIL);
				}
				if(gRaceWreckRespawnAtMs != 0u && nowMs >= gRaceWreckRespawnAtMs){
					gRaceWreckRespawnAtMs = 0u;
					gRaceFlippedSinceMs = 0u;
					// Cancel hospital sequence and immediately reset at last passed road checkpoint.
					CWorld::Players[CWorld::PlayerInFocus].m_WBState = WBSTATE_PLAYING;
					localPed->m_fHealth = 100.0f;
					localPed->SetPedState(PED_IDLE);
					localPed->bFadeOut = false;
					gClient->SendPlayerHealthSync(100u, static_cast<uint8_t>(std::clamp(localPed->m_fArmour, 0.0f, 100.0f)), true, false);
					ResetLocalRaceVehicle();
				}else if(gRaceWreckRespawnAtMs == 0u && localPed->bInVehicle && localPed->m_pMyVehicle != nil){
					// P1-6: Auto upside-down / flipped car recovery after 3 seconds!
					CVehicle *rv = localPed->m_pMyVehicle;
					const float upZ = rv->GetUp().z;
					const float spdMps = rv->m_vecMoveSpeed.Magnitude() * 50.0f;
					if(upZ < 0.15f && spdMps < 3.0f){
						if(gRaceFlippedSinceMs == 0u){
							gRaceFlippedSinceMs = nowMs;
							ShowModeHudBanner("CAR FLIPPED! AUTO-RECOVERY IN 3s (OR USE LOVEPAD)...", 2200u, SOUND_CLOCK_TICK);
						}else if(nowMs - gRaceFlippedSinceMs >= 3000u){
							gRaceFlippedSinceMs = 0u;
							gLastRaceManualResetMs = 0u;
							ResetLocalRaceVehicle();
							ShowModeHudBanner("CAR FLIPPED - AUTO RECOVERED!", 2000u, SOUND_PART_MISSION_COMPLETE);
						}
					}else{
						gRaceFlippedSinceMs = 0u;
					}
				}else{
					gRaceFlippedSinceMs = 0u;
				}
			}
			for(const auto &rp : os.raceProgress){
				if(rp.playerId != localPid) continue;
				if(gHasPrevLocalRaceProgress &&
				   (rp.lap != gPrevLocalRaceLap || rp.nextCheckpoint != gPrevLocalRaceCp)){
					uint8_t totalRacers = 1u;
					const uint8_t rank = ComputeRaceRank(os, localPid, totalRacers);
					char rmsg[96];
					if(rp.lap > gPrevLocalRaceLap){
						std::snprintf(rmsg, sizeof(rmsg), "LAP %u/%u COMPLETE! | POS %u/%u",
						              unsigned(rp.lap), unsigned(os.targetLaps),
						              unsigned(rank), unsigned(totalRacers));
					}else{
						const uint8_t passedInLap = (os.checkpointCount > 1u)
							? (rp.nextCheckpoint == 0u ? static_cast<uint8_t>(os.checkpointCount - 1u) : static_cast<uint8_t>(rp.nextCheckpoint - 1u))
							: 0u;
						std::snprintf(rmsg, sizeof(rmsg), "CHECKPOINT %u/%u | LAP %u/%u | POS %u/%u",
						              unsigned(passedInLap), unsigned(os.checkpointCount),
						              unsigned(std::min<uint8_t>(os.targetLaps, static_cast<uint8_t>(rp.lap + 1u))),
						              unsigned(os.targetLaps),
						              unsigned(rank), unsigned(totalRacers));
					}
					ShowModeHudBanner(rmsg, 2200u, SOUND_PART_MISSION_COMPLETE);
				}
				gPrevLocalRaceLap = rp.lap;
				gPrevLocalRaceCp = rp.nextCheckpoint;
				gHasPrevLocalRaceProgress = true;
				break;
			}
		}else if(os.mode == GameModeId::CopsAndCrooks){
			// Live Captain-down & stale-intel transition alerts!
			if(gPrevCaptainAlive && !os.captainAlive && !os.roundEnded){
				if((localTeam % 2u) == 1u)
					ShowModeHudBanner("CAPTAIN DOWN! LIVE BOSS TRACKING LOST!", 3800u, SOUND_FRONTEND_FAIL);
				else
					ShowModeHudBanner("POLICE CAPTAIN ELIMINATED! COPS LOST YOUR SIGNAL!", 3800u, SOUND_PART_MISSION_COMPLETE);
			}else if(!os.captainAlive && !os.roundEnded && (localTeam % 2u) == 1u){
				if(gPrevBossIntelStale && !os.bossIntelStale)
					ShowModeHudBanner("BOSS SPOTTED NEARBY! SIGNAL UPDATED!", 2400u, SOUND_PART_MISSION_COMPLETE);
				else if(!gPrevBossIntelStale && os.bossIntelStale)
					ShowModeHudBanner("BOSS SIGNAL LOST - LAST KNOWN POS (STALE)", 2400u, SOUND_CLOCK_TICK);
			}
			gPrevCaptainAlive = os.captainAlive;
			gPrevBossIntelStale = os.bossIntelStale;
		}

		const Vec3 target = PrimaryNavigationTargetForPlayer(os, localPid, localTeam);
		// Cops see Gold (2) blip when Boss intel is live, and static Grey/White (4) blip when stale!
		const int32 objBlipColor =
			(os.mode == GameModeId::CopsAndCrooks && (localTeam % 2u) == 1u && os.bossIntelStale) ? 4 : 2;
		const float dx = target.x - gLastObjectiveBlipPos.x;
		const float dy = target.y - gLastObjectiveBlipPos.y;
		if(!gHasObjectiveBlipPos || dx * dx + dy * dy > 4.0f || objBlipColor != gLastObjectiveBlipColor){
			if(gObjectiveRadarBlip != 0)
				CRadar::ClearBlip(gObjectiveRadarBlip);
			gObjectiveRadarBlip = CRadar::SetCoordBlip(
				BLIP_COORD, CVector(target.x, target.y, target.z), objBlipColor, BLIP_DISPLAY_BLIP_ONLY);
			gLastObjectiveBlipPos = target;
			gLastObjectiveBlipColor = objBlipColor;
			gHasObjectiveBlipPos = true;
		}

		// Draw 3D world beacons & authentic GTA III objective prop models every frame.
		// NOTE: In re3, C3dMarkers::PlaceMarker ignores position/RGB updates when reusing the same
		// cylinder ID, so moving/recoloring cylinders MUST encode their position/color tag in the ID!
		constexpr uint32 kObjMarkerBase = 0x4C435600u;
		const bool stashActive = (os.mode == GameModeId::FenTy4_StashTheCash);
		const bool ctfActive = (os.mode == GameModeId::FenTy5_CaptureTheFlag);
		const bool ratActive = (os.mode == GameModeId::FenTy6_RatRace);

		// Slots 0..3: Stash the Cash Briefcase models (MI_BRIEFCASE)
		for(int i = 0; i < 4; ++i){
			const bool showBag = stashActive && ((os.activeCashMask & (1u << i)) != 0);
			EnsureCustomPickupProp(
				gObjectivePropObjRefs[i], gObjectivePropLastPos[i], gObjectivePropLastModel[i],
				showBag, MI_BRIEFCASE, os.cashPositions[i], 0.90f);
		}
		// Slots 4..5: Capture the Flag Hidden Package / SPANK models (MI_COLLECTABLE1) when on ground/base
		for(int t = 0; t < 2; ++t){
			const bool showFlag = ctfActive && (os.flagStatus[t] != CtfFlagStatus::Carried);
			EnsureCustomPickupProp(
				gObjectivePropObjRefs[4 + t], gObjectivePropLastPos[4 + t], gObjectivePropLastModel[4 + t],
				showFlag, MI_COLLECTABLE1, os.flagPos[t], 0.95f);
		}
		// Slot 6: Rat Race Golden Bullion model (MI_BULLION) when unclaimed on street
		EnsureCustomPickupProp(
			gObjectivePropObjRefs[6], gObjectivePropLastPos[6], gObjectivePropLastModel[6],
			ratActive && (os.ratCarrierPlayerId == kInvalidPlayerId), MI_BULLION, os.ratPos, 0.95f);

		switch(os.mode){
		case GameModeId::FenTy4_StashTheCash: {
			for(int i = 0; i < 4; ++i){
				if((os.activeCashMask & (1u << i)) == 0) continue;
				CVector cp = SnapMarkerToStreet(os.cashPositions[i]);
				const uint32 id = 0x51000000u + (static_cast<uint32>(i) << 21) + QuantizedMarkerPosTag(os.cashPositions[i]);
				C3dMarkers::PlaceMarkerSet(id,
					MARKERTYPE_CYLINDER, cp, 2.0f, 40, 235, 90, 175, 1024, 0.14f, 0);
			}
			// Dedicated Stash Drop-Off cylinder (moves cleanly when rotated!) + single golden arrow.
			CVector stashPos = SnapMarkerToStreet(os.stashZonePos);
			const uint32 stashId = 0x52000000u + QuantizedMarkerPosTag(os.stashZonePos);
			C3dMarkers::PlaceMarkerSet(stashId,
				MARKERTYPE_CYLINDER, stashPos, 4.4f, 255, 210, 40, 215, 1024, 0.12f, 0);
			CVector stashArrow(stashPos.x, stashPos.y, stashPos.z + 4.4f);
			C3dMarkers::PlaceMarker(kObjMarkerBase + 11u,
				MARKERTYPE_ARROW, stashArrow, 2.2f, 255, 215, 40, 235, 512, 0.22f, 0);
			// Highlight remote cash carriers with a golden 3D halo so hunters can spot high-value targets.
			uint32 haloIdx = 0;
			for(const auto &rkv : gRemoteProxies){
				if(rkv.first < 32u && os.playerCarriedCash[rkv.first] > 0u){
					CVector hp = SnapMarkerToStreet(rkv.second.lastSampled.rootPos, 2.15f);
					C3dMarkers::PlaceMarker(kObjMarkerBase + 12u + (haloIdx++ % 6u),
						MARKERTYPE_ARROW, hp, 1.6f, 255, 215, 35, 230, 512, 0.20f, 0);
				}
			}
			break;
		}
		case GameModeId::FenTy5_CaptureTheFlag: {
			CVector b0 = SnapMarkerToStreet(os.basePos[0]);
			CVector b1 = SnapMarkerToStreet(os.basePos[1]);
			C3dMarkers::PlaceMarkerSet(0x53000000u + QuantizedMarkerPosTag(os.basePos[0]),
				MARKERTYPE_CYLINDER, b0, 3.8f, 240, 50, 50, 175, 1024, 0.10f, 0);
			C3dMarkers::PlaceMarkerSet(0x53400000u + QuantizedMarkerPosTag(os.basePos[1]),
				MARKERTYPE_CYLINDER, b1, 3.8f, 50, 140, 255, 175, 1024, 0.10f, 0);
			for(int t = 0; t < 2; ++t){
				const uint8 fr = (t == 0) ? 255 : 70;
				const uint8 fg = (t == 0) ? 75 : 175;
				const uint8 fb = (t == 0) ? 75 : 255;
				if(os.flagStatus[t] == CtfFlagStatus::Carried){
					// Single bright team-colored arrow tracking the flag carrier!
					if(os.carrierPlayerId[t] != localPid){
						CVector cf = SnapMarkerToStreet(os.flagPos[t], 2.25f);
						C3dMarkers::PlaceMarker(kObjMarkerBase + 24u + static_cast<uint32>(t),
							MARKERTYPE_ARROW, cf, 1.9f, fr, fg, fb, 240, 512, 0.22f, 0);
					}
				}else{
					CVector fp = SnapMarkerToStreet(os.flagPos[t], 0.2f);
					const uint32 fid = (t == 0 ? 0x54000000u : 0x54400000u) + QuantizedMarkerPosTag(os.flagPos[t]);
					C3dMarkers::PlaceMarkerSet(fid,
						MARKERTYPE_CYLINDER, fp, 1.8f, fr, fg, fb, 225, 512, 0.20f, 0);
				}
			}
			break;
		}
		case GameModeId::FenTy6_RatRace: {
			if(os.ratCarrierPlayerId == kInvalidPlayerId){
				CVector rp = SnapMarkerToStreet(os.ratPos, 0.15f);
				C3dMarkers::PlaceMarkerSet(0x55000000u + QuantizedMarkerPosTag(os.ratPos),
					MARKERTYPE_CYLINDER, rp, 2.4f, 255, 220, 40, 220, 512, 0.20f, 0);
			}else if(os.ratCarrierPlayerId != localPid){
				CVector rp = SnapMarkerToStreet(os.ratPos, 2.25f);
				C3dMarkers::PlaceMarker(kObjMarkerBase + 31u,
					MARKERTYPE_ARROW, rp, 2.0f, 255, 220, 40, 240, 512, 0.22f, 0);
			}
			break;
		}
		case GameModeId::FenTy7_Domination: {
			// Battlefront-style live color transitions: Red (-100) <-> White (0 Neutral) <-> Blue (+100)!
			// Quantized color bucket is encoded in marker ID so C3dMarkers dynamically recolors the cylinder!
			for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
				CVector zp = SnapMarkerToStreet(os.domZonePos[z]);
				const int prog = std::clamp<int>(static_cast<int>(os.domProgress[z]), -100, 100);
				uint8 r = 235, g = 235, b = 235;
				if(prog < 0){
					const float t = static_cast<float>(-prog) / 100.0f;
					r = static_cast<uint8>(235.0f + (245.0f - 235.0f) * t);
					g = static_cast<uint8>(235.0f + (45.0f - 235.0f) * t);
					b = static_cast<uint8>(235.0f + (45.0f - 235.0f) * t);
				}else if(prog > 0){
					const float t = static_cast<float>(prog) / 100.0f;
					r = static_cast<uint8>(235.0f + (45.0f - 235.0f) * t);
					g = static_cast<uint8>(235.0f + (140.0f - 235.0f) * t);
					b = static_cast<uint8>(235.0f + (255.0f - 235.0f) * t);
				}
				const uint32 colorBucket = static_cast<uint32>((prog + 100) / 5); // 41 smooth color steps
				const uint32 domId = 0x56000000u + (static_cast<uint32>(z) << 12) + colorBucket;
				C3dMarkers::PlaceMarkerSet(domId,
					MARKERTYPE_CYLINDER, zp, 6.8f, r, g, b, 195, 1024, 0.10f, 0);
			}
			break;
		}
		case GameModeId::GtaRace: {
			const MatchPhase racePhase = gClient->CurrentMatchState().phase;
			if(os.checkpointCount > 0 && !os.roundEnded &&
			   racePhase != MatchPhase::WaitingForTeams && racePhase != MatchPhase::PostMatch){
				uint8_t curCp = (os.checkpointCount > 1u) ? 1u : 0u;
				uint8_t curLap = 0u;
				for(const auto &rp : os.raceProgress){
					if(rp.playerId == localPid){
						curCp = rp.nextCheckpoint % os.checkpointCount;
						curLap = rp.lap;
						break;
					}
				}
				// Final checkpoint on the last lap (crossing Finish Line CP 0) glows bright RED;
				// all preceding checkpoints glow consistent bright CYAN with unique per-CP IDs so
				// C3dMarkers renders the full cylinder at EVERY checkpoint (#1..last), never stuck on #1!
				const bool isFinalCp = (curLap + 1u >= os.targetLaps) && (curCp == 0u);
				CVector cpNow = SnapMarkerToStreet(os.checkpoints[curCp]);
				const uint32 curCpId = 0x57000000u + (static_cast<uint32>(curCp) << 2) + (isFinalCp ? 1u : 0u);
				if(isFinalCp){
					C3dMarkers::PlaceMarkerSet(curCpId,
						MARKERTYPE_CYLINDER, cpNow, 10.0f, 245, 40, 40, 230, 512, 0.16f, 0);
				}else{
					C3dMarkers::PlaceMarkerSet(curCpId,
						MARKERTYPE_CYLINDER, cpNow, 10.0f, 35, 225, 255, 220, 768, 0.14f, 0);
				}
				// Subtle preview of upcoming checkpoint (unique ID per nextCp; red if nextCp is the finish line!).
				if(os.checkpointCount > 1 && !isFinalCp){
					const uint8_t nextCp = static_cast<uint8_t>((curCp + 1u) % os.checkpointCount);
					const bool nextIsFinal = (curLap + 1u >= os.targetLaps) && (nextCp == 0u);
					CVector cpNext = SnapMarkerToStreet(os.checkpoints[nextCp]);
					const uint32 nextCpId = 0x57100000u + (static_cast<uint32>(nextCp) << 2) + (nextIsFinal ? 1u : 0u);
					C3dMarkers::PlaceMarkerSet(nextCpId, MARKERTYPE_CYLINDER, cpNext, 7.5f,
						nextIsFinal ? 245 : 35,
						nextIsFinal ? 45 : 195,
						nextIsFinal ? 45 : 235,
						115, 1024, 0.08f, 0);
				}
				// Turismo-style single floating arrow tracking every rival racer (no double checkpoint arrows!).
				for(const auto &rkv : gRemoteProxies){
					const auto &rig = rkv.second.lastSampled;
					if((rig.postureFlags & VR_POSTURE_ALIVE) == 0)
						continue;
					CVector ap(rig.rootPos.x, rig.rootPos.y, rig.rootPos.z + 2.3f);
					if(rig.inVehicle && rig.vehicleNetId != kInvalidEntityId){
						if(CVehicle *rv = FindSyncedVehicleByNetId(rig.vehicleNetId)){
							const CVector vp = rv->GetPosition();
							ap = CVector(vp.x, vp.y, vp.z + 2.65f);
						}
					}
					C3dMarkers::PlaceMarker(0x57200000u + static_cast<uint32>(rkv.first),
						MARKERTYPE_ARROW, ap, 1.85f, 255, 215, 35, 235, 512, 0.20f, 0);
				}
			}
			break;
		}
		case GameModeId::CopsAndCrooks: {
			// Asymmetric 3D marker: ONLY Crooks see the secret Getaway zone;
			// Cops see bright Gold on LIVE Boss intel, or dim Grey/Violet at STALE last-known position!
			if((localTeam % 2u) == 0u){
				CVector gp = SnapMarkerToStreet(os.getawayPos);
				C3dMarkers::PlaceMarkerSet(0x58000000u + QuantizedMarkerPosTag(os.getawayPos),
					MARKERTYPE_CYLINDER, gp, 6.5f, 50, 240, 100, 215, 768, 0.16f, 0);
				CVector gArrow(gp.x, gp.y, gp.z + 4.5f);
				C3dMarkers::PlaceMarker(kObjMarkerBase + 62u,
					MARKERTYPE_ARROW, gArrow, 2.4f, 50, 240, 100, 235, 512, 0.22f, 0);
			}else if(os.bossPlayerId != kInvalidPlayerId){
				CVector bp = SnapMarkerToStreet(os.bossLastKnownPos, 0.25f);
				if(os.bossIntelStale){
					C3dMarkers::PlaceMarkerSet(0x58400000u + QuantizedMarkerPosTag(os.bossLastKnownPos),
						MARKERTYPE_CYLINDER, bp, 3.0f, 150, 150, 180, 155, 1024, 0.05f, 0);
				}else{
					C3dMarkers::PlaceMarkerSet(0x58800000u + QuantizedMarkerPosTag(os.bossLastKnownPos),
						MARKERTYPE_CYLINDER, bp, 2.4f, 255, 195, 35, 225, 512, 0.20f, 0);
				}
			}
			break;
		}
		default:
			break;
		}

		// P1-7: Enforce CTF flag & Rat Race bullion on-foot / passenger-only rule locally (no driving!).
		if(localPed != nil && !localPed->DyingOrDead() && !os.roundEnded){
			const bool carryingRestricted =
				(os.mode == GameModeId::FenTy5_CaptureTheFlag &&
				 ((os.flagStatus[0] == CtfFlagStatus::Carried && os.carrierPlayerId[0] == localPid) ||
				  (os.flagStatus[1] == CtfFlagStatus::Carried && os.carrierPlayerId[1] == localPid))) ||
				(os.mode == GameModeId::FenTy6_RatRace && os.ratCarrierPlayerId == localPid);
			if(carryingRestricted){
				const bool seatedAsDriver = localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
					localPed->m_pMyVehicle->pDriver == localPed;
				const bool enteringDriverSeat = !localPed->bInVehicle &&
					(localPed->m_nPedState == PED_ENTER_CAR || localPed->m_nPedState == PED_CARJACK);
				if(seatedAsDriver){
					DetachLocalPlayerFromVehicle(localPed);
					if(nowMs - gLastCarrierNoDriveBannerMs >= 1500u){
						gLastCarrierNoDriveBannerMs = nowMs;
						ShowModeHudBanner("NO DRIVING WHILE CARRYING! RUN OR RIDE AS PASSENGER!", 2400u, SOUND_FRONTEND_FAIL);
					}
				}else if(enteringDriverSeat){
					localPed->ClearObjective();
					localPed->SetPedState(PED_IDLE);
					localPed->SetMoveState(PEDMOVE_STILL);
					if(nowMs - gLastCarrierNoDriveBannerMs >= 1500u){
						gLastCarrierNoDriveBannerMs = nowMs;
						ShowModeHudBanner("CANNOT DRIVE WHILE CARRYING! USE PASSENGER SEAT OR RUN!", 2400u, SOUND_FRONTEND_FAIL);
					}
				}
			}
		}

		// Periodic refresh of secondary radar blips (Domination A-E zones, both CTF flags, Stash cash drops).
		if(gLastMultiBlipRefreshMs == 0u || nowMs - gLastMultiBlipRefreshMs >= 1000u){
			gLastMultiBlipRefreshMs = nowMs;
			for(int32 b : gExtraObjectiveBlips){
				if(b != 0) CRadar::ClearBlip(b);
			}
			gExtraObjectiveBlips.clear();
			if(os.mode == GameModeId::FenTy7_Domination){
				for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
					const int32 col = (os.domOwnerTeam[z] == 0u) ? 0 : ((os.domOwnerTeam[z] == 1u) ? 5 : 4);
					gExtraObjectiveBlips.push_back(CRadar::SetCoordBlip(
						BLIP_COORD, CVector(os.domZonePos[z].x, os.domZonePos[z].y, os.domZonePos[z].z),
						col, BLIP_DISPLAY_BLIP_ONLY));
				}
			}else if(os.mode == GameModeId::FenTy5_CaptureTheFlag){
				gExtraObjectiveBlips.push_back(CRadar::SetCoordBlip(
					BLIP_COORD, CVector(os.flagPos[0].x, os.flagPos[0].y, os.flagPos[0].z),
					0, BLIP_DISPLAY_BLIP_ONLY));
				gExtraObjectiveBlips.push_back(CRadar::SetCoordBlip(
					BLIP_COORD, CVector(os.flagPos[1].x, os.flagPos[1].y, os.flagPos[1].z),
					5, BLIP_DISPLAY_BLIP_ONLY));
				// Permanent green home-base return pad blip so carriers always see their exact drop-off base!
				const uint8_t myTeam = static_cast<uint8_t>(localTeam % 2u);
				gExtraObjectiveBlips.push_back(CRadar::SetCoordBlip(
					BLIP_COORD, CVector(os.basePos[myTeam].x, os.basePos[myTeam].y, os.basePos[myTeam].z),
					1, BLIP_DISPLAY_BLIP_ONLY));
			}else if(os.mode == GameModeId::FenTy4_StashTheCash){
				for(int i = 0; i < 4; ++i){
					if((os.activeCashMask & (1u << i)) != 0){
						gExtraObjectiveBlips.push_back(CRadar::SetCoordBlip(
							BLIP_COORD, CVector(os.cashPositions[i].x, os.cashPositions[i].y, os.cashPositions[i].z),
							1, BLIP_DISPLAY_BLIP_ONLY));
					}
				}
			}else if(os.mode == GameModeId::GtaRace && os.checkpointCount > 1){
				// Show upcoming checkpoint (curCp + 1) as secondary radar blip so drivers preview the next turn!
				uint8_t curCp = 1u;
				uint8_t curLap = 0u;
				for(const auto &rp : os.raceProgress){
					if(rp.playerId == localPid){ curCp = rp.nextCheckpoint % os.checkpointCount; curLap = rp.lap; break; }
				}
				const uint8_t nextCp = static_cast<uint8_t>((curCp + 1u) % os.checkpointCount);
				const bool nextIsFinal = (curLap + 1u >= os.targetLaps) && (nextCp == 0u);
				gExtraObjectiveBlips.push_back(CRadar::SetCoordBlip(
					BLIP_COORD, CVector(os.checkpoints[nextCp].x, os.checkpoints[nextCp].y, os.checkpoints[nextCp].z),
					nextIsFinal ? 0 : 5, BLIP_DISPLAY_BLIP_ONLY));
			}
		}

		if(os.roundEnded && !gLastNotifiedObjectiveEnded){
			gLastNotifiedObjectiveEnded = true;
			char msg[112];
			if(os.mode == GameModeId::CopsAndCrooks){
				if(os.matchComplete){
					std::snprintf(msg, sizeof(msg), "MATCH OVER! %s WIN THE SERIES (%u-%u)!",
					              (os.matchWinnerTeam == 0u) ? "CROOKS" : "COPS",
					              unsigned(os.teamRoundWins[0]), unsigned(os.teamRoundWins[1]));
				}else if(os.isBonusTiebreakerRound){
					std::snprintf(msg, sizeof(msg), "TIED %u-%u! FINAL SUDDEN-DEATH BONUS ROUND NEXT!",
					              unsigned(os.teamRoundWins[0]), unsigned(os.teamRoundWins[1]));
				}else{
					std::snprintf(msg, sizeof(msg), "ROUND %u/%u: %s WIN! (CRK %u - %u COP)",
					              unsigned(os.roundNumber), unsigned(os.targetRounds),
					              (os.winnerIdOrTeam == 0u) ? "CROOKS" : "COPS",
					              unsigned(os.teamRoundWins[0]), unsigned(os.teamRoundWins[1]));
				}
			}else if(os.winnerIdOrTeam == kInvalidPlayerId){
				std::snprintf(msg, sizeof(msg), "ROUND %u COMPLETE - DRAW!",
				              static_cast<unsigned>(os.roundNumber));
			}else if(IsTeamGameMode(os.mode)){
				std::snprintf(msg, sizeof(msg), "ROUND %u COMPLETE - %s TEAM WINS!",
				              static_cast<unsigned>(os.roundNumber),
				              (os.winnerIdOrTeam == 0u) ? "RED" : "BLUE");
			}else{
				std::snprintf(msg, sizeof(msg), "ROUND %u COMPLETE - P%u WINS!",
				              static_cast<unsigned>(os.roundNumber),
				              static_cast<unsigned>(os.winnerIdOrTeam));
			}
			PushNetPager(msg);
			ShowModeHudBanner(msg, 4500u, SOUND_PART_MISSION_COMPLETE);
			VrScripting::NotifyMultiplayerEvent("objective_round_end", static_cast<int>(os.roundNumber), static_cast<int>(os.winnerIdOrTeam));
		}else if(!os.roundEnded && os.roundNumber != gLastNotifiedObjectiveRound){
			const bool wasRoundBefore = (gLastNotifiedObjectiveRound != 0);
			gLastNotifiedObjectiveRound = os.roundNumber;
			gLastNotifiedObjectiveEnded = false;
			// Competitive objective modes (Cops 'n' Crooks, GTA Race, CTF, etc.) always enter MatchPhase::Countdown
			// on round rollover; let the Countdown gate above be the single synchronized spawn trigger so an early
			// ObjectiveStateUpdate can NEVER spawn & immediately delete the new round's crew car!
			if(wasRoundBefore && !IsPvpCombatMode(m.mode) && localPed != nil){
				localPed->m_fHealth = 100.0f;
				gModeRoleIntroShown = false;
				gPrevCaptainAlive = true;
				gPrevBossIntelStale = false;
				SpawnLocalPlayerForMode(m.mode, m.arena, localPid, localTeam);
				char rmsg[64];
				std::snprintf(rmsg, sizeof(rmsg), "ROUND %u STARTED!", static_cast<unsigned>(os.roundNumber));
				ShowModeHudBanner(rmsg, 2200u, SOUND_PART_MISSION_COMPLETE);
			}
		}
	}

	// Interactive synchronized arena pickups (Health, Armour, Weapons) for foot PvP / Objective / Wave modes.
	// Resolved onto verified outdoor open-sky streets (never inside buildings!), kept >= 18 m away from
	// all objective markers, and rendered as genuine spinning GTA III pickup models (no generic cylinders!).
	if((IsPvpCombatMode(m.mode) && m.mode != GameModeId::GtaRace) || m.mode == GameModeId::WaveSurvival){
		const bool objReadyForPickups = !IsObjectiveGameMode(m.mode) || gClient->HasReceivedObjectiveState();
		if(!gArenaPickupsLoadedForSession && objReadyForPickups){
			gPickups.LoadArena(m.arena, IsStealthRadarMode(m.mode));
			const ObjectiveStateSnapshot *osPtr = IsObjectiveGameMode(m.mode)
				? &gClient->CurrentObjectiveState() : nullptr;
			ResolveOpenSkySeparatedPickups(m.arena, osPtr);
			gArenaPickupsLoadedForSession = true;
		}
		if(gArenaPickupsLoadedForSession){
			gPickups.UpdateRespawns(nowMs);
			const Vec3 localPos = (localPed != nil)
				? Vec3{ localPed->GetPosition().x, localPed->GetPosition().y, localPed->GetPosition().z }
				: Vec3{};
			static std::array<Vec3, 8> sPickupPropLastPos{};
			static std::array<int32, 8> sPickupPropLastModel{ -1, -1, -1, -1, -1, -1, -1, -1 };
			for(const auto &slot : gPickups.Slots()){
				const size_t idx = static_cast<size_t>(slot.pickupId);
				if(idx >= gArenaPickupObjRefs.size())
					continue;
				const float dx = slot.position.x - localPos.x;
				const float dy = slot.position.y - localPos.y;
				const bool showModel = slot.available && (dx * dx + dy * dy <= 150.0f * 150.0f);
				EnsureCustomPickupProp(
					gArenaPickupObjRefs[idx], sPickupPropLastPos[idx], sPickupPropLastModel[idx],
					showModel, ModelIndexForArenaPickupKind(slot.kind), slot.position, 0.88f);
				if(slot.available && localPed != nil && !localPed->DyingOrDead()){
					ArenaPickupKind claimed{};
					if(gPickups.TryClaimPickup(slot.pickupId, localPos, nowMs, &claimed)){
						ApplyArenaPickupToLocalPlayer(claimed, localPed);
						const SharedPickupKind sharedKind =
							(claimed == ArenaPickupKind::Health) ? SharedPickupKind::Health :
							((claimed == ArenaPickupKind::Armour) ? SharedPickupKind::Armour : SharedPickupKind::Weapon);
						gClient->SendPickupTaken(sharedKind, slot.position, slot.pickupId);
					}
				}
			}
		}
	}
	// P1-5: Always-visible lightweight Classic + Immersive HUD strip for all non-FreeRoam modes
	// (uses stock GTA III help box when no urgent shield/flag/lockdown tip was pushed in the last 1.1 s).
	if((IsPvpCombatMode(m.mode) || m.mode == GameModeId::WaveSurvival) &&
	   (nowMs - gLastHudStripRefreshMs >= 1200u) &&
	   (gLastPersistentHudHintMs == 0u || nowMs - gLastPersistentHudHintMs >= 1100u)){
		const std::string summary = GetMatchSummary();
		if(!summary.empty()){
			gLastHudStripRefreshMs = nowMs;
			char stripBuf[144];
			const auto &ms = gClient->CurrentMatchState();
			if(IsObjectiveGameMode(m.mode) && ms.phase == MatchPhase::Active && ms.remainingSec > 0u){
				std::snprintf(stripBuf, sizeof(stripBuf), "%s  |  %u:%02u",
					summary.c_str(), unsigned(ms.remainingSec / 60u), unsigned(ms.remainingSec % 60u));
			}else{
				std::snprintf(stripBuf, sizeof(stripBuf), "%s", summary.c_str());
			}
			wchar wstrip[160]{};
			AsciiToUnicode(stripBuf, wstrip);
			CHud::SetHelpMessage(wstrip, true);
		}
	}
}

void SyncPingsAndVoice(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;

	if(gPingRadarBlip != 0 && nowMs >= gPingBlipExpireMs){
		CRadar::ClearBlip(gPingRadarBlip);
		gPingRadarBlip = 0;
		gActivePingSender = kInvalidPlayerId;
	}

	Ping3dNotification pn{};
	while(gClient->PopPingEvent(pn)){
		if(gPingRadarBlip != 0)
			CRadar::ClearBlip(gPingRadarBlip);
		const bool isQuickComms = (pn.pingKind >= kQuickCommsPingKindBase &&
		                           pn.pingKind < static_cast<uint8_t>(kQuickCommsPingKindBase + kQuickCommsCount));
		gPingRadarBlip = CRadar::SetCoordBlip(
			BLIP_COORD, CVector(pn.worldPos.x, pn.worldPos.y, pn.worldPos.z),
			isQuickComms ? 5u : 4u, BLIP_DISPLAY_BLIP_ONLY);
		gPingBlipExpireMs = nowMs + 8000u;
		gActivePingPos = pn.worldPos;
		gActivePingSender = pn.senderPlayerId;
		gActivePingKind = pn.pingKind;
		std::string senderTag = "P" + std::to_string(static_cast<unsigned>(pn.senderPlayerId));
		for(const auto &sc : gClient->LastScoreboard()){
			if(sc.playerId == pn.senderPlayerId && !sc.name.empty()){
				senderTag = sc.name;
				break;
			}
		}
		char msg[96];
		if(isQuickComms){
			const char *callout = QuickCommsLabel(static_cast<uint8_t>(pn.pingKind - kQuickCommsPingKindBase));
			std::snprintf(msg, sizeof(msg), "%s: %s", senderTag.c_str(), callout);
		}else{
			std::snprintf(msg, sizeof(msg), "TACTICAL PING FROM %s", senderTag.c_str());
		}
		PushNetPager(msg);
		ShowModeHudBanner(msg, isQuickComms ? 2400u : 1800u, SOUND_CLOCK_TICK);
		VrScripting::NotifyMultiplayerEvent("ping_3d", static_cast<int>(pn.senderPlayerId), static_cast<int>(pn.pingKind));
	}

	// P3-8: Render bright 3D world ping chevron & ground ring for active tactical pings (VR + Flatscreen).
	if(gPingRadarBlip != 0 && nowMs < gPingBlipExpireMs){
		CVector pg = SnapMarkerToStreet(gActivePingPos, 0.2f);
		CVector pgArrow(pg.x, pg.y, pg.z + 2.6f);
		C3dMarkers::PlaceMarkerSet(0x5A000001u, MARKERTYPE_CYLINDER, pg, 1.8f, 255, 225, 45, 210, 512, 0.22f, 0);
		C3dMarkers::PlaceMarker(0x5A000002u, MARKERTYPE_ARROW, pgArrow,
			2.1f, 255, 225, 45, 240, 512, 0.26f, 0);
	}

	// P3-8 / V3-10: Sample-accurate synchronized car radio (driver -> passengers).
	// Only the driver can tune; stock stations (0..8) seek to the driver's exact audio offset,
	// while custom USERTRACK (9) stays silent on passengers unless they have the exact same track.
	auto computeLocalCustomTrackHash = []() -> uint32_t {
		if(!QuestMusic::Available())
			return 0u;
		const char *title = QuestMusic::Title();
		const uint32_t len = QuestMusic::Length();
		if(title == nullptr || title[0] == '\0' || len == 0u)
			return 0u;
		uint32_t h = 2166136261u;
		for(const unsigned char *p = reinterpret_cast<const unsigned char *>(title); *p; ++p){
			unsigned char c = *p;
			if(c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
			h ^= c;
			h *= 16777619u;
		}
		h ^= len;
		h *= 16777619u;
		return (h == 0u) ? 1u : h;
	};
	auto readLiveRadioPosMs = [](uint8_t station) -> uint32_t {
		if(station < USERTRACK){
			if(MusicManager.IsInitialised()){
				if(MusicManager.m_nPlayingTrack == station && SampleManager.IsStreamPlaying()){
					const int32 pos = SampleManager.GetStreamedFilePosition();
					return (pos > 0) ? static_cast<uint32_t>(pos) : 0u;
				}
				return MusicManager.GetTrackStartPos(station);
			}
		}else if(station == USERTRACK && QuestMusic::Available()){
			const int pos = QuestMusic::Position();
			return (pos > 0) ? static_cast<uint32_t>(pos) : 0u;
		}
		return 0u;
	};

	CPlayerPed *localPed = FindPlayerPed();
	if(localPed != nil){
		const uint16_t localVehId = gClient->LocalVehicleId();
		const uint8_t localSeat = gClient->LocalVehicleSeat();
		if(localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
		   localPed->m_pMyVehicle->pDriver == localPed && localVehId != kInvalidEntityId){
			const uint8_t curStation = static_cast<uint8_t>(std::clamp<int>(DMAudio.GetRadioInCar(), 0, 12));
			const uint32_t curCustomHash = (curStation == USERTRACK) ? computeLocalCustomTrackHash() : 0u;
			const bool changed = (curStation != gLastSentCarRadioStation) ||
			                     (localVehId != gLastRadioSyncVehId) ||
			                     (curCustomHash != gLastSentCarRadioCustomHash);
			const bool heartbeat = (gLastSentCarRadioSyncMs == 0u || nowMs - gLastSentCarRadioSyncMs >= 4000u);
			if(changed || heartbeat){
				gLastSentCarRadioStation = curStation;
				gLastRadioSyncVehId = localVehId;
				gLastSentCarRadioCustomHash = curCustomHash;
				gLastSentCarRadioSyncMs = nowMs;
				gClient->SendVehicleRadioSync(localVehId, curStation, readLiveRadioPosMs(curStation), curCustomHash);
			}
			gSyncedPassengerRadioVehId = kInvalidEntityId;
			gSyncedPassengerRadioStation = 0xFFu;
		}else if(localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
		         localSeat >= 1u && localSeat <= 3u && localVehId != kInvalidEntityId){
			// Lock passenger radio tuning (only the driver may change the car's radio station).
			gNumRetunePresses = 0;
			gRetuneCounter = 0;
			if(gSyncedPassengerRadioVehId == localVehId && gSyncedPassengerRadioStation != 0xFFu &&
			   localPed->m_pMyVehicle->m_nRadioStation != gSyncedPassengerRadioStation){
				localPed->m_pMyVehicle->m_nRadioStation = gSyncedPassengerRadioStation;
				DMAudio.SetRadioInCar(gSyncedPassengerRadioStation);
			}
			gLastRadioSyncVehId = kInvalidEntityId;
			gLastSentCarRadioStation = 0xFFu;
		}else if(!localPed->bInVehicle){
			gLastRadioSyncVehId = kInvalidEntityId;
			gLastSentCarRadioStation = 0xFFu;
			gLastSentCarRadioSyncMs = 0u;
			gLastSentCarRadioCustomHash = 0u;
			gSyncedPassengerRadioVehId = kInvalidEntityId;
			gSyncedPassengerRadioStation = 0xFFu;
		}
	}
	VehicleRadioNotification radioEv{};
	while(gClient->PopVehicleRadioEvent(radioEv)){
		if(localPed == nil || !localPed->bInVehicle || localPed->m_pMyVehicle == nil)
			continue;
		if(gClient->LocalVehicleId() != radioEv.vehicleId ||
		   gClient->LocalVehicleSeat() < 1u || gClient->LocalVehicleSeat() > 3u)
			continue;
		CVehicle *myVeh = localPed->m_pMyVehicle;
		const uint32_t estSrv = gClient->EstimatedServerTimeMs(nowMs);
		const uint32_t transitMs = (radioEv.sentServerTimeMs != 0u && estSrv >= radioEv.sentServerTimeMs &&
		                            estSrv - radioEv.sentServerTimeMs < 5000u)
			? (estSrv - radioEv.sentServerTimeMs)
			: 0u;
		uint32_t targetPosMs = radioEv.trackPosMs + transitMs;

		if(radioEv.radioStation < USERTRACK){
			// Stock GTA III radio station (Head Radio .. Chatterbox): seek to driver's exact track position!
			const uint8 st = radioEv.radioStation;
			const uint32 trackLen = MusicManager.IsInitialised() ? MusicManager.m_aTracks[st].m_nLength : 0u;
			if(trackLen > 0u)
				targetPosMs %= trackLen;
			bool needSeek = (myVeh->m_nRadioStation != st) ||
			                (MusicManager.m_nPlayingTrack != st) ||
			                !SampleManager.IsStreamPlaying();
			if(!needSeek && trackLen > 0u){
				const uint32 curPos = static_cast<uint32>(std::max<int32>(0, SampleManager.GetStreamedFilePosition())) % trackLen;
				const uint32 fwd = (targetPosMs + trackLen - curPos) % trackLen;
				const uint32 err = std::min(fwd, trackLen - fwd);
				if(err > 750u)
					needSeek = true;
			}
			gSyncedPassengerRadioVehId = radioEv.vehicleId;
			gSyncedPassengerRadioStation = st;
			myVeh->m_nRadioStation = st;
			if(MusicManager.IsInitialised()){
				MusicManager.m_aTracks[st].m_nPosition = targetPosMs;
				MusicManager.m_aTracks[st].m_nLastPosCheckTimer = CTimer::GetTimeInMillisecondsPauseMode();
				if(needSeek && MusicManager.PlayerInCar() && !MusicManager.UsesPoliceRadio(myVeh)){
					SampleManager.SetStreamedVolumeAndPan(0, 63, FALSE);
					SampleManager.StopStreamedFile();
					if(SampleManager.StartStreamedFile(st, targetPosMs)){
						SampleManager.SetStreamedVolumeAndPan(100, 63, FALSE);
						MusicManager.m_nPlayingTrack = st;
						MusicManager.m_nNextTrack = st;
					}
				}
			}
		}else if(radioEv.radioStation == USERTRACK){
			// Custom user MP3 radio: silent for passengers unless they have the exact same custom track!
			const bool sameCustom = (radioEv.customTrackHash != 0u &&
			                         computeLocalCustomTrackHash() == radioEv.customTrackHash);
			if(sameCustom && QuestMusic::Available()){
				const uint32 len = QuestMusic::Length();
				if(len > 0u) targetPosMs %= len;
				gSyncedPassengerRadioVehId = radioEv.vehicleId;
				gSyncedPassengerRadioStation = USERTRACK;
				myVeh->m_nRadioStation = USERTRACK;
				const uint32 curPos = static_cast<uint32>(std::max<int>(0, QuestMusic::Position()));
				const uint32 err = (curPos > targetPosMs) ? (curPos - targetPosMs) : (targetPosMs - curPos);
				if(!QuestMusic::Playing() || err > 750u || MusicManager.m_nPlayingTrack != USERTRACK){
					MusicManager.m_aTracks[USERTRACK].m_nPosition = targetPosMs;
					MusicManager.m_aTracks[USERTRACK].m_nLastPosCheckTimer = CTimer::GetTimeInMillisecondsPauseMode();
					SampleManager.StopStreamedFile();
					if(SampleManager.StartStreamedFile(USERTRACK, targetPosMs)){
						SampleManager.SetStreamedVolumeAndPan(100, 63, FALSE);
						MusicManager.m_nPlayingTrack = USERTRACK;
						MusicManager.m_nNextTrack = USERTRACK;
					}
				}
			}else{
				gSyncedPassengerRadioVehId = radioEv.vehicleId;
				gSyncedPassengerRadioStation = RADIO_OFF;
				myVeh->m_nRadioStation = RADIO_OFF;
				DMAudio.SetRadioInCar(RADIO_OFF);
				if(MusicManager.IsInitialised() && MusicManager.m_nNextTrack < RADIO_OFF){
					SampleManager.StopStreamedFile();
					MusicManager.m_nNextTrack = RADIO_OFF;
					MusicManager.m_nPlayingTrack = RADIO_OFF;
				}
			}
		}else{
			// RADIO_OFF or POLICE_RADIO
			const uint8 st = radioEv.radioStation;
			gSyncedPassengerRadioVehId = radioEv.vehicleId;
			gSyncedPassengerRadioStation = st;
			myVeh->m_nRadioStation = st;
			DMAudio.SetRadioInCar(st);
			if(st == RADIO_OFF && MusicManager.IsInitialised() && MusicManager.m_nNextTrack < RADIO_OFF){
				SampleManager.StopStreamedFile();
				MusicManager.m_nNextTrack = RADIO_OFF;
				MusicManager.m_nPlayingTrack = RADIO_OFF;
			}
		}
	}

	// Phase V3-10: 8-Ball Car Bomb synchronization (rigged & armed bombs across drivers/passengers/observers).
	if(localPed != nil){
		const uint16_t localVehId = gClient->LocalVehicleId();
		if(localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
		   localPed->m_pMyVehicle->IsCar() && localVehId != kInvalidEntityId){
			CAutomobile *car = static_cast<CAutomobile *>(localPed->m_pMyVehicle);
			const uint8_t curBomb = car->m_bombType;
			const bool wreckedNow = (car->GetStatus() == STATUS_WRECKED || car->bRenderScorched || car->m_fHealth <= 0.0f);
			if(localVehId != gLastBombSyncVehId){
				gLastBombSyncVehId = localVehId;
				gLastSentCarBombType = curBomb;
				if(curBomb != CARBOMB_NONE)
					gClient->SendVehicleBombSync(localVehId, curBomb, false);
			}else if(curBomb != gLastSentCarBombType){
				const bool detonating = (gLastSentCarBombType != CARBOMB_NONE && curBomb == CARBOMB_NONE && wreckedNow);
				gLastSentCarBombType = curBomb;
				gClient->SendVehicleBombSync(localVehId, curBomb, detonating);
			}
		}else if(!localPed->bInVehicle){
			gLastBombSyncVehId = kInvalidEntityId;
			gLastSentCarBombType = 0u;
		}
	}
	VehicleBombNotification bombEv{};
	while(gClient->PopVehicleBombEvent(bombEv)){
		if(CVehicle *rv = FindSyncedVehicleByNetId(bombEv.vehicleId); rv != nil && rv->IsCar()){
			CAutomobile *car = static_cast<CAutomobile *>(rv);
			car->m_bombType = bombEv.detonating ? static_cast<uint8>(CARBOMB_NONE) : bombEv.bombType;
			if(bombEv.detonating){
				TriggerFullVehicleBlowUp(rv, nil, nowMs);
			}else if(bombEv.bombType != CARBOMB_NONE){
				ShowModeHudBanner("8-BALL BOMB RIGGED ON VEHICLE!", 1800u, SOUND_CLOCK_TICK);
			}
		}
	}

	// Phase V3-10 / V3-11: Shared Garage door synchronization (all mission/story/hideout/shop garages on Story Co-op Lead).
	if(localPed != nil && (gLastGarageScanMs == 0u || nowMs - gLastGarageScanMs >= 200u)){
		gLastGarageScanMs = nowMs;
		const CVector lp = localPed->GetPosition();
		const bool isStoryCoopMode = (gClient->ServerManifest().mode == GameModeId::StoryCoop);
		const bool isStoryLead = (isStoryCoopMode && gClient->IsLocalScriptLead());
		// In Story Co-op, Lead is the single authority for hideout/mission/shop garage states so
		// non-lead clients never send competing state packets that cause open/close ping-pong!
		if(!isStoryCoopMode || isStoryLead){
		const uint32 numGarages = std::min<uint32>(CGarages::NumGarages, NUM_GARAGES);
		for(uint32 i = 0u; i < numGarages; ++i){
			CGarage &g = CGarages::aGarages[i];
			const bool syncableType = isStoryLead ||
				(g.m_eGarageType == GARAGE_RESPRAY) ||
				(g.m_eGarageType == GARAGE_BOMBSHOP1) ||
				(g.m_eGarageType == GARAGE_BOMBSHOP2) ||
				(g.m_eGarageType == GARAGE_BOMBSHOP3) ||
				(g.m_eGarageType == GARAGE_HIDEOUT_ONE) ||
				(g.m_eGarageType == GARAGE_HIDEOUT_TWO) ||
				(g.m_eGarageType == GARAGE_HIDEOUT_THREE);
			if(!syncableType)
				continue;
			const float dx = lp.x - g.GetGarageCenterX();
			const float dy = lp.y - g.GetGarageCenterY();
			const float maxRange = isStoryLead ? 160.0f : 32.0f;
			bool inRange = (dx * dx + dy * dy <= maxRange * maxRange);
			if(!inRange && isStoryLead){
				for(const auto &rkv : gRemoteProxies){
					const Vec3 &rp = rkv.second.lastSampled.rootPos;
					const float rdx = rp.x - g.GetGarageCenterX();
					const float rdy = rp.y - g.GetGarageCenterY();
					if(rdx * rdx + rdy * rdy <= 160.0f * 160.0f){
						inRange = true;
						break;
					}
				}
			}
			if(!inRange)
				continue;
			if(nowMs < gRemoteGarageOverrideUntilMs[i])
				continue;
			const bool activelyMovingOrOpen = isStoryLead &&
				(g.m_eGarageState == GS_OPENING || g.m_eGarageState == GS_CLOSING || g.m_eGarageState == GS_OPENED);
			if(gLastGarageStates[i] == 0xFFu){
				gLastGarageStates[i] = g.m_eGarageState;
				if(activelyMovingOrOpen){
					const float ratio = (g.m_fDoorHeight > 0.05f)
						? std::clamp(g.m_fDoorPos / g.m_fDoorHeight, 0.0f, 1.0f) : 0.0f;
					gClient->SendGarageDoorSync(static_cast<uint8_t>(i), g.m_eGarageState,
					                            static_cast<uint8_t>(std::lround(ratio * 255.0f)));
				}
			}else if(g.m_eGarageState != gLastGarageStates[i] || activelyMovingOrOpen){
				gLastGarageStates[i] = g.m_eGarageState;
				const float ratio = (g.m_fDoorHeight > 0.05f)
					? std::clamp(g.m_fDoorPos / g.m_fDoorHeight, 0.0f, 1.0f)
					: 0.0f;
				gClient->SendGarageDoorSync(
					static_cast<uint8_t>(i),
					g.m_eGarageState,
					static_cast<uint8_t>(std::lround(ratio * 255.0f)));
			}
		}
		}
	}
	GarageDoorNotification gEv{};
	while(gClient->PopGarageDoorEvent(gEv)){
		const uint32 numGarages = std::min<uint32>(CGarages::NumGarages, NUM_GARAGES);
		if(gEv.garageIndex < numGarages){
			CGarage &g = CGarages::aGarages[gEv.garageIndex];
			const CVector camPos = TheCamera.GetPosition();
			const float dx = camPos.x - g.GetGarageCenterX();
			const float dy = camPos.y - g.GetGarageCenterY();
			if(dx * dx + dy * dy <= 140.0f * 140.0f){
				g.m_eGarageState = gEv.garageState;
				if(g.m_fDoorHeight > 0.05f){
					g.m_fDoorPos = (static_cast<float>(gEv.doorRatioQ) / 255.0f) * g.m_fDoorHeight;
					g.UpdateDoorsHeight();
				}
				gLastGarageStates[gEv.garageIndex] = gEv.garageState;
				gRemoteGarageOverrideUntilMs[gEv.garageIndex] = nowMs + 1500u;
			}
		}
	}

	// Replicate local Firetruck water cannon bursts (~5.5 Hz) so peers see water streams
	// and NetCoordinator credits Co-op Firefighter fire-extinguishing progress!
	if(localPed != nil && localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
	   localPed->m_pMyVehicle->GetModelIndex() == MI_FIRETRUCK &&
	   localPed->m_pMyVehicle->IsCar() &&
	   CPad::GetPad(0) != nil && CPad::GetPad(0)->GetCarGunFired() &&
	   (gLastLocalWaterCannonMs == 0u || nowMs - gLastLocalWaterCannonMs >= 180u)){
		gLastLocalWaterCannonMs = nowMs;
		CAutomobile *truck = static_cast<CAutomobile *>(localPed->m_pMyVehicle);
		const CVector nozzle = truck->GetPosition() + truck->GetUp() * 2.5f + truck->GetForward() * 1.4f;
		const float lr = truck->m_fCarGunLR;
		const float ud = truck->m_fCarGunUD;
		const float cosUd = std::cos(ud);
		CVector sprayDir =
			truck->GetRight() * (std::sin(lr) * cosUd) +
			truck->GetForward() * (std::cos(lr) * cosUd) +
			truck->GetUp() * std::sin(ud);
		if(sprayDir.MagnitudeSqr() > 1e-6f)
			sprayDir.Normalise();
		else
			sprayDir = truck->GetForward();
		gClient->SendWorldEffect(
			WorldEffectKind::WaterCannon,
			0u,
			static_cast<uint16_t>(gClient->LocalPlayerId() + 1u),
			{ nozzle.x, nozzle.y, nozzle.z },
			{ sprayDir.x, sprayDir.y, sprayDir.z },
			1.0f);
	}

	// Phase V3-10: Shared Co-op Side-Activities (Rampage / Vigilante / Paramedic / Firefighter / Taxi)
	// in FreeRoamCoop and between missions in StoryCoop!
	const bool coopActivityUiActive =
		(gClient->ServerManifest().mode == GameModeId::FreeRoamCoop) ||
		(gClient->ServerManifest().mode == GameModeId::StoryCoop &&
		 gClient->CurrentStoryCoopMissionState().phase == CoopMissionPhase::FreeRoamBetweenMissions);
	if(coopActivityUiActive){
		const CoopActivityState &cs = gClient->CurrentCoopActivityState();
		if(cs.totalRewardCash < gCoopActivityPaidCash)
			gCoopActivityPaidCash = 0u;
		if(cs.totalRewardCash > gCoopActivityPaidCash){
			const uint32_t delta = cs.totalRewardCash - gCoopActivityPaidCash;
			gCoopActivityPaidCash = cs.totalRewardCash;
			CWorld::Players[0].m_nMoney += static_cast<int32>(delta);
		}else if(!cs.active && cs.totalRewardCash == 0u){
			gCoopActivityPaidCash = 0u;
		}
		if(!gCoopActivityPrevActive && cs.active){
			char msg[80];
			std::snprintf(msg, sizeof(msg), "%s STARTED!", CoopActivityName(cs.kind));
			PushNetPager(msg);
			ShowModeHudBanner(msg, 2400u, SOUND_CLOCK_TICK);
		}else if(gCoopActivityPrevActive && !cs.active){
			if(cs.completed){
				char msg[88];
				std::snprintf(msg, sizeof(msg), "%s COMPLETE! (+$%u)", CoopActivityName(cs.kind), unsigned(cs.totalRewardCash));
				PushNetPager(msg);
				ShowModeHudBanner(msg, 2800u, SOUND_CLOCK_TICK);
			}else if(cs.failed){
				char msg[80];
				std::snprintf(msg, sizeof(msg), "%s FAILED - TIME UP", CoopActivityName(cs.kind));
				PushNetPager(msg);
				ShowModeHudBanner(msg, 2200u, SOUND_CLOCK_TICK);
			}
		}
		gCoopActivityPrevActive = cs.active;

		if(cs.active){
			const Vec3 wp = cs.carryingTarget ? cs.dropoffPos : cs.targetPos;
			const bool hasWp = (cs.kind != CoopActivityKind::Rampage);
			if(hasWp){
				const float ddx = wp.x - gCoopActivityBlipPos.x;
				const float ddy = wp.y - gCoopActivityBlipPos.y;
				if(gCoopActivityBlip == 0 || (ddx * ddx + ddy * ddy) > 9.0f){
					if(gCoopActivityBlip != 0)
						CRadar::ClearBlip(gCoopActivityBlip);
					const uint8 blipCol =
						(cs.kind == CoopActivityKind::Vigilante) ? 0u :
						((cs.kind == CoopActivityKind::Paramedic) ? 1u :
						((cs.kind == CoopActivityKind::Firefighter) ? 3u : 4u));
					gCoopActivityBlip = CRadar::SetCoordBlip(
						BLIP_COORD, CVector(wp.x, wp.y, wp.z), blipCol, BLIP_DISPLAY_BLIP_ONLY);
					gCoopActivityBlipPos = wp;
				}
				CVector mPos = SnapMarkerToStreet(wp, 0.25f);
				CVector mArrow(mPos.x, mPos.y, mPos.z + 3.2f);
				uint8 rCol = 255u, gCol = 210u, bCol = 40u;
				if(cs.kind == CoopActivityKind::Vigilante){ rCol = 245u; gCol = 55u; bCol = 55u; }
				else if(cs.kind == CoopActivityKind::Paramedic){ rCol = 55u; gCol = 235u; bCol = 95u; }
				else if(cs.kind == CoopActivityKind::Firefighter){ rCol = 255u; gCol = 120u; bCol = 30u; }
				// Derive unique marker ID per (kind, level, carryingTarget) so re3 PlaceMarkerSet
				// moves and recolors the 3D cylinder whenever pickup->dropoff or level advances!
				const uint32_t dynMarkerBase = 0x5B000000u |
					((static_cast<uint32_t>(cs.kind) & 0x0Fu) << 12u) |
					((static_cast<uint32_t>(cs.level) & 0xFFu) << 3u) |
					(cs.carryingTarget ? 2u : 0u);
				C3dMarkers::PlaceMarkerSet(dynMarkerBase, MARKERTYPE_CYLINDER, mPos,
					cs.carryingTarget ? 3.5f : 2.8f, rCol, gCol, bCol, 200, 512, 0.2f, 0);
				C3dMarkers::PlaceMarker(dynMarkerBase | 1u, MARKERTYPE_ARROW, mArrow,
					2.4f, rCol, gCol, bCol, 240, 512, 0.28f, 0);

				// Keep a live fire burning at the Firefighter target spot for water-cannon extinguishing.
				if(cs.kind == CoopActivityKind::Firefighter && localPed != nil &&
				   (gLastCoopFireRefreshMs == 0u || nowMs - gLastCoopFireRefreshMs >= 3000u)){
					const CVector lp = localPed->GetPosition();
					const float fdx = lp.x - mPos.x;
					const float fdy = lp.y - mPos.y;
					if(fdx * fdx + fdy * fdy <= 150.0f * 150.0f){
						gLastCoopFireRefreshMs = nowMs;
						gFireManager.StartFire(mPos, 1.8f, false);
					}
				}
				// Spawn a live street criminal for Co-op Vigilante OR live NPC patient/fare for
				// Co-op Paramedic & Taxi at the active target waypoint (host/starter spawns once per level).
				static uint32_t sLastCoopActivityNpcKey = 0u;
				const uint32_t curActNpcKey = (static_cast<uint32_t>(cs.kind) << 16u) |
				                              (static_cast<uint32_t>(cs.level) << 1u) |
				                              (cs.carryingTarget ? 1u : 0u);
				const bool shouldSpawnNpc =
					!cs.carryingTarget &&
					(cs.kind == CoopActivityKind::Vigilante ||
					 cs.kind == CoopActivityKind::Paramedic ||
					 cs.kind == CoopActivityKind::Taxi) &&
					(gRole == SessionRole::HostListenServer || gClient->LocalPlayerId() == cs.starterPlayerId) &&
					localPed != nil && curActNpcKey != sLastCoopActivityNpcKey;
				if(shouldSpawnNpc){
					const CVector lp = localPed->GetPosition();
					const float ndx = lp.x - mPos.x, ndy = lp.y - mPos.y;
					if(ndx * ndx + ndy * ndy <= 155.0f * 155.0f &&
					   CPools::GetPedPool() != nil && CPools::GetPedPool()->GetNoOfFreeSpaces() > 10){
						const int32 npcModel = (cs.kind == CoopActivityKind::Vigilante)
							? MI_GANG01
							: ((cs.kind == CoopActivityKind::Paramedic) ? MI_MALE01 : MI_FEMALE01);
						if(CStreaming::HasModelLoaded(npcModel) && CModelInfo::GetModelInfo(npcModel) != nil){
							CCivilianPed *npc = new CCivilianPed(
								cs.kind == CoopActivityKind::Vigilante ? PEDTYPE_GANG1 : PEDTYPE_CIVMALE,
								npcModel);
							if(npc != nil){
								npc->SetPosition(CVector(mPos.x, mPos.y, mPos.z + 0.8f));
								npc->SetOrientation(0.0f, 0.0f, 0.0f);
								npc->m_fHealth = (cs.kind == CoopActivityKind::Vigilante) ? 120.0f : 100.0f;
								if(cs.kind == CoopActivityKind::Vigilante){
									npc->GiveWeapon(WEAPONTYPE_COLT45, 200);
									npc->SetCurrentWeapon(WEAPONTYPE_COLT45);
									npc->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, localPed);
								}
								CWorld::Add(npc);
								sLastCoopActivityNpcKey = curActNpcKey;
							}
						}else{
							CStreaming::RequestModel(npcModel, 0);
						}
					}
				}
			}else if(gCoopActivityBlip != 0){
				CRadar::ClearBlip(gCoopActivityBlip);
				gCoopActivityBlip = 0;
			}

			// Show active Co-op Side-Activity status on persistent Classic/Immersive HUD strip.
			if((nowMs - gLastHudStripRefreshMs >= 1200u) &&
			   (gLastPersistentHudHintMs == 0u || nowMs - gLastPersistentHudHintMs >= 1100u)){
				const std::string csum = FormatCoopActivitySummary(cs);
				if(!csum.empty()){
					gLastHudStripRefreshMs = nowMs;
					wchar wstrip[160]{};
					AsciiToUnicode(csum.c_str(), wstrip);
					CHud::SetHelpMessage(wstrip, true);
				}
			}
		}else if(gCoopActivityBlip != 0){
			CRadar::ClearBlip(gCoopActivityBlip);
			gCoopActivityBlip = 0;
		}
	}

	// P3-8: Always register voice playback mixer while connected (even if local mic is muted!)
	// so players with muted mics still hear teammates speaking in 3D proximity / team radio.
	const bool playbackOn = (gMasterVoiceVolumePct > 0u);
	if(playbackOn){
		if(!gVoiceMixRegistered){
			QuestAudio::SetVoiceMixCallback(&MixMultiplayerVoice48k);
			gVoiceMixRegistered = true;
		}
	}else if(gVoiceMixRegistered){
		QuestAudio::SetVoiceMixCallback(nullptr);
		gVoiceMixRegistered = false;
	}

	const bool micEnabled = (gSelectedVoice != VoiceChannelMode::Off);
	if(micEnabled){
		if(!NativeAudioOutput::IsMicCaptureActive() &&
		   (gLastMicRetryMs == 0u || nowMs - gLastMicRetryMs >= 1500u)){
			gLastMicRetryMs = nowMs;
			NativeAudioOutput::StartMicCapture();
		}
		if(NativeAudioOutput::IsMicCaptureActive()){
			// Natural VR walkie-talkie PTT gesture: hold Left Grip near ear/shoulder (<= 0.30 m from HMD)
			// when in Push-to-Talk mode (works alongside keyboard 'T' PTT with zero button conflicts!).
			bool vrShoulderPtt = false;
			if(gSelectedVoiceInputMode == VoiceInputMode::PushToTalk && OculusVR::AreTrackedHandsEnabled()){
				CMatrix lhMat{};
				float lhGrip = 0.0f, lhTrig = 0.0f;
				if(OculusVR::GetTrackedVisualHandMatrix(0, &lhMat, &lhGrip, &lhTrig) && lhGrip >= 0.65f){
					const CVector hmdP = TheCamera.GetMatrix().GetPosition();
					const CVector handP = lhMat.GetPosition();
					const float dSq = (handP - hmdP).MagnitudeSqr();
					vrShoulderPtt = (dSq <= 0.34f * 0.34f);
				}
			}
			const bool effectivePtt = gLocalPttHeld || vrShoulderPtt;
			const float farEndRms = gFarEndVoiceRms.load(std::memory_order_relaxed);
			int16_t pcm16k[kVoiceFrameSamples]{};
			std::vector<uint8_t> encoded;
			for(int frames = 0; frames < 4 && NativeAudioOutput::PopMicFrame16k(pcm16k); ++frames){
				gLocalVoiceDsp.Process20ms(pcm16k, farEndRms);
				const bool shouldTx = (gSelectedVoiceInputMode == VoiceInputMode::PushToTalk)
					? effectivePtt
					: gLocalVoiceVad.ProcessFrame(pcm16k);
				if(shouldTx){
					gLocalMicSpeakingUntilMs = nowMs + 320u;
					// TeamRadio is bandpassed to 350 Hz - 3.4 kHz anyway -> use 8 kHz narrowband ADPCM (84 B/frame, -49% bandwidth)!
					const VoiceCodecId codec = (gSelectedVoice == VoiceChannelMode::TeamRadio)
						? VoiceCodecId::ImaAdpcm8k
						: VoiceCodecId::ImaAdpcm16k;
					if(codec == VoiceCodecId::ImaAdpcm8k)
						ImaAdpcmCodec::Encode20ms8k(pcm16k, encoded);
					else
						ImaAdpcmCodec::Encode20ms(pcm16k, encoded);
					gClient->SendVoiceFrame(
						gSelectedVoice, codec, gLocalVoiceSeq++,
						encoded.data(), encoded.size());
				}
			}
		}
	}else{
		if(NativeAudioOutput::IsMicCaptureActive())
			NativeAudioOutput::StopMicCapture();
		gLocalMicSpeakingUntilMs = 0u;
	}

	// Publish listener pose via lock-free seqlock and push decoded voice frames into per-speaker
	// lock-free SPSC queues (zero mutexes touched by the real-time audio callback!).
	const CMatrix &camMat = TheCamera.GetMatrix();
	const CVector lp = camMat.GetPosition();
	const CVector lr = camMat.GetRight();
	const CVector lf = camMat.GetForward();
	const CVector lu = camMat.GetUp();
	const uint32_t nextSeq = gVoiceListenerSeq.load(std::memory_order_relaxed) + 1u;
	gVoiceListenerSeq.store(nextSeq, std::memory_order_release);
	gVoiceListenerPos = { lp.x, lp.y, lp.z };
	gVoiceListenerRight = { lr.x, lr.y, lr.z };
	gVoiceListenerForward = { lf.x, lf.y, lf.z };
	gVoiceListenerUp = { lu.x, lu.y, lu.z };
	gVoiceListenerSeq.store(nextSeq + 1u, std::memory_order_release);
	gVoiceListenerValid.store(playbackOn, std::memory_order_release);

	const float masterScale = static_cast<float>(gMasterVoiceVolumePct) * 0.01f;
	const uint16_t localVehId = gClient->LocalVehicleId();
	for(const auto &rkv : gRemoteProxies){
		if(rkv.first >= kMaxVoiceSpeakerSlots) continue;
		VoiceSpeakerSlot &slot = gVoiceSlots[rkv.first];
		const auto prefIt = gPeerVoicePrefs.find(rkv.first);
		const PeerVoicePref pref = (prefIt != gPeerVoicePrefs.end()) ? prefIt->second : PeerVoicePref{};
		const Vec3 hp = rkv.second.lastSampled.WorldHeadCenter();
		slot.muted.store(pref.muted, std::memory_order_relaxed);
		slot.gainMultiplier.store(pref.muted ? 0.0f : (masterScale * static_cast<float>(pref.volumePct) * 0.01f), std::memory_order_relaxed);
		slot.headX.store(hp.x, std::memory_order_relaxed);
		slot.headY.store(hp.y, std::memory_order_relaxed);
		slot.headZ.store(hp.z, std::memory_order_relaxed);
		slot.sameVehicle.store(
			(localVehId != kInvalidEntityId) &&
			rkv.second.lastSampled.inVehicle &&
			(rkv.second.lastSampled.vehicleNetId == localVehId),
			std::memory_order_relaxed);
	}

	VoiceWirePacket vp{};
	while(gClient->PopVoicePacket(vp)){
		if(!playbackOn || vp.speakerPlayerId >= kMaxVoiceSpeakerSlots)
			continue;
		const auto prefIt = gPeerVoicePrefs.find(vp.speakerPlayerId);
		const PeerVoicePref pref = (prefIt != gPeerVoicePrefs.end()) ? prefIt->second : PeerVoicePref{};
		VoiceSpeakerSlot &slot = gVoiceSlots[vp.speakerPlayerId];
		const VoiceChannelMode mode = (vp.mode == VoiceChannelMode::TeamRadio)
			? VoiceChannelMode::TeamRadio
			: VoiceChannelMode::Proximity3D;
		slot.muted.store(pref.muted, std::memory_order_relaxed);
		slot.gainMultiplier.store(pref.muted ? 0.0f : (masterScale * static_cast<float>(pref.volumePct) * 0.01f), std::memory_order_relaxed);
		slot.mode.store(static_cast<uint8_t>(mode), std::memory_order_relaxed);
		slot.lastVoiceActiveMs.store(nowMs, std::memory_order_relaxed);
		auto rIt = gRemoteProxies.find(vp.speakerPlayerId);
		if(rIt != gRemoteProxies.end()){
			const Vec3 hp = rIt->second.lastSampled.WorldHeadCenter();
			slot.headX.store(hp.x, std::memory_order_relaxed);
			slot.headY.store(hp.y, std::memory_order_relaxed);
			slot.headZ.store(hp.z, std::memory_order_relaxed);
			slot.sameVehicle.store(
				(localVehId != kInvalidEntityId) &&
				rIt->second.lastSampled.inVehicle &&
				(rIt->second.lastSampled.vehicleNetId == localVehId),
				std::memory_order_relaxed);
		}
		if(!pref.muted){
			int16_t decodedPcm[kVoiceFrameSamples]{};
			if(ImaAdpcmCodec::DecodeAny(vp.codec, vp.encoded.data(), vp.encoded.size(), decodedPcm)){
				slot.inbox.Push(vp.seq, mode, decodedPcm);
				slot.active.store(true, std::memory_order_release);
			}
		}
	}

	std::vector<std::pair<uint8_t, Vec3>> activeSpeakers3d;
	for(uint8_t pid = 0; pid < kMaxVoiceSpeakerSlots; ++pid){
		const auto &slot = gVoiceSlots[pid];
		const uint32_t lastMs = slot.lastVoiceActiveMs.load(std::memory_order_relaxed);
		if(!slot.muted.load(std::memory_order_relaxed) && lastMs != 0u && nowMs <= lastMs + 380u){
			activeSpeakers3d.push_back({ pid, {
				slot.headX.load(std::memory_order_relaxed),
				slot.headY.load(std::memory_order_relaxed),
				slot.headZ.load(std::memory_order_relaxed)
			} });
		}
	}

	// P3-8: Pulsing 3D cyan/emerald speaking indicator floating above actively speaking remote avatars!
	for(const auto &sp3d : activeSpeakers3d){
		CVector spArrow(sp3d.second.x, sp3d.second.y, sp3d.second.z + 0.65f);
		C3dMarkers::PlaceMarker(0x5A100000u + static_cast<uint32>(sp3d.first),
			MARKERTYPE_ARROW, spArrow,
			0.45f, 45, 240, 175, 225, 256, 0.14f, 0);
	}
}

} // namespace

bool IsActive()
{
	return gRole != SessionRole::Offline;
}

SessionRole Role()
{
	return gRole;
}

void StepLocalPassengerLifecycle(CPlayerPed *localPed, uint32_t nowMs);

bool IsLocalPlayerPassenger()
{
	if(IsActive()){
		return gClient &&
		       gClient->LocalVehicleId() != kInvalidEntityId &&
		       gClient->LocalVehicleSeat() >= 1 &&
		       gClient->LocalVehicleSeat() <= 3;
	}
	return gSpPassengerVehRef >= 0 &&
	       gSpPassengerSeat >= 1 && gSpPassengerSeat <= 3 &&
	       ResolveVehiclePoolRef(gSpPassengerVehRef) != nil;
}

bool IsLocalPassengerTransitioning()
{
	return IsLocalPlayerPassenger() &&
	       (gPassengerPhase == PassengerTransitionPhase::Entering ||
	        gPassengerPhase == PassengerTransitionPhase::Exiting ||
	        gPassengerPhase == PassengerTransitionPhase::DraggedOut);
}

bool GetLocalPassengerVehicleAndSeat(CVehicle **outVeh, uint8_t *outSeat)
{
	if(!IsLocalPlayerPassenger())
		return false;
	CVehicle *veh = IsActive()
		? FindSyncedVehicleByNetId(gClient->LocalVehicleId())
		: ResolveVehiclePoolRef(gSpPassengerVehRef);
	if(veh == nil)
		return false;
	if(outVeh != nullptr)
		*outVeh = veh;
	if(outSeat != nullptr)
		*outSeat = IsActive() ? gClient->LocalVehicleSeat() : gSpPassengerSeat;
	return true;
}

void StepLocalPassengerLifecycle(CPlayerPed *localPed, uint32_t nowMs)
{
	const bool isPassengerNow = (localPed != nil && IsLocalPlayerPassenger());
	CVehicle *curPaxVeh = nil;
	uint8_t curPaxSeat = 7;
	if(isPassengerNow)
		GetLocalPassengerVehicleAndSeat(&curPaxVeh, &curPaxSeat);
	const bool spBlocked = !IsActive() &&
		(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
		 FrontEndMenuManager.m_bGameNotLoaded || CGame::playingIntro);
	const bool paxVehExploded =
		isPassengerNow && curPaxVeh != nil &&
		(curPaxVeh->GetStatus() == STATUS_WRECKED || curPaxVeh->bRenderScorched || curPaxVeh->m_fHealth <= 0.0f);
	if(isPassengerNow && (IsLocalPlayerDeadOrBusted(localPed) || paxVehExploded || spBlocked)){
		const uint16_t paxVehId = (IsActive() && gClient) ? gClient->LocalVehicleId() : kSpPassengerSentinelVehId;
		if(IsActive() && gClient && paxVehId != kInvalidEntityId)
			gClient->RequestLeaveVehicleSeat(paxVehId);
		RestoreLocalPassengerPhysicsState();
		gPassengerComfort.Reset();
		gPassengerPhase = PassengerTransitionPhase::None;
		gWasLocalPassenger = false;
		gLocalPassengerVehId = kInvalidEntityId;
		gLocalPassengerSeat = 7;
		gSpPassengerVehRef = -1;
		gSpPassengerSeat = 7;
		gPaxExitVehId = kInvalidEntityId;
		if(curPaxVeh != nil && curPaxSeat >= 1 && curPaxSeat <= 3){
			gLocalPassengerDoorVehId = paxVehId;
			gSpPassengerDoorVehRef = CPools::GetVehicleRef(curPaxVeh);
			gLocalPassengerDoorSeat = curPaxSeat;
			gLocalPassengerDoorOpenUntilMs = nowMs + 380u;
			OpenVehicleDoorForSeat(curPaxVeh, curPaxSeat, 1.0f);
		}
		if(paxVehExploded && localPed->m_nPedState != PED_DEAD &&
		   CWorld::Players[CWorld::PlayerInFocus].m_WBState == WBSTATE_PLAYING){
			const bool invuln = (!IsActive() || (gClient && gClient->ServerManifest().allowCheats)) &&
				IsLocalPlayerInvulnerable(localPed);
			if(!invuln){
				localPed->m_fHealth = 0.0f;
				localPed->SetDead();
			}
		}
	}else if(isPassengerNow){
		SyncLocalPassengerSeatPose(false);
		StepLocalPassengerThreatAndArrest(nowMs);
	}else if(gWasLocalPassenger || gPassengerPhase != PassengerTransitionPhase::None || gSpPassengerVehRef >= 0){
		ReleaseDraggedOutPuller(gPaxDragPullerRef);
		RestoreLocalPassengerPhysicsState();
		gPassengerComfort.Reset();
		gPassengerPhase = PassengerTransitionPhase::None;
		gWasLocalPassenger = false;
		gLocalPassengerVehId = kInvalidEntityId;
		gLocalPassengerSeat = 7;
		gSpPassengerVehRef = -1;
		gSpPassengerSeat = 7;
		gPaxExitVehId = kInvalidEntityId;
		gPaxDragIsArrest = false;
		gPaxDragPullerRef = -1;
		gPaxDragPullerAnimId = -1;
		gPaxDragOpenDoorSec = 0.0f;
	}
	StepLocalPassengerPostDragPullerHold(nowMs);
	if(!isPassengerNow && gLocalPassengerDoorOpenUntilMs != 0u){
		CVehicle *veh = (!IsActive() || gLocalPassengerDoorVehId == kSpPassengerSentinelVehId)
			? ResolveVehiclePoolRef(gSpPassengerDoorVehRef)
			: FindSyncedVehicleByNetId(gLocalPassengerDoorVehId);
		if(veh != nil && nowMs < gLocalPassengerDoorOpenUntilMs){
			const float rem = static_cast<float>(gLocalPassengerDoorOpenUntilMs - nowMs) / 380.0f;
			OpenVehicleDoorForSeat(veh, gLocalPassengerDoorSeat, std::clamp(rem, 0.0f, 1.0f));
		}else{
			if(veh != nil)
				OpenVehicleDoorForSeat(veh, gLocalPassengerDoorSeat, 0.0f);
			gLocalPassengerDoorOpenUntilMs = 0u;
			gSpPassengerDoorVehRef = -1;
		}
	}
}

static void PlayLocalPassengerAnim(CPlayerPed *localPed, AnimationId targetAnim, float animDt, bool oneShot)
{
	if(localPed == nil)
		return;
	RpClump *clump = SafeGetClump(localPed);
	if(clump == nil || !RpAnimBlendClumpIsInitialized(clump))
		return;
	if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
		CAnimBlendLink *link = clumpData->link.next;
		while(link != nil){
			CAnimBlendLink *nextLink = link->next;
			CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
			if(assoc != nil && assoc->animId != targetAnim){
				if(localPed->m_pVehicleAnim == assoc)
					localPed->m_pVehicleAnim = nil;
				delete assoc;
			}
			link = nextLink;
		}
	}
	CAnimBlendAssociation *active = RpAnimBlendClumpGetAssociation(clump, targetAnim);
	if(static_cast<int32>(targetAnim) != gLocalPassengerAnimId || active == nil){
		active = CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, targetAnim, 100.0f);
		gLocalPassengerAnimId = static_cast<int32>(targetAnim);
	}
	if(active != nil){
		// Always re-pin weight/delta/flags every tick so CPlayerPed::SetRealMoveAnim()
		// (which blends ANIM_STD_IDLE with blendDelta=-8 on full-body anims) can never
		// fade out or delete the passenger animation.
		active->blendAmount = 1.0f;
		active->blendDelta = 0.0f;
		active->flags &= ~(ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE);
		if(oneShot){
			active->speed = 1.0f;
			active->flags |= ASSOC_RUNNING;
			active->flags &= ~ASSOC_REPEAT;
		}else{
			// CAR_SIT_P / CAR_SIT_P_LO hold the upright seated pose at t=0; advancing
			// or looping their timeline plays crash/slump/lean keyframes that throw
			// the upper body and VR camera around the cabin! Freeze cleanly at t=0.
			active->speed = 0.0f;
			active->flags &= ~(ASSOC_RUNNING | ASSOC_REPEAT);
			active->SetCurrentTime(0.0f);
		}
	}
	static uint32 gLastPaxAnimAdvanceFrame = 0xFFFFFFFFu;
	const uint32 curFrame = CTimer::GetFrameCounter();
	const float effectiveDt = (curFrame == gLastPaxAnimAdvanceFrame)
		? 0.001f
		: std::clamp(animDt, 0.001f, 0.05f);
	gLastPaxAnimAdvanceFrame = curFrame;
	RpAnimBlendClumpUpdateAnimations(clump, effectiveDt);
}

CVector ComputeSafeDoorExitWorldPos(CVehicle *veh, uint8_t seatIndex, CPlayerPed *localPed)
{
	CVector seat(0.45f, 0.0f, 0.15f);
	if(CVehicleModelInfo *mi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(veh->GetModelIndex())))
		seat = mi->GetFrontSeatPosn();
	float halfW = 0.90f;
	if(CColModel *col = veh->GetColModel())
		halfW = std::clamp(col->boundingBox.max.x, 0.72f, 1.35f);
	const Vec3 fs{ seat.x, seat.y, seat.z };
	const CMatrix &vm = veh->GetMatrix();
	const float absX = std::fabs(seat.x) > 0.05f ? std::fabs(seat.x) : 0.45f;
	const CVector seatWorld = vm * CVector((seatIndex == 0 || seatIndex == 2) ? -absX : absX,
	                                       (seatIndex >= 2) ? (seat.y - 0.80f) : seat.y,
	                                       seat.z + 0.04f);
	const float feetOffset = (localPed != nil)
		? std::max(0.95f, localPed->GetDistanceFromCentreOfMassToBaseOfModel())
		: 1.02f;

	// Try: 1) clear door-side curb offset, 2) tighter clearance, 3) opposite door.
	const uint8_t oppSeat = (seatIndex == 1) ? 0u : ((seatIndex == 2) ? 3u : ((seatIndex == 3) ? 2u : 1u));
	const struct Candidate { uint8_t seat; float clearance; } candidates[3] = {
		{ seatIndex, 0.56f },
		{ seatIndex, 0.36f },
		{ oppSeat,   0.56f }
	};

	CEntity *savedIgnore = CWorld::pIgnoreEntity;
	CWorld::pIgnoreEntity = veh;
	CVector chosen = seatWorld;
	bool found = false;
	for(const auto &cand : candidates){
		const Vec3 loc = ComputeDoorSideExitLocalOffset(cand.seat, halfW, &fs, cand.clearance);
		CVector world = vm * CVector(loc.x, loc.y, loc.z);
		CColPoint wallHit{};
		CEntity *wallEnt = nil;
		const bool blocked = CWorld::ProcessLineOfSight(
			seatWorld + CVector(0.0f, 0.0f, 0.35f),
			world + CVector(0.0f, 0.0f, 0.35f),
			wallHit, wallEnt,
			/*buildings=*/true, /*vehicles=*/false, /*peds=*/false,
			/*objects=*/true, /*dummies=*/false, /*seeThrough=*/false, /*ignoreSome=*/false);
		if(blocked)
			continue;
		bool groundFound = false;
		const float gz = CWorld::FindGroundZFor3DCoord(world.x, world.y, world.z + 1.2f, &groundFound);
		if(groundFound && std::fabs(gz - world.z) < 4.5f){
			world.z = gz + feetOffset;
		}else{
			world.z = veh->GetPosition().z + 0.25f;
		}
		chosen = ClampToSafeWorldSectorBounds({ world.x, world.y, world.z });
		found = true;
		break;
	}
	CWorld::pIgnoreEntity = savedIgnore;
	if(!found){
		const Vec3 loc = ComputeDoorSideExitLocalOffset(seatIndex, halfW, &fs, 0.46f);
		CVector world = vm * CVector(loc.x, loc.y, loc.z);
		world.z = veh->GetPosition().z + 0.35f;
		chosen = ClampToSafeWorldSectorBounds({ world.x, world.y, world.z });
	}
	return chosen;
}

void FinalizePassengerExitNow(CVehicle *veh, uint16_t vehId, uint8_t seat)
{
	CPlayerPed *localPed = FindPlayerPed();
	const uint32_t nowMs = SessionClockMs();
	const float preservedYaw = (localPed != nil) ? localPed->m_fRotationCur : 0.0f;
	CVector exitPos(0.0f, 0.0f, 0.0f);
	bool haveExitPos = false;
	if(localPed != nil && veh != nil){
		exitPos = ComputeSafeDoorExitWorldPos(veh, seat, localPed);
		haveExitPos = true;
	}
	if(IsActive() && gClient && vehId != kInvalidEntityId && vehId != kSpPassengerSentinelVehId)
		gClient->RequestLeaveVehicleSeat(vehId);
	RestoreLocalPassengerPhysicsState();
	gPassengerComfort.Reset();
	gPassengerPhase = PassengerTransitionPhase::None;
	gWasLocalPassenger = false;
	gLocalPassengerVehId = kInvalidEntityId;
	gLocalPassengerSeat = 7;
	gSpPassengerVehRef = -1;
	gSpPassengerSeat = 7;
	gPaxEnterPullOutSec = 0.0f;
	gPaxEnterDidDragNpc = false;
	gPaxExitVehId = kInvalidEntityId;
	gPaxDragIsArrest = false;
	gPaxDragPullerRef = -1;
	gPaxDragPullerAnimId = -1;
	gPaxDragOpenDoorSec = 0.0f;
	if(veh != nil){
		gLocalPassengerDoorVehId = vehId;
		gSpPassengerDoorVehRef = CPools::GetVehicleRef(veh);
		gLocalPassengerDoorSeat = seat;
		gLocalPassengerDoorOpenUntilMs = nowMs + 380u;
		OpenVehicleDoorForSeat(veh, seat, 1.0f);
	}
	if(localPed != nil && haveExitPos){
		localPed->Teleport(exitPos);
		localPed->m_vecMoveSpeed = CVector(0.0f, 0.0f, 0.0f);
		localPed->m_vecTurnSpeed = CVector(0.0f, 0.0f, 0.0f);
		localPed->m_collPoly.valid = false;
		localPed->m_pCurrentPhysSurface = nil;
		localPed->m_pCurSurface = nil;
		localPed->bIsStanding = true;
		localPed->bWasStanding = true;
		localPed->bIsInTheAir = false;
		localPed->bIsLanding = false;
		localPed->SetHeading(preservedYaw);
		localPed->GetMatrix().UpdateRW();
		localPed->UpdateRwFrame();
	}
}

static void SyncLocalPassengerSeatPoseImpl(bool postPhysics, bool preRenderRefresh)
{
	CPlayerPed *localPed = FindPlayerPed();
	CVehicle *veh = nil;
	uint8_t pSeat = 7;
	if(localPed == nil || IsLocalPlayerDeadOrBusted(localPed) || !GetLocalPassengerVehicleAndSeat(&veh, &pSeat) || veh == nil)
		return;

	const uint16_t pVehId = (IsActive() && gClient) ? gClient->LocalVehicleId() : kSpPassengerSentinelVehId;
	const uint32_t nowMs = SessionClockMs();

	// Seat & door geometry matching PositionPedInVehicleSeat() identically.
	CVector seat(0.45f, 0.0f, 0.15f);
	if(CVehicleModelInfo *mi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(veh->GetModelIndex())))
		seat = mi->GetFrontSeatPosn();
	float halfW = 0.90f;
	if(CColModel *col = veh->GetColModel())
		halfW = std::clamp(col->boundingBox.max.x, 0.72f, 1.35f);
	const Vec3 fs{ seat.x, seat.y, seat.z };
	const float absX = std::fabs(seat.x) > 0.05f ? std::fabs(seat.x) : 0.45f;
	float localX = (pSeat == 0 || pSeat == 2) ? -absX : absX;
	const float localY = (pSeat >= 2) ? (seat.y - 0.80f) : seat.y;
	const float localZ = seat.z + 0.04f;
	if(veh->IsBoat())
		localX = 0.0f;

	const CMatrix &vm = veh->GetMatrix();
	const CVector seatLocal(localX, localY, localZ);
	const Vec3 threshV = ComputeDoorSideExitLocalOffset(pSeat, halfW, &fs, 0.40f);
	const CVector doorThresholdLocal(threshV.x, threshV.y, threshV.z);

	if(!gWasLocalPassenger || gLocalPassengerVehId != pVehId || gLocalPassengerSeat != pSeat){
		const CVector rel = localPed->GetPosition() - veh->GetPosition();
		CVector startLocal(
			DotProduct(rel, vm.GetRight()),
			DotProduct(rel, vm.GetForward()),
			DotProduct(rel, vm.GetUp()));
		const CVector deltaFromThresh = startLocal - doorThresholdLocal;
		if(deltaFromThresh.MagnitudeSqr() > 1.8f * 1.8f)
			startLocal = doorThresholdLocal;
		gPaxEnterStartLocal = startLocal;
		gPaxEnterPullOutSec = 0.0f;
		gPaxEnterDidDragNpc = false;
		if(FindNpcInVehiclePassengerSeat(veh, pSeat) != nil){
			const bool enterRight = (pSeat == 1 || pSeat == 3);
			const AnimationId pullAnim = enterRight
				? (veh->bLowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_RHS : ANIM_STD_CAR_PULL_OUT_PED_RHS)
				: (veh->bLowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_LHS : ANIM_STD_CAR_PULL_OUT_PED_LHS);
			float pullSec = 1.05f;
			if(CAnimBlendAssociation *tmpl = CAnimManager::GetAnimAssociation(ASSOCGRP_STD, pullAnim)){
				if(tmpl->hierarchy != nil && tmpl->hierarchy->totalLength > 0.35f)
					pullSec = std::clamp(tmpl->hierarchy->totalLength, 0.85f, 1.45f);
			}
			gPaxEnterPullOutSec = pullSec;
		}
		gPaxTransStartMs = nowMs;
		gPassengerPhase = PassengerTransitionPhase::Entering;
		gWasLocalPassenger = true;
		gLocalPassengerVehId = pVehId;
		gLocalPassengerSeat = pSeat;
		gLocalPassengerAnimId = -1;
		gLocalPassengerDoorVehId = pVehId;
		gLocalPassengerDoorSeat = pSeat;
		gLocalPassengerDoorOpenUntilMs = 0u;
	}

	// Keep the passenger grounded and out of airborne/fall states: with bUsesCollision=false,
	// CPhysical::ProcessControl clears bIsStanding every tick, which otherwise causes
	// CPed::ProcessControl to trigger bIsInTheAir -> PED_FALL / ANIM_STD_FALL after ~1-1.5s,
	// collapsing the head onto the legs and shutting off Sitting Body IK.
	localPed->bUsesCollision = false;
	localPed->bAffectedByGravity = false;
	localPed->bIsStanding = true;
	localPed->bWasStanding = true;
	localPed->bIsInTheAir = false;
	localPed->bIsLanding = false;
	localPed->bFallenDown = false;
	localPed->bIsDucking = false;
	localPed->m_collPoly.valid = false;
	localPed->m_pCurrentPhysSurface = nil;
	// Clear stale cull-zone surface from before boarding so CCullZones (Chinatown, Portland
	// Police/Hospital, etc.) never cull the passenger while riding with bUsesCollision=false.
	localPed->m_pCurSurface = nil;
	gPassengerCollisionSuspended = true;
	if(!postPhysics && !localPed->DyingOrDead()){
		if(VrRagdoll::Owns(localPed))
			VrRagdoll::Release(localPed);
		const PedState st = localPed->m_nPedState;
		if(localPed->EnteringCar() ||
		   st == PED_SEEK_CAR ||
		   st == PED_OPEN_DOOR ||
		   st == PED_ENTER_CAR ||
		   st == PED_EXIT_CAR ||
		   st == PED_FALL ||
		   st == PED_GETUP ||
		   st == PED_STAGGER ||
		   st == PED_DIVE_AWAY ||
		   st == PED_STEP_AWAY ||
		   st == PED_JUMP ||
		   st == PED_HANDS_UP ||
		   st == PED_DRAG_FROM_CAR ||
		   st == PED_FLEE_POS ||
		   st == PED_FLEE_ENTITY){
			if(localPed->EnteringCar())
				localPed->QuitEnteringCar();
			if(st == PED_FALL)
				localPed->ClearFall();
			localPed->ClearObjective();
			localPed->SetPedState(PED_IDLE);
			localPed->SetMoveState(PEDMOVE_STILL);
			localPed->RestoreHeadingRate();
		}
	}

	const bool rightSide = (pSeat == 1 || pSeat == 3);
	const float animDt = (postPhysics || preRenderRefresh)
		? 0.001f
		: std::clamp(CTimer::GetTimeStepInSeconds(), 0.001f, 0.05f);
	CVector targetWorld = vm * seatLocal;
	AnimationId activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_SIT_P_LO : ANIM_STD_CAR_SIT_P;
	bool oneShotAnim = false;

	if(gPassengerPhase == PassengerTransitionPhase::Entering){
		const float elapsedSec = static_cast<float>(nowMs - gPaxTransStartMs) * 0.001f;
		const float pullEndSec = 0.24f + gPaxEnterPullOutSec;
		if(elapsedSec < 0.24f){
			const float openU = std::clamp(elapsedSec / 0.24f, 0.0f, 1.0f);
			OpenVehicleDoorForSeat(veh, pSeat, openU);
			if(veh->pDriver != nil && !veh->pDriver->IsPlayer())
				veh->AutoPilot.m_nCruiseSpeed = 0;
			const float s = openU * openU * (3.0f - 2.0f * openU);
			const CVector curLocal = gPaxEnterStartLocal + (doorThresholdLocal - gPaxEnterStartLocal) * s;
			targetWorld = vm * curLocal;
			activeAnim = rightSide ? ANIM_STD_CAR_OPEN_DOOR_RHS : ANIM_STD_CAR_OPEN_DOOR_LHS;
			oneShotAnim = true;
		}else if(gPaxEnterPullOutSec > 0.0f && elapsedSec < pullEndSec){
			// Pull the occupying NPC passenger out of this seat before sliding in,
			// matching singleplayer carjack behavior instead of sitting on top of the NPC.
			OpenVehicleDoorForSeat(veh, pSeat, 1.0f);
			if(veh->pDriver != nil && !veh->pDriver->IsPlayer())
				veh->AutoPilot.m_nCruiseSpeed = 0;
			if(!gPaxEnterDidDragNpc && !postPhysics && !preRenderRefresh){
				DragNpcOutOfPassengerSeat(veh, pSeat, localPed);
				gPaxEnterDidDragNpc = true;
			}
			targetWorld = vm * doorThresholdLocal;
			if(rightSide)
				activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_RHS : ANIM_STD_CAR_PULL_OUT_PED_RHS;
			else
				activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_LHS : ANIM_STD_CAR_PULL_OUT_PED_LHS;
			oneShotAnim = true;
		}else{
			if(!postPhysics && !preRenderRefresh && FindNpcInVehiclePassengerSeat(veh, pSeat) != nil)
				ForceClearRemainingNpcInPassengerSeat(veh, pSeat, localPed);
			const float adjustedElapsed = std::max(0.24f, elapsedSec - gPaxEnterPullOutSec);
			const PassengerTransitionEval ev = EvaluatePassengerEnterTransition(adjustedElapsed);
			OpenVehicleDoorForSeat(veh, pSeat, ev.doorOpenRatio);
			const CVector curLocal = doorThresholdLocal + (seatLocal - doorThresholdLocal) * ev.slideAlpha;
			targetWorld = vm * curLocal;
			if(rightSide)
				activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_GET_IN_LO_RHS : ANIM_STD_CAR_GET_IN_RHS;
			else
				activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_GET_IN_LO_LHS : ANIM_STD_CAR_GET_IN_LHS;
			oneShotAnim = true;
			if(ev.completed){
				gPassengerPhase = PassengerTransitionPhase::Seated;
				gPaxEnterPullOutSec = 0.0f;
				gPaxEnterDidDragNpc = false;
				gLocalPassengerAnimId = -1;
				gLocalPassengerDoorVehId = pVehId;
				gLocalPassengerDoorSeat = pSeat;
				gLocalPassengerDoorOpenUntilMs = nowMs + 220u;
				if(veh->pDriver != nil && !veh->pDriver->IsPlayer() && veh->AutoPilot.m_nCruiseSpeed == 0)
					veh->AutoPilot.m_nCruiseSpeed = 14;
				activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_SIT_P_LO : ANIM_STD_CAR_SIT_P;
				oneShotAnim = false;
				targetWorld = vm * seatLocal;
			}
		}
	}else if(gPassengerPhase == PassengerTransitionPhase::Exiting){
		const float elapsedSec = static_cast<float>(nowMs - gPaxTransStartMs) * 0.001f;
		const PassengerTransitionEval ev = EvaluatePassengerExitTransition(elapsedSec);
		OpenVehicleDoorForSeat(veh, pSeat, ev.doorOpenRatio);
		const CVector seatWorld = vm * seatLocal;
		const CVector exitWorld = ComputeSafeDoorExitWorldPos(veh, pSeat, localPed);
		targetWorld = seatWorld + (exitWorld - seatWorld) * ev.slideAlpha;
		if(rightSide)
			activeAnim = veh->bLowVehicle ? ANIM_STD_GETOUT_LO_RHS : ANIM_STD_GETOUT_RHS;
		else
			activeAnim = veh->bLowVehicle ? ANIM_STD_GETOUT_LO_LHS : ANIM_STD_GETOUT_LHS;
		oneShotAnim = true;
		if(ev.completed){
			FinalizePassengerExitNow(veh, gPaxExitVehId != kInvalidEntityId ? gPaxExitVehId : pVehId, pSeat);
			return;
		}
	}else if(gPassengerPhase == PassengerTransitionPhase::DraggedOut){
		// Authentic GTA III 2-stage carjack sequence matching driver-side PedAI.cpp:2250-2510:
		// Stage 1: puller aligns parallel to the car at GetPositionToOpenCarDoor() and plays
		//          ANIM_STD_CAR_OPEN_DOOR_RHS/LHS while the door swings open and Claude stays seated.
		// Stage 2: puller plays ANIM_STD_CAR_PULL_OUT_PED_RHS/LHS (or _LO_) in lockstep with
		//          Claude's ANIM_STD_JACKEDCAR_RHS/LHS (or _LO_) glide onto the curb, then Claude
		//          plays ANIM_STD_GET_UP (or BUSTED) before the puller resumes attacking.
		const float elapsedSec = static_cast<float>(nowMs - gPaxTransStartMs) * 0.001f;
		const float carSpdMps = veh->GetMoveSpeed().Magnitude() * 50.0f;
		CPedPool *pPool = CPools::GetPedPool();
		CPed *puller = (pPool != nil && gPaxDragPullerRef >= 0) ? pPool->GetAt(gPaxDragPullerRef) : nil;
		const bool pullerInterrupted =
			(gPaxDragPullerRef >= 0) &&
			(puller == nil || puller->DyingOrDead() || puller->m_nPedState == PED_FALL);
		const bool earlyEscape =
			(elapsedSec < gPaxDragOpenDoorSec + 0.35f) && (carSpdMps > 6.5f || pullerInterrupted);
		if(earlyEscape){
			const bool wasArrest = gPaxDragIsArrest;
			const int32 pullerRef = gPaxDragPullerRef;
			ReleaseDraggedOutPuller(pullerRef);
			if(puller != nil && !puller->DyingOrDead() && !IsRemoteWorldReplicaPedRef(pullerRef) &&
			   !wasArrest && puller->IsPedInControl()){
				puller->SetAttackTimer(0);
				puller->SetShootTimer(0);
				puller->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, localPed);
				puller->SetObjectiveTimer(20000);
			}
			gPassengerPhase = PassengerTransitionPhase::Seated;
			gPaxDragIsArrest = false;
			gPaxDragPullerRef = -1;
			gPaxDragPullerAnimId = -1;
			gPaxDragOpenDoorSec = 0.0f;
			gLocalPassengerAnimId = -1;
			gLocalPassengerDoorVehId = pVehId;
			gLocalPassengerDoorSeat = pSeat;
			gLocalPassengerDoorOpenUntilMs = nowMs + 220u;
			localPed->m_bCanBeDamaged = true;
			activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_SIT_P_LO : ANIM_STD_CAR_SIT_P;
			oneShotAnim = false;
			targetWorld = vm * seatLocal;
		}else if(elapsedSec < gPaxDragOpenDoorSec){
			// Stage 1: Puller opens the passenger door while Claude is still seated.
			const float openDur = std::max(0.15f, gPaxDragOpenDoorSec);
			const float doorRatio = std::clamp(elapsedSec / openDur, 0.0f, 1.0f);
			OpenVehicleDoorForSeat(veh, pSeat, doorRatio);
			const AnimationId openAnim = rightSide ? ANIM_STD_CAR_OPEN_DOOR_RHS : ANIM_STD_CAR_OPEN_DOOR_LHS;
			if(!postPhysics && !preRenderRefresh && puller != nil){
				const float alignAlpha = std::clamp(elapsedSec / 0.18f, 0.0f, 1.0f);
				DriveDraggedOutPuller(puller, gPaxDragPullerRef, veh, pSeat, openAnim, elapsedSec,
				                      alignAlpha, false, vm * seatLocal);
			}
			activeAnim = veh->bLowVehicle ? ANIM_STD_CAR_SIT_P_LO : ANIM_STD_CAR_SIT_P;
			oneShotAnim = false;
			targetWorld = vm * seatLocal;
		}else{
			// Stage 2: Door is open — puller plays CAR_PULL_OUT_PED_* in lockstep with JACKEDCAR_*.
			const float dragElapsed = elapsedSec - gPaxDragOpenDoorSec;
			if(rightSide)
				activeAnim = veh->bLowVehicle ? ANIM_STD_JACKEDCAR_LO_RHS : ANIM_STD_JACKEDCAR_RHS;
			else
				activeAnim = veh->bLowVehicle ? ANIM_STD_JACKEDCAR_LO_LHS : ANIM_STD_JACKEDCAR_LHS;
			oneShotAnim = true;
			float dragDurationSec = 1.45f;
			if(CAnimBlendAssociation *tmpl = CAnimManager::GetAnimAssociation(ASSOCGRP_STD, activeAnim)){
				if(tmpl->hierarchy != nil && tmpl->hierarchy->totalLength > 0.5f)
					dragDurationSec = std::clamp(tmpl->hierarchy->totalLength, 1.20f, 2.20f);
			}
			OpenVehicleDoorForSeat(veh, pSeat, 1.0f);
			const float u = std::clamp(dragElapsed / std::max(0.55f, dragDurationSec * 0.72f), 0.0f, 1.0f);
			const float ease = 1.0f - (1.0f - u) * (1.0f - u);
			const CVector seatWorld = vm * seatLocal;
			const CVector exitWorld = ComputeSafeDoorExitWorldPos(veh, pSeat, localPed);
			targetWorld = seatWorld + (exitWorld - seatWorld) * ease;

			if(!postPhysics && !preRenderRefresh && puller != nil){
				const AnimationId pullAnim = rightSide
					? (veh->bLowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_RHS : ANIM_STD_CAR_PULL_OUT_PED_RHS)
					: (veh->bLowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_LHS : ANIM_STD_CAR_PULL_OUT_PED_LHS);
				float pullDurationSec = dragDurationSec;
				if(CAnimBlendAssociation *ptmpl = CAnimManager::GetAnimAssociation(ASSOCGRP_STD, pullAnim)){
					if(ptmpl->hierarchy != nil && ptmpl->hierarchy->totalLength > 0.4f)
						pullDurationSec = std::clamp(ptmpl->hierarchy->totalLength, 0.80f, 2.20f);
				}
				const float alignAlpha = (gPaxDragOpenDoorSec > 0.01f)
					? 1.0f
					: std::clamp(dragElapsed / 0.16f, 0.0f, 1.0f);
				if(dragElapsed < pullDurationSec){
					DriveDraggedOutPuller(puller, gPaxDragPullerRef, veh, pSeat, pullAnim, dragElapsed,
					                      alignAlpha, false, exitWorld);
				}else{
					DriveDraggedOutPuller(puller, gPaxDragPullerRef, veh, pSeat, ANIM_STD_IDLE, 0.0f,
					                      1.0f, true, exitWorld);
				}
			}

			if(dragElapsed >= dragDurationSec){
				const bool wasArrest = gPaxDragIsArrest;
				const int32 pullerRef = gPaxDragPullerRef;
				const uint16_t exitVid = (gPaxExitVehId != kInvalidEntityId) ? gPaxExitVehId : pVehId;
				ReleaseDraggedOutPuller(pullerRef);
				FinalizePassengerExitNow(veh, exitVid, pSeat);
				puller = (pPool != nil && pullerRef >= 0) ? pPool->GetAt(pullerRef) : nil;
				if(wasArrest){
					if(puller != nil && puller->m_nPedType == PEDTYPE_COP &&
					   !IsRemoteWorldReplicaPedRef(pullerRef) && puller->IsPedInControl()){
						static_cast<CCopPed *>(puller)->SetArrestPlayer(localPed);
					}
					if(localPed->m_nPedState != PED_ARRESTED){
						localPed->m_nLastPedState = localPed->m_nPedState;
						localPed->SetPedState(PED_ARRESTED);
						localPed->m_bCanBeDamaged = false;
					}
					PushNetPager("BUSTED IN PASSENGER SEAT");
				}else{
					localPed->m_bCanBeDamaged = true;
					const CurbDragRecoveryPolicy recovery =
						EvaluateCurbDragRecoveryPolicy(WorldSession::comfortCurbDragRecovery);
					// When Horizon-Locked Comfort Curb & Drag-Out Recovery is enabled, play the
					// authentic ANIM_STD_GET_UP recovery animation with PedGetupCB and hold the
					// puller for 1.25 s before attacking instead of raw immediate tumble/punching.
					if(recovery.useAnimatedGetUp && localPed->CanSetPedState() && SafeGetClump(localPed) != nil){
						localPed->SetStoredState();
						localPed->SetPedState(PED_GETUP);
						localPed->bGetUpAnimStarted = true;
						if(CAnimBlendAssociation *getupAssoc = CAnimManager::BlendAnimation(
								SafeGetClump(localPed), ASSOCGRP_STD, ANIM_STD_GET_UP, 1000.0f)){
							getupAssoc->SetFinishCallback(CPed::PedGetupCB, localPed);
							RpAnimBlendClumpUpdateAnimations(SafeGetClump(localPed), 0.001f);
						}
					}
					if(recovery.pullerPostHoldMs > 0u &&
					   puller != nil && !puller->DyingOrDead() && !IsRemoteWorldReplicaPedRef(pullerRef)){
						gPaxDragPostHoldPullerRef = pullerRef;
						gPaxDragPostHoldUntilMs = nowMs + recovery.pullerPostHoldMs;
					}
					PushNetPager("PULLED FROM PASSENGER SEAT");
				}
				return;
			}
		}
	}else{
		// Seated: finish smoothly shutting the door after entry if still closing.
		if(gLocalPassengerDoorOpenUntilMs != 0u){
			if(nowMs < gLocalPassengerDoorOpenUntilMs){
				const float rem = static_cast<float>(gLocalPassengerDoorOpenUntilMs - nowMs) / 220.0f;
				OpenVehicleDoorForSeat(veh, pSeat, std::clamp(rem, 0.0f, 1.0f));
			}else{
				OpenVehicleDoorForSeat(veh, pSeat, 0.0f);
				gLocalPassengerDoorOpenUntilMs = 0u;
			}
		}
	}

	const CurbDragRecoveryPolicy slidePolicy =
		EvaluateCurbDragRecoveryPolicy(WorldSession::comfortCurbDragRecovery);
	const bool keepLevelSlide = slidePolicy.keepPedUprightDuringSlide &&
		(gPassengerPhase == PassengerTransitionPhase::Exiting ||
		 gPassengerPhase == PassengerTransitionPhase::DraggedOut);
	if(keepLevelSlide){
		CVector levelFwd(vm.GetForward().x, vm.GetForward().y, 0.0f);
		if(levelFwd.MagnitudeSqr() < 1e-4f)
			levelFwd = CVector(0.0f, 1.0f, 0.0f);
		else
			levelFwd.Normalise();
		const CVector levelUp(0.0f, 0.0f, 1.0f);
		const CVector levelRight(levelFwd.y, -levelFwd.x, 0.0f);
		localPed->GetMatrix().GetRight() = levelRight;
		localPed->GetMatrix().GetForward() = levelFwd;
		localPed->GetMatrix().GetUp() = levelUp;
	}else{
		localPed->GetMatrix().GetRight() = vm.GetRight();
		localPed->GetMatrix().GetForward() = vm.GetForward();
		localPed->GetMatrix().GetUp() = vm.GetUp();
	}
	localPed->SetPosition(ClampToSafeWorldSectorBounds({ targetWorld.x, targetWorld.y, targetWorld.z }));
	const float vehHeading = vm.GetForward().Heading();
	localPed->m_fRotationCur = vehHeading;
	localPed->m_fRotationDest = vehHeading;
	localPed->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	localPed->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	localPed->bIsDucking = false;

	if(!postPhysics){
		PlayLocalPassengerAnim(localPed, activeAnim, animDt, oneShotAnim);
	}
	// Cancel any baked horizontal root-bone translation inside CAR_GET_IN / GETOUT
	// animations so the rendered body & VR head glide strictly along our door<->seat curve
	// with zero double-slide or snap when switching to CAR_SIT_P or IDLE.
	if(oneShotAnim &&
	   (gPassengerPhase == PassengerTransitionPhase::Entering ||
	    gPassengerPhase == PassengerTransitionPhase::Exiting ||
	    gPassengerPhase == PassengerTransitionPhase::DraggedOut)){
		CVector waistOffLocal(0.0f, 0.0f, 0.0f);
		if(localPed->m_pFrames[PED_MID] != nil && localPed->m_pFrames[PED_MID]->frame != nil &&
		   SafeGetClump(localPed) != nil){
			RwFrame *waistFrame = RwFrameGetParent(localPed->m_pFrames[PED_MID]->frame);
			if(waistFrame != nil && waistFrame != RpClumpGetFrame(SafeGetClump(localPed))){
				const RwV3d &wPos = RwFrameGetMatrix(waistFrame)->pos;
				waistOffLocal = CVector(std::clamp(wPos.x, -1.2f, 1.2f), std::clamp(wPos.y, -1.2f, 1.2f), 0.0f);
			}
		}
		if(waistOffLocal.MagnitudeSqr() > 1e-6f){
			const CVector compensated = targetWorld - (vm.GetRight() * waistOffLocal.x + vm.GetForward() * waistOffLocal.y);
			localPed->SetPosition(ClampToSafeWorldSectorBounds({ compensated.x, compensated.y, compensated.z }));
		}
	}
	if(!postPhysics){
		localPed->GetMatrix().UpdateRW();
		localPed->UpdateRwFrame();
		if(!preRenderRefresh)
			localPed->RemoveAndAdd();
#ifdef PED_SKIN
		if(SafeGetClump(localPed) != nil && IsClumpSkinned(SafeGetClump(localPed)))
			localPed->UpdateRpHAnim();
#endif
	}else if(SafeGetClump(localPed) != nil){
		// Post-physics runs AFTER CPed::PreRender() / VrBodyIK::Apply() has already solved
		// the passenger's arms to the VR hands. Update ONLY the clump root translation/basis
		// so the seated body stays locked to a moving vehicle without wiping out VrBodyIK arms!
		if(RwFrame *clumpFrame = RpClumpGetFrame(SafeGetClump(localPed))){
			RwMatrix *m = RwFrameGetMatrix(clumpFrame);
			m->right = localPed->GetRight();
			m->up = localPed->GetForward();
			m->at = localPed->GetUp();
			m->pos = localPed->GetPosition();
			RwFrameUpdateObjects(clumpFrame);
		}
	}
}

void SyncLocalPassengerSeatPose(bool postPhysics)
{
	SyncLocalPassengerSeatPoseImpl(postPhysics, false);
}

void RefreshLocalPassengerPreRenderPose(CPed *ped)
{
	if(ped == nil || !ped->IsPlayer() || !IsLocalPlayerPassenger())
		return;
	SyncLocalPassengerSeatPoseImpl(false, true);
}

bool AreLocalScriptsAuthorized()
{
	if(!IsActive())
		return true;
	const uint32_t localHash = VrScripting::GetLoadedScriptManifestHash();
	if(localHash == 0u)
		return true;
	if(gClient && gClient->GetState() == NetClientSession::State::Connected)
		return gClient->ServerManifest().allowedScriptManifestHash == localHash;
	return false;
}

bool AreCheatsAllowed()
{
	if(!IsActive())
		return true;
	if(gClient && gClient->GetState() == NetClientSession::State::Connected)
		return gClient->ServerManifest().allowCheats;
	return (gRole == SessionRole::HostListenServer) ? gSelectedCheatsAllowed : false;
}

std::string GetObjectiveSummary()
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return {};
	const auto &m = gClient->ServerManifest();
	if(!IsObjectiveGameMode(m.mode))
		return {};
	return FormatObjectiveSummary(
		gClient->CurrentObjectiveState(), gClient->LocalPlayerId(), gClient->LocalTeamId());
}

std::string GetMatchSummary()
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return {};
	const auto &m = gClient->ServerManifest();
	if(IsPvpCombatMode(m.mode)){
		const auto &ms = gClient->CurrentMatchState();
		if(ms.phase == MatchPhase::WaitingForTeams){
			char buf[96];
			if(ms.waitReason == MatchWaitReason::NeedCrewMembers){
				std::snprintf(buf, sizeof(buf), "WAITING: NEED 2+ CRK & 2+ COP (CRK %u / COP %u)",
					unsigned(ms.team0Count), unsigned(ms.team1Count));
			}else if(ms.waitReason == MatchWaitReason::TeamsUnbalanced){
				std::snprintf(buf, sizeof(buf), "TEAMS UNBALANCED (%s %u - %s %u)",
					m.mode == GameModeId::CopsAndCrooks ? "CRK" : "RED", unsigned(ms.team0Count),
					m.mode == GameModeId::CopsAndCrooks ? "COP" : "BLU", unsigned(ms.team1Count));
			}else{
				std::snprintf(buf, sizeof(buf), "WAITING FOR PLAYERS (%u/%u)",
					unsigned(ms.connectedPlayers), unsigned(ms.minPlayersRequired));
			}
			return buf;
		}
	}
	if(IsObjectiveGameMode(m.mode))
		return GetObjectiveSummary();
	if(m.mode == GameModeId::WaveSurvival){
		const auto &ws = gClient->CurrentWaveState();
		if(ws.waveNumber == 0)
			return "WAVE SURVIVAL READY";
		char buf[96];
		if(ws.intermission && ws.teamWiped)
			std::snprintf(buf, sizeof(buf), "TEAM WIPED ON WAVE %u - RESTARTING", unsigned(ws.waveNumber));
		else if(ws.intermission)
			std::snprintf(buf, sizeof(buf), "WAVE %u CLEARED - NEXT WAVE SOON", unsigned(ws.waveNumber));
		else
			std::snprintf(buf, sizeof(buf), "WAVE %u %s | %u/%u LEFT | LIVES %u",
				unsigned(ws.waveNumber), WaveFactionName(ws.faction),
				unsigned(ws.remainingAlive), unsigned(ws.totalEnemies),
				unsigned(ws.teamLivesRemaining));
		return buf;
	}
	if(IsPvpCombatMode(m.mode)){
		const auto &ms = gClient->CurrentMatchState();
		char buf[96];
		const unsigned mm = ms.remainingSec / 60u;
		const unsigned ss = ms.remainingSec % 60u;
		if(ms.phase == MatchPhase::Countdown){
			std::snprintf(buf, sizeof(buf), "ROUND %u IN %us", unsigned(ms.roundNumber), unsigned(ms.remainingSec));
		}else if(ms.phase == MatchPhase::PostMatch){
			if(ms.winnerIdOrTeam == kInvalidPlayerId)
				std::snprintf(buf, sizeof(buf), "MATCH DRAW (%u PTS)", unsigned(ms.winnerScore));
			else if(ms.winnerIsTeam)
				std::snprintf(buf, sizeof(buf), "WINNER: %s TEAM (%u PTS)",
					ms.winnerIdOrTeam == 0u ? "RED" : "BLUE", unsigned(ms.winnerScore));
			else
				std::snprintf(buf, sizeof(buf), "WINNER: P%u (%u PTS)",
					unsigned(ms.winnerIdOrTeam), unsigned(ms.winnerScore));
		}else{
			std::snprintf(buf, sizeof(buf), "R%u | %u:%02u | FIRST TO %u%s",
				unsigned(ms.roundNumber), mm, ss, unsigned(ms.killLimit),
				IsStealthRadarMode(m.mode) ? " [STEALTH]" : "");
		}
		return buf;
	}
	if(m.mode == GameModeId::FreeRoamCoop){
		const std::string csum = FormatCoopActivitySummary(gClient->CurrentCoopActivityState());
		if(!csum.empty())
			return csum;
	}
	return {};
}

void ApplySmartDefaultsForMode(GameModeId mode)
{
	gSelectedMinPlayers = DefaultMinPlayersForMode(mode);
	gSelectedObjectiveTarget = DefaultObjectiveTargetForMode(mode);
	if(mode == GameModeId::StoryCoop){
		gSelectedArena = ArenaMapId::LibertyCity;
		gSelectedTraffic = TrafficDensityMode::Normal;
		gSelectedWanted = WantedPolicy::PerPlayer;
		gSelectedUnlockAllIslands = false;
		gSelectedMaxPlayers = std::clamp<uint8_t>(gSelectedMaxPlayers, 2u, kStoryCoopMaxPlayers);
	}else if(mode == GameModeId::FreeRoamCoop){
		gSelectedArena = ArenaMapId::LibertyCity;
		gSelectedTraffic = TrafficDensityMode::Normal;
		gSelectedWanted = WantedPolicy::PerPlayer;
	}else if(mode == GameModeId::WaveSurvival){
		if(gSelectedArena == ArenaMapId::LibertyCity)
			gSelectedArena = ArenaMapId::Chinatown;
		gSelectedTraffic = TrafficDensityMode::Off;
		gSelectedWanted = WantedPolicy::Disabled;
	}else if(mode == GameModeId::GtaRace){
		if(gSelectedArena == ArenaMapId::LibertyCity || IsCompactArena(gSelectedArena))
			gSelectedArena = ArenaMapId::Portland;
		gSelectedTraffic = TrafficDensityMode::Low;
		gSelectedWanted = WantedPolicy::Disabled;
	}else if(mode == GameModeId::CopsAndCrooks){
		if(gSelectedArena == ArenaMapId::LibertyCity || IsCompactArena(gSelectedArena))
			gSelectedArena = ArenaMapId::Portland;
		gSelectedTraffic = TrafficDensityMode::Normal;
		gSelectedWanted = WantedPolicy::Disabled;
	}else{
		// DM, TDM, Stash, CTF, Rat Race, Domination -> compact district action by default.
		if(!IsCompactArena(gSelectedArena))
			gSelectedArena = ArenaMapId::Chinatown;
		gSelectedTraffic = TrafficDensityMode::Off;
		gSelectedWanted = WantedPolicy::Disabled;
	}
}

void CycleSelectedMode(int direction)
{
	constexpr int n = static_cast<int>(sizeof(kSelectableModes) / sizeof(kSelectableModes[0]));
	int idx = 0;
	for(int i = 0; i < n; ++i){
		if(kSelectableModes[i] == gSelectedMode){ idx = i; break; }
	}
	idx = (idx + n + direction) % n;
	gSelectedMode = kSelectableModes[idx];
	ApplySmartDefaultsForMode(gSelectedMode);
}

void CycleSelectedArena(int direction)
{
	constexpr int n = static_cast<int>(sizeof(kSelectableArenas) / sizeof(kSelectableArenas[0]));
	int idx = 0;
	for(int i = 0; i < n; ++i){
		if(kSelectableArenas[i] == gSelectedArena){ idx = i; break; }
	}
	idx = (idx + n + direction) % n;
	gSelectedArena = kSelectableArenas[idx];
}

void CycleSelectedTraffic(int direction)
{
	const int cur = static_cast<int>(gSelectedTraffic);
	gSelectedTraffic = static_cast<TrafficDensityMode>((cur + 3 + direction) % 3);
}

void CycleSelectedWanted(int direction)
{
	const int cur = static_cast<int>(gSelectedWanted);
	gSelectedWanted = static_cast<WantedPolicy>((cur + 3 + direction) % 3);
}

void CycleSelectedMaxWantedStars(int direction)
{
	const int cur = std::clamp<int>(static_cast<int>(gSelectedMaxWantedStars), 1, 6) - 1;
	gSelectedMaxWantedStars = static_cast<uint8_t>(((cur + 6 + (direction % 6)) % 6) + 1);
}

void CycleSelectedCheatsAllowed(int /*direction*/)
{
	gSelectedCheatsAllowed = !gSelectedCheatsAllowed;
}

void CycleSelectedUnlockAllIslands(int /*direction*/)
{
	gSelectedUnlockAllIslands = !gSelectedUnlockAllIslands;
}

void CycleSelectedStealthRuleset(int /*direction*/)
{
	gSelectedStealthRuleset = !gSelectedStealthRuleset;
}

void CycleSelectedFriendlyFire(int /*direction*/)
{
	gSelectedFriendlyFire = !gSelectedFriendlyFire;
}

void CycleSelectedMinPlayers(int direction)
{
	const int cur = std::clamp<int>(static_cast<int>(gSelectedMinPlayers), 1, 16) - 1;
	gSelectedMinPlayers = static_cast<uint8_t>(((cur + 16 + (direction % 16)) % 16) + 1);
}

void CycleSelectedTargetRounds(int direction)
{
	const int cur = std::clamp<int>(static_cast<int>(gSelectedTargetRounds), 1, 20) - 1;
	gSelectedTargetRounds = static_cast<uint8_t>(((cur + 20 + (direction % 20)) % 20) + 1);
}

void CycleSelectedKillLimit(int direction)
{
	constexpr int kMin = 5, kMax = 50, kStep = 5;
	const int count = (kMax - kMin) / kStep + 1;
	int idx = (std::clamp<int>(static_cast<int>(gSelectedKillLimit), kMin, kMax) - kMin) / kStep;
	idx = (idx + count + (direction % count)) % count;
	gSelectedKillLimit = static_cast<uint16_t>(kMin + idx * kStep);
}

void CycleSelectedTimeLimitMin(int direction)
{
	const int cur = std::clamp<int>(static_cast<int>(gSelectedTimeLimitMin), 1, 20) - 1;
	gSelectedTimeLimitMin = static_cast<uint16_t>(((cur + 20 + (direction % 20)) % 20) + 1);
}

void CycleSelectedObjectiveTarget(int direction)
{
	int minV = 0, maxV = 0, step = 1;
	switch(gSelectedMode){
	case GameModeId::FenTy4_StashTheCash:   minV = 1000; maxV = 10000; step = 500; break;
	case GameModeId::FenTy5_CaptureTheFlag: minV = 1;    maxV = 10;    step = 1;   break;
	case GameModeId::FenTy6_RatRace:        minV = 30;   maxV = 180;   step = 15;  break;
	case GameModeId::FenTy7_Domination:     minV = 600;  maxV = 3600;  step = 300; break;
	case GameModeId::GtaRace:               minV = 1;    maxV = 5;     step = 1;   break;
	default: return;
	}
	const int count = (maxV - minV) / step + 1;
	const int curVal = (gSelectedObjectiveTarget >= minV && gSelectedObjectiveTarget <= maxV)
		? static_cast<int>(gSelectedObjectiveTarget)
		: static_cast<int>(DefaultObjectiveTargetForMode(gSelectedMode));
	int idx = (std::clamp(curVal, minV, maxV) - minV) / step;
	idx = (idx + count + (direction % count)) % count;
	gSelectedObjectiveTarget = static_cast<uint16_t>(minV + idx * step);
}

void CycleSelectedRaceVehicleClass(int direction)
{
	const int n = static_cast<int>(kRaceVehicleClassCount);
	const int cur = static_cast<int>(gSelectedRaceVehicleClass);
	gSelectedRaceVehicleClass = static_cast<RaceVehicleClass>((cur + n + (direction % n)) % n);
}

void CycleSelectedStrictEvenTeams(int /*direction*/)
{
	gSelectedRequireStrictEvenTeams = !gSelectedRequireStrictEvenTeams;
}

bool RequestSelectTeam(uint8_t teamOrAuto)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	return gClient->RequestTeamSelect(teamOrAuto);
}

bool HostForceStartMatch()
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator)
		return false;
	gHostCoordinator->ForceStartMatch(SessionClockMs());
	return true;
}

bool HostRestartMatch()
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator)
		return false;
	gHostCoordinator->RestartMatch(SessionClockMs());
	return true;
}

bool HostAutoBalanceTeams()
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator)
		return false;
	gHostCoordinator->AutoBalanceTeams(SessionClockMs());
	return true;
}

bool ResetLocalRaceVehicle()
{
	if(gRole == SessionRole::Offline){
		if(gSoloArcade.ActiveMode() == SoloArcadeMode::StreetRace)
			return ResetSoloRaceVehicle();
		return UnflipOrResetLocalVehicle();
	}
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	const auto &m = gClient->ServerManifest();
	if(m.mode != GameModeId::GtaRace)
		return false;
	if(gClient->CurrentMatchState().phase == MatchPhase::Countdown)
		return false;
	const uint32_t nowMs = SessionClockMs();
	if(gLastRaceManualResetMs != 0u && nowMs - gLastRaceManualResetMs < 2500u)
		return false;
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil || localPed->DyingOrDead())
		return false;
	gLastRaceManualResetMs = nowMs;
	gRaceFlippedSinceMs = 0u;
	const auto &os = gClient->CurrentObjectiveState();
	Vec3 resetPos{};
	float heading = localPed->m_fRotationCur;
	if(os.checkpointCount > 0u){
		uint8_t nextCp = (os.checkpointCount > 1u) ? 1u : 0u;
		uint8_t prevCp = 0u;
		for(const auto &rp : os.raceProgress){
			if(rp.playerId == gClient->LocalPlayerId()){
				nextCp = rp.nextCheckpoint % os.checkpointCount;
				prevCp = static_cast<uint8_t>((nextCp + os.checkpointCount - 1u) % os.checkpointCount);
				break;
			}
		}
		resetPos = os.checkpoints[prevCp];
		const Vec3 target = os.checkpoints[nextCp];
		const float dx = target.x - resetPos.x;
		const float dy = target.y - resetPos.y;
		if(dx * dx + dy * dy > 1.0f)
			heading = std::atan2(-dx, dy);
	}else{
		ComputeRaceGridStart(os, gClient->LocalPlayerId(), resetPos, heading);
	}
	const Vec3 roadPos = SnapVehicleToRoadLane(resetPos);
	DetachLocalPlayerFromVehicle(localPed);
	CleanupPreviousRoundCrewVehicle();
	const CVector dest(roadPos.x, roadPos.y, roadPos.z + 0.5f);
	CStreaming::LoadScene(dest);
	localPed->Teleport(dest);
	localPed->SetHeading(heading);
	if(CAutomobile *car = SpawnModeStarterVehicleNearby(localPed, ActiveSessionRaceVehicleModel(), true, &roadPos, &heading))
		gLastSpawnedCrewVehRef = CPools::GetVehicleRef(car);
	ShowModeHudBanner("RACE VEHICLE RESET!", 1800u, SOUND_CLOCK_TICK);
	return true;
}

bool StartCoopActivity(CoopActivityKind kind)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	if(gClient->ServerManifest().mode != GameModeId::FreeRoamCoop)
		return false;
	if(kind == CoopActivityKind::None)
		return StopCoopActivity();
	Vec3 pos{};
	if(CPlayerPed *lp = FindPlayerPed()){
		const CVector p = lp->GetPosition();
		pos = { p.x, p.y, p.z };
	}
	return gClient->SendCoopActivityAction(1u, kind, pos);
}

bool StopCoopActivity()
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	return gClient->SendCoopActivityAction(0u, CoopActivityKind::None, {});
}

bool CycleCoopActivity(int direction)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	if(gClient->ServerManifest().mode != GameModeId::FreeRoamCoop)
		return false;
	const auto &cs = gClient->CurrentCoopActivityState();
	const int cur = cs.active ? static_cast<int>(cs.kind) : 0;
	const int next = (cur + 6 + direction) % 6;
	return StartCoopActivity(static_cast<CoopActivityKind>(next));
}

namespace {

bool IsSoloArcadeBlockedByStory()
{
	if(gRole != SessionRole::Offline)
		return true;
	if(FrontEndMenuManager.m_bGameNotLoaded || CGame::playingIntro)
		return true;
	if(CTheScripts::IsPlayerOnAMission() || CCutsceneMgr::IsRunning())
		return true;
	if(FindPlayerPed() == nil)
		return true;
	return false;
}

void ClearSoloArcadeBlip()
{
	if(gSoloArcadeBlip != 0){
		CRadar::ClearBlip(gSoloArcadeBlip);
		gSoloArcadeBlip = 0;
	}
	gSoloArcadeBlipPos = {};
}

void CleanupSoloWaveEnemies(bool deleteLiving)
{
	if(CPedPool *pPool = CPools::GetPedPool()){
		for(int32 ref : gSoloWaveEnemyRefs){
			CPed *p = pPool->GetAt(ref);
			if(p == nil)
				continue;
			if(deleteLiving && !p->DyingOrDead()){
				if(p->bInVehicle && p->m_pMyVehicle != nil)
					p->m_pMyVehicle->RemovePassenger(p);
				CWorld::Remove(p);
				delete p;
			}else{
				p->CharCreatedBy = RANDOM_CHAR;
			}
		}
	}
	gSoloWaveEnemyRefs.clear();
}

void ReleaseSoloArcadeVehicle(bool destroyIfUnoccupied)
{
	if(gSoloArcadeVehRef >= 0){
		if(CVehiclePool *vPool = CPools::GetVehiclePool()){
			if(CVehicle *v = vPool->GetAt(gSoloArcadeVehRef)){
				CPlayerPed *lp = FindPlayerPed();
				const bool playerInside = (lp != nil && lp->bInVehicle && lp->m_pMyVehicle == v);
				if(destroyIfUnoccupied && !playerInside && v->pDriver == nil){
					CWorld::Remove(v);
					delete v;
				}else{
					v->VehicleCreatedBy = RANDOM_VEHICLE;
				}
			}
		}
	}
	gSoloArcadeVehRef = -1;
}

int32 SpawnSoloCombatantPed(uint16_t modelId, uint8_t weaponType, uint8_t health,
                            const Vec3 &hintPos, ArenaMapId arena, uint8_t slot,
                            CPlayerPed *targetPed)
{
	if(CPools::GetPedPool() == nil || CPools::GetPedPool()->GetNoOfFreeSpaces() <= 6)
		return -1;
	int32 modelIndex = (modelId != 0 && modelId != kClaudeModelId)
		? static_cast<int32>(modelId)
		: MI_GANG01;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(modelIndex);
	if(mi == nil){
		modelIndex = MI_GANG01;
		mi = CModelInfo::GetModelInfo(modelIndex);
	}
	if(mi == nil)
		return -1;
	if(!CStreaming::HasModelLoaded(modelIndex) || mi->GetRwObject() == nil){
		CStreaming::RequestModel(modelIndex, 0);
		return -1;
	}
	const eWeaponType wt = (weaponType >= static_cast<uint8_t>(WEAPONTYPE_COLT45) &&
	                        weaponType <= static_cast<uint8_t>(WEAPONTYPE_M16))
		? static_cast<eWeaponType>(weaponType)
		: WEAPONTYPE_COLT45;
	if(const CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(wt); wi != nil && wi->m_nModelId > 0){
		if(!CStreaming::HasModelLoaded(wi->m_nModelId)){
			CStreaming::RequestModel(wi->m_nModelId, 0);
			return -1;
		}
	}

	CVector spawnPos;
	if(arena == ArenaMapId::LibertyCity){
		spawnPos = SnapMarkerToStreet(hintPos, 0.85f);
	}else{
		const Vec3 safeStreet = ResolveStreetPointForWaveEnemy(arena, slot, hintPos);
		spawnPos = CVector(safeStreet.x, safeStreet.y, safeStreet.z);
	}
	spawnPos = ClampToSafeWorldSectorBounds({ spawnPos.x, spawnPos.y, spawnPos.z });

	CCivilianPed *ped = new CCivilianPed(PEDTYPE_GANG1, modelIndex);
	if(ped == nil)
		return -1;
	ped->SetPosition(spawnPos);
	ped->CharCreatedBy = MISSION_CHAR;
	ped->m_fHealth = std::clamp<float>(static_cast<float>(health), 60.0f, 250.0f);
	ped->bUsesCollision = true;
	ped->bAffectedByGravity = true;
	ped->GiveWeapon(wt, 9999);
	ped->SetCurrentWeapon(wt);
	CWorld::Add(ped);
	if(targetPed != nil && !targetPed->DyingOrDead()){
		ped->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, targetPed);
		ped->SetAttack(targetPed);
	}
	return CPools::GetPedRef(ped);
}

void SeedSoloCountedDeadPeds()
{
	gSoloCountedDeadPedRefs.clear();
	if(CPedPool *pPool = CPools::GetPedPool()){
		const int32 poolSz = pPool->GetSize();
		for(int32 i = 0; i < poolSz; ++i){
			CPed *p = pPool->GetSlot(i);
			if(p != nil && (p->DyingOrDead() || p->m_fHealth <= 0.0f))
				gSoloCountedDeadPedRefs.insert(CPools::GetPedRef(p));
		}
	}
}

void UpdateSoloArcadeBlip(const Vec3 &pos, uint8 color)
{
	const float dx = pos.x - gSoloArcadeBlipPos.x;
	const float dy = pos.y - gSoloArcadeBlipPos.y;
	if(gSoloArcadeBlip == 0 || (dx * dx + dy * dy) > 9.0f){
		ClearSoloArcadeBlip();
		gSoloArcadeBlip = CRadar::SetCoordBlip(
			BLIP_COORD, CVector(pos.x, pos.y, pos.z), color, BLIP_DISPLAY_BLIP_ONLY);
		gSoloArcadeBlipPos = pos;
	}
}

} // namespace

bool IsSoloArcadeActive()
{
	return gRole == SessionRole::Offline && gSoloArcade.IsActive();
}

bool StopSoloArcade()
{
	const bool wasActive = gSoloArcade.IsActive() || !gSoloWaveEnemyRefs.empty() || gSoloArcadeBlip != 0;
	CleanupSoloWaveEnemies(true);
	ReleaseSoloArcadeVehicle(false);
	ClearSoloArcadeBlip();
	gSoloCountedDeadPedRefs.clear();
	gSoloArcade.Stop();
	gSoloArcadeOwnerPed = nil;
	gSoloPlayerDeathRecorded = false;
	gSoloFireLitForPos = false;
	gSoloVigilanteSpawnedForPos = false;
	gSoloRaceFlippedSinceMs = 0u;
	if(wasActive){
		gSoloArcadeNotice = "SOLO ARCADE STOPPED";
		ShowModeHudBanner("SOLO ARCADE STOPPED", 1600u, SOUND_CLOCK_TICK);
	}
	return wasActive;
}

bool StartSoloWaveSurvival(ArenaMapId arena)
{
	if(IsSoloArcadeBlockedByStory()){
		gSoloArcadeNotice = "FINISH STORY MISSION FIRST";
		ShowModeHudBanner("SOLO ARCADE: FINISH MISSION FIRST", 2200u, SOUND_FRONTEND_FAIL);
		return false;
	}
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil)
		return false;

	CleanupSoloWaveEnemies(true);
	ReleaseSoloArcadeVehicle(false);
	ClearSoloArcadeBlip();
	gSoloCountedDeadPedRefs.clear();

	const uint32_t nowMs = SessionClockMs();
	if(!gSoloArcade.StartWaveSurvival(arena, nowMs, false)){
		gSoloArcadeNotice = gSoloArcade.LastNotice();
		return false;
	}
	gSoloArcadeOwnerPed = localPed;
	gSoloPlayerDeathRecorded = false;
	gSoloLastAiRefreshMs = 0u;
	gSoloLastHudRefreshMs = 0u;
	gSoloWaveSpawnSeq = 0u;

	if(arena != ArenaMapId::LibertyCity){
		const ArenaBounds b = GetArenaBounds(arena);
		const CVector lp = localPed->GetPosition();
		const float dx = lp.x - b.centerX;
		const float dy = lp.y - b.centerY;
		if(!b.ContainsXY(lp.x, lp.y, 12.0f) || (dx * dx + dy * dy) > 220.0f * 220.0f){
			DetachLocalPlayerFromVehicle(localPed);
			TeleportLocalPlayerToSafeStreet(arena, 0u, nullptr, nullptr);
		}
	}

	if(localPed->m_fHealth < 100.0f) localPed->m_fHealth = 100.0f;
	if(localPed->m_fArmour < 50.0f) localPed->m_fArmour = 50.0f;
	if(localPed->GetWeapon()->m_eWeaponType == WEAPONTYPE_UNARMED){
		GiveWeaponLoaded(localPed, WEAPONTYPE_COLT45, 160);
		GiveWeaponLoaded(localPed, WEAPONTYPE_UZI, 240);
		localPed->SetCurrentWeapon(WEAPONTYPE_UZI);
	}

	gSoloArcadeNotice = gSoloArcade.LastNotice();
	PushNetPager(gSoloArcadeNotice);
	ShowModeHudBanner(gSoloArcadeNotice.c_str(), 2600u, SOUND_PART_MISSION_COMPLETE);
	QuestPda::ForceCloseAll();
	return true;
}

bool StartSoloSideActivity(CoopActivityKind kind)
{
	if(kind == CoopActivityKind::None)
		return StopSoloArcade();
	if(IsSoloArcadeBlockedByStory()){
		gSoloArcadeNotice = "FINISH STORY MISSION FIRST";
		ShowModeHudBanner("SOLO ARCADE: FINISH MISSION FIRST", 2200u, SOUND_FRONTEND_FAIL);
		return false;
	}
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil)
		return false;

	CleanupSoloWaveEnemies(true);
	ReleaseSoloArcadeVehicle(false);
	ClearSoloArcadeBlip();
	gSoloFireLitForPos = false;
	gSoloVigilanteSpawnedForPos = false;

	const CVector lp = localPed->GetPosition();
	const Vec3 anchor{ lp.x, lp.y, lp.z };
	const uint32_t nowMs = SessionClockMs();
	if(!gSoloArcade.StartSideActivity(kind, anchor, nowMs, false)){
		gSoloArcadeNotice = gSoloArcade.LastNotice();
		return false;
	}
	gSoloArcadeOwnerPed = localPed;
	gSoloLastHudRefreshMs = 0u;
	gSoloLastRampageScanMs = 0u;
	SeedSoloCountedDeadPeds();

	// If player launches a vehicle side-activity on foot, spawn the matching classic GTA III
	// service vehicle right on the road and seat them so they can jump straight into action!
	if(!localPed->bInVehicle){
		int32 vehModel = -1;
		if(kind == CoopActivityKind::Vigilante)        vehModel = MI_POLICE;
		else if(kind == CoopActivityKind::Paramedic)   vehModel = MI_AMBULAN;
		else if(kind == CoopActivityKind::Firefighter) vehModel = MI_FIRETRUCK;
		else if(kind == CoopActivityKind::Taxi)        vehModel = MI_TAXI;
		if(vehModel > 0){
			if(CAutomobile *car = SpawnModeStarterVehicleNearby(localPed, vehModel, true))
				gSoloArcadeVehRef = CPools::GetVehicleRef(car);
		}
	}
	if(kind == CoopActivityKind::Rampage && localPed->GetWeapon()->m_eWeaponType == WEAPONTYPE_UNARMED){
		GiveWeaponLoaded(localPed, WEAPONTYPE_UZI, 300);
		GiveWeaponLoaded(localPed, WEAPONTYPE_SHOTGUN, 40);
		localPed->SetCurrentWeapon(WEAPONTYPE_UZI);
	}

	gSoloArcadeNotice = gSoloArcade.LastNotice();
	PushNetPager(gSoloArcadeNotice);
	ShowModeHudBanner(gSoloArcadeNotice.c_str(), 2600u, SOUND_CLOCK_TICK);
	QuestPda::ForceCloseAll();
	return true;
}

bool StartSoloStreetRace(ArenaMapId arena, RaceVehicleClass vehClass, uint8_t laps)
{
	if(IsSoloArcadeBlockedByStory()){
		gSoloArcadeNotice = "FINISH STORY MISSION FIRST";
		ShowModeHudBanner("SOLO ARCADE: FINISH MISSION FIRST", 2200u, SOUND_FRONTEND_FAIL);
		return false;
	}
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil)
		return false;

	CleanupSoloWaveEnemies(true);
	ReleaseSoloArcadeVehicle(true);
	ClearSoloArcadeBlip();
	gSoloCountedDeadPedRefs.clear();

	const uint32_t nowMs = SessionClockMs();
	if(!gSoloArcade.StartStreetRace(arena, vehClass, laps, nowMs, false)){
		gSoloArcadeNotice = gSoloArcade.LastNotice();
		return false;
	}
	gSoloArcadeOwnerPed = localPed;
	gSoloRaceFlippedSinceMs = 0u;
	gSoloLastManualRaceResetMs = 0u;
	gSoloLastHudRefreshMs = 0u;

	const auto &rs = gSoloArcade.Race();
	Vec3 startPos = (rs.checkpointCount > 0u) ? rs.checkpoints[0] : Vec3{ 892.0f, -426.0f, 15.0f };
	float heading = 0.0f;
	if(rs.checkpointCount > 1u){
		const float dx = rs.checkpoints[1].x - startPos.x;
		const float dy = rs.checkpoints[1].y - startPos.y;
		if(dx * dx + dy * dy > 1.0f)
			heading = std::atan2(-dx, dy);
	}
	const Vec3 roadPos = SnapVehicleToRoadLane(startPos);
	DetachLocalPlayerFromVehicle(localPed);
	const CVector dest(roadPos.x, roadPos.y, roadPos.z + 0.5f);
	CStreaming::LoadScene(dest);
	localPed->Teleport(dest);
	localPed->SetHeading(heading);
	if(CAutomobile *car = SpawnModeStarterVehicleNearby(localPed, RaceVehicleModelIndex(vehClass), true, &roadPos, &heading, 3.6f))
		gSoloArcadeVehRef = CPools::GetVehicleRef(car);

	gSoloArcadeNotice = gSoloArcade.LastNotice();
	PushNetPager(gSoloArcadeNotice);
	ShowModeHudBanner("SOLO STREET RACE - GO!", 2200u, SOUND_PART_MISSION_COMPLETE);
	QuestPda::ForceCloseAll();
	return true;
}

bool ResetSoloRaceVehicle()
{
	if(gRole != SessionRole::Offline || gSoloArcade.ActiveMode() != SoloArcadeMode::StreetRace)
		return false;
	const uint32_t nowMs = SessionClockMs();
	if(gSoloLastManualRaceResetMs != 0u && nowMs - gSoloLastManualRaceResetMs < 2000u)
		return false;
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil || localPed->DyingOrDead())
		return false;

	gSoloLastManualRaceResetMs = nowMs;
	gSoloRaceFlippedSinceMs = 0u;
	const auto &rs = gSoloArcade.Race();
	uint8_t lap = 0u, nextCp = 1u, totalCps = 1u, targetLaps = 1u;
	gSoloArcade.GetCurrentRaceProgress(lap, nextCp, totalCps, targetLaps);
	const uint8_t prevCp = (totalCps > 0u)
		? static_cast<uint8_t>((nextCp + totalCps - 1u) % totalCps)
		: 0u;
	Vec3 resetPos = (totalCps > 0u) ? rs.checkpoints[prevCp] : Vec3{ localPed->GetPosition().x, localPed->GetPosition().y, localPed->GetPosition().z };
	float heading = localPed->m_fRotationCur;
	if(totalCps > 1u){
		const Vec3 tgt = rs.checkpoints[nextCp % totalCps];
		const float dx = tgt.x - resetPos.x;
		const float dy = tgt.y - resetPos.y;
		if(dx * dx + dy * dy > 1.0f)
			heading = std::atan2(-dx, dy);
	}
	const Vec3 roadPos = SnapVehicleToRoadLane(resetPos);
	DetachLocalPlayerFromVehicle(localPed);
	ReleaseSoloArcadeVehicle(true);
	const CVector dest(roadPos.x, roadPos.y, roadPos.z + 0.5f);
	CStreaming::LoadScene(dest);
	localPed->Teleport(dest);
	localPed->SetHeading(heading);
	if(CAutomobile *car = SpawnModeStarterVehicleNearby(localPed, RaceVehicleModelIndex(gSoloArcade.Config().raceVehicleClass), true, &roadPos, &heading, 3.6f))
		gSoloArcadeVehRef = CPools::GetVehicleRef(car);
	ShowModeHudBanner("RACE VEHICLE RESET!", 1600u, SOUND_CLOCK_TICK);
	return true;
}

void CycleSoloWaveArena(int direction)
{
	constexpr int n = static_cast<int>(sizeof(kSelectableArenas) / sizeof(kSelectableArenas[0]));
	int idx = 0;
	for(int i = 0; i < n; ++i){
		if(kSelectableArenas[i] == gSoloArcade.Config().waveArena){ idx = i; break; }
	}
	idx = (idx + n + (direction % n)) % n;
	gSoloArcade.MutableConfig().waveArena = kSelectableArenas[idx];
}

void CycleSoloRaceArena(int direction)
{
	static constexpr ArenaMapId kSoloRaceCircuits[] = {
		ArenaMapId::Portland,
		ArenaMapId::Staunton,
		ArenaMapId::Shoreside,
		ArenaMapId::Chinatown,
		ArenaMapId::TheDocks,
		ArenaMapId::BellevillePark,
		ArenaMapId::FortStaunton,
		ArenaMapId::Torrington,
		ArenaMapId::IndustrialPark,
		ArenaMapId::FrancisAirport
	};
	constexpr int n = static_cast<int>(sizeof(kSoloRaceCircuits) / sizeof(kSoloRaceCircuits[0]));
	int idx = 0;
	for(int i = 0; i < n; ++i){
		if(kSoloRaceCircuits[i] == gSoloArcade.Config().raceArena){ idx = i; break; }
	}
	idx = (idx + n + (direction % n)) % n;
	gSoloArcade.MutableConfig().raceArena = kSoloRaceCircuits[idx];
}

void CycleSoloRaceVehicleClass(int direction)
{
	const int cur = static_cast<int>(gSoloArcade.Config().raceVehicleClass);
	const int next = (cur + 6 + (direction % 6)) % 6;
	gSoloArcade.MutableConfig().raceVehicleClass = static_cast<RaceVehicleClass>(next);
}

void CycleSoloRaceLaps(int direction)
{
	const int cur = static_cast<int>(gSoloArcade.Config().raceLaps);
	const int next = ((cur - 1 + 5 + (direction % 5)) % 5) + 1;
	gSoloArcade.MutableConfig().raceLaps = static_cast<uint8_t>(next);
}

bool IsSinglePlayerAllIslandsUnlocked()
{
	return gRole == SessionRole::Offline && gSpAllIslandsUnlocked;
}

bool SetSinglePlayerAllIslandsUnlocked(bool unlock)
{
	if(gRole != SessionRole::Offline || FindPlayerPed() == nil || FrontEndMenuManager.m_bGameNotLoaded)
		return false;
	if(unlock == gSpAllIslandsUnlocked)
		return true;

	if(unlock){
		if(!gSpSavedIslandStatsValid){
			gSpOrigIndustrialPassed = CStats::IndustrialPassed;
			gSpOrigCommercialPassed = CStats::CommercialPassed;
			gSpOrigSuburbanPassed = CStats::SuburbanPassed;
			gSpSavedIslandStatsValid = true;
		}
		gAllIslandsUnlockedApplied = false;
		ApplyUnlockAllIslandsIfNeeded(true);
		gSpAllIslandsUnlocked = true;
		gSpAllIslandsOwnerPed = FindPlayerPed();
		PushNetPager("ALL 3 ISLANDS UNLOCKED (SANDBOX)");
		ShowModeHudBanner("ALL 3 ISLANDS UNLOCKED!", 2400u, SOUND_PART_MISSION_COMPLETE);
	}else{
		if(CBuildingPool *bPool = CPools::GetBuildingPool()){
			for(int32 ref : gHiddenIslandBarrierBuildings){
				if(CBuilding *b = bPool->GetAt(ref)){
					b->bIsVisible = true;
					b->bUsesCollision = true;
				}
			}
			for(const auto &sw : gSpSwappedBridgeBuildings){
				if(sw.poolRef >= 0 && sw.origModelId >= 0){
					if(CBuilding *b = bPool->GetAt(sw.poolRef))
						b->ReplaceWithNewModel(sw.origModelId);
				}
			}
		}
		if(CObjectPool *oPool = CPools::GetObjectPool()){
			for(int32 ref : gHiddenIslandBarrierObjects){
				if(CObject *obj = oPool->GetAt(ref)){
					obj->bIsVisible = true;
					obj->bUsesCollision = true;
				}
			}
		}
		gHiddenIslandBarrierBuildings.clear();
		gHiddenIslandBarrierObjects.clear();
		gSpSwappedBridgeBuildings.clear();
		if(gSpSavedIslandStatsValid){
			CStats::IndustrialPassed = gSpOrigIndustrialPassed;
			CStats::CommercialPassed = gSpOrigCommercialPassed;
			CStats::SuburbanPassed = gSpOrigSuburbanPassed;
			gSpSavedIslandStatsValid = false;
		}
		gAllIslandsUnlockedApplied = false;
		gSpAllIslandsUnlocked = false;
		gSpAllIslandsOwnerPed = nil;
		PushNetPager("ISLAND BARRIERS RESTORED");
		ShowModeHudBanner("ISLAND BARRIERS RESTORED", 2000u, SOUND_CLOCK_TICK);
	}
	return true;
}

bool ToggleSinglePlayerAllIslandsUnlocked()
{
	return SetSinglePlayerAllIslandsUnlocked(!IsSinglePlayerAllIslandsUnlocked());
}

bool ToggleSinglePlayerHighStarEvasionDecay()
{
	WorldSession::singlePlayerHighStarEvasionDecay = !WorldSession::singlePlayerHighStarEvasionDecay;
	WritePrivateProfileStringA("VR", "SinglePlayerHighStarEvasionDecay",
		WorldSession::singlePlayerHighStarEvasionDecay ? "1" : "0", ".\\vr_settings.ini");
	ShowModeHudBanner(
		WorldSession::singlePlayerHighStarEvasionDecay
			? "2*-6* POLICE EVASION DECAY: ON"
			: "2*-6* POLICE EVASION DECAY: OFF",
		1800u, SOUND_CLOCK_TICK);
	return WorldSession::singlePlayerHighStarEvasionDecay;
}

bool ToggleSinglePlayerAutoUnflipCar()
{
	WorldSession::singlePlayerAutoUnflipCar = !WorldSession::singlePlayerAutoUnflipCar;
	WritePrivateProfileStringA("VR", "SinglePlayerAutoUnflipCar",
		WorldSession::singlePlayerAutoUnflipCar ? "1" : "0", ".\\vr_settings.ini");
	ShowModeHudBanner(
		WorldSession::singlePlayerAutoUnflipCar
			? "AUTO-UNFLIP OVERTURNED CAR: ON"
			: "AUTO-UNFLIP OVERTURNED CAR: OFF",
		1800u, SOUND_CLOCK_TICK);
	return WorldSession::singlePlayerAutoUnflipCar;
}

bool UnflipOrResetLocalVehicle()
{
	if(gRole != SessionRole::Offline)
		return false;
	const uint32_t nowMs = SessionClockMs();
	if(gSpLastManualUnflipMs != 0u && nowMs - gSpLastManualUnflipMs < 1200u)
		return false;
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed == nil || localPed->DyingOrDead() || FrontEndMenuManager.m_bGameNotLoaded)
		return false;

	CVehicle *veh = (localPed->bInVehicle && localPed->m_pMyVehicle != nil)
		? localPed->m_pMyVehicle
		: nil;
	if(veh == nil && CPools::GetVehiclePool() != nil){
		CVehiclePool *vPool = CPools::GetVehiclePool();
		const CVector lp = localPed->GetPosition();
		float bestD2 = 8.0f * 8.0f;
		for(int32 i = 0; i < vPool->GetSize(); ++i){
			CVehicle *cand = vPool->GetSlot(i);
			if(cand == nil || !cand->IsCar() || cand->GetStatus() == STATUS_WRECKED || cand->bRenderScorched)
				continue;
			const CVector cp = cand->GetPosition();
			const float dx = cp.x - lp.x;
			const float dy = cp.y - lp.y;
			const float d2 = dx * dx + dy * dy;
			if(d2 < bestD2){
				bestD2 = d2;
				veh = cand;
			}
		}
	}
	if(veh == nil || !veh->IsCar() || veh->GetStatus() == STATUS_WRECKED || veh->bRenderScorched)
		return false;

	gSpLastManualUnflipMs = nowMs;
	gSpCarFlippedSinceMs = 0u;
	const CVector vp = veh->GetPosition();
	const float heading = veh->GetForward().Heading();
	bool foundGround = false;
	const float gz = CWorld::FindGroundZFor3DCoord(vp.x, vp.y, vp.z + 3.0f, &foundGround);
	const float safeZ = foundGround ? (gz + 0.95f) : (vp.z + 1.0f);

	veh->SetOrientation(0.0f, 0.0f, heading);
	veh->SetPosition(ClampToSafeWorldSectorBounds({ vp.x, vp.y, safeZ }));
	veh->m_pCurGroundEntity = nil;
	veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	if(veh->m_pCarFire != nil){
		veh->m_pCarFire->Extinguish();
		veh->m_pCarFire = nil;
	}
	if(veh->m_fHealth < 350.0f)
		veh->m_fHealth = 350.0f;
	veh->GetMatrix().UpdateRW();
	veh->UpdateRwFrame();
	ShowModeHudBanner("VEHICLE UNFLIPPED!", 1800u, SOUND_CLOCK_TICK);
	return true;
}

bool IsComfortCurbDragRecoveryEnabled()
{
	return WorldSession::comfortCurbDragRecovery;
}

bool ToggleComfortCurbDragRecovery()
{
	WorldSession::comfortCurbDragRecovery = !WorldSession::comfortCurbDragRecovery;
	WritePrivateProfileStringA("VR", "ComfortCurbDragRecovery",
		WorldSession::comfortCurbDragRecovery ? "1" : "0", ".\\vr_settings.ini");
	ShowModeHudBanner(
		WorldSession::comfortCurbDragRecovery
			? "CURB EJECT / DRAG RECOVERY: HORIZON-LOCKED"
			: "CURB EJECT / DRAG RECOVERY: RAW / CLASSIC",
		2000u, SOUND_CLOCK_TICK);
	return WorldSession::comfortCurbDragRecovery;
}

bool HasLocalTacticalPing()
{
	return gRole == SessionRole::Offline && gSpPingActive;
}

bool ClearLocalTacticalPing()
{
	const bool had = gSpPingActive || gSpPingBlip != 0;
	if(gSpPingBlip != 0){
		CRadar::ClearBlip(gSpPingBlip);
		gSpPingBlip = 0;
	}
	gSpPingActive = false;
	gSpPingPos = {};
	gSpPingOwnerPed = nil;
	return had;
}

namespace {

void StepSinglePlayerTacticalPingAndMapMarkers(CPlayerPed *localPed)
{
	if(localPed == nil)
		return;
	const CVector lp = localPed->GetPosition();

	// 1. Offline 3D Tactical Waypoint Ping (golden beacon + auto-clear on arrival).
	if(gSpPingActive){
		if(gSpPingOwnerPed != nil && gSpPingOwnerPed != localPed){
			ClearLocalTacticalPing();
		}else{
			const float dx = gSpPingPos.x - lp.x;
			const float dy = gSpPingPos.y - lp.y;
			if(dx * dx + dy * dy <= 7.5f * 7.5f){
				ClearLocalTacticalPing();
				ShowModeHudBanner("3D WAYPOINT PING REACHED!", 1600u, SOUND_CLOCK_TICK);
			}else{
				CVector pg = SnapMarkerToStreet(gSpPingPos, 0.2f);
				CVector pgArrow(pg.x, pg.y, pg.z + 2.8f);
				C3dMarkers::PlaceMarkerSet(0x5D000001u, MARKERTYPE_CYLINDER, pg, 2.0f, 255, 225, 45, 215, 512, 0.22f, 0);
				C3dMarkers::PlaceMarker(0x5D000002u, MARKERTYPE_ARROW, pgArrow, 2.2f, 255, 225, 45, 240, 512, 0.26f, 0);
			}
		}
	}

	// 2. Custom LovePad Map Waypoint 3D World Beacon (cyan pillar + auto-clear on arrival).
	for(int i = 0; i < NUMRADARBLIPS; ++i){
		const sRadarTrace &tr = CRadar::ms_RadarTrace[i];
		if(!tr.m_bInUse || tr.m_eRadarSprite != RADAR_SPRITE_WAYPOINT)
			continue;
		const float wx = tr.m_vec2DPos.x;
		const float wy = tr.m_vec2DPos.y;
		const float dx = wx - lp.x;
		const float dy = wy - lp.y;
		const float d2 = dx * dx + dy * dy;
		if(d2 <= 10.0f * 10.0f){
#ifdef MENU_MAP
			if(CRadar::TargetMarkerId != -1)
				CRadar::ToggleTargetMarker(0.0f, 0.0f);
#endif
			ShowModeHudBanner("MAP WAYPOINT REACHED!", 1600u, SOUND_CLOCK_TICK);
			break;
		}
		if(d2 <= 420.0f * 420.0f){
			const float gz = CWorld::FindGroundZForCoord(wx, wy);
			const float wz = (gz > -20.0f && gz < 260.0f) ? gz : lp.z;
			CVector mp(wx, wy, wz + 0.25f);
			CVector mpArrow(wx, wy, wz + 3.8f);
			C3dMarkers::PlaceMarkerSet(0x5D000010u, MARKERTYPE_CYLINDER, mp, 2.8f, 40, 225, 255, 210, 768, 0.18f, 0);
			C3dMarkers::PlaceMarker(0x5D000011u, MARKERTYPE_ARROW, mpArrow, 2.6f, 40, 225, 255, 240, 512, 0.24f, 0);
		}
		break;
	}
}

void StepSinglePlayerVehicleAutoUnflip(CPlayerPed *localPed, uint32_t nowMs)
{
	if(!WorldSession::singlePlayerAutoUnflipCar || localPed == nil ||
	   gSoloArcade.ActiveMode() == SoloArcadeMode::StreetRace){
		gSpCarFlippedSinceMs = 0u;
		return;
	}
	if(localPed->bInVehicle && localPed->m_pMyVehicle != nil && localPed->m_pMyVehicle->IsCar()){
		CVehicle *v = localPed->m_pMyVehicle;
		const bool upsideDown = (v->GetUp().z < -0.35f) && (v->m_vecMoveSpeed.MagnitudeSqr() < 0.04f);
		if(upsideDown){
			if(gSpCarFlippedSinceMs == 0u)
				gSpCarFlippedSinceMs = nowMs;
			else if(nowMs - gSpCarFlippedSinceMs >= 3000u){
				gSpCarFlippedSinceMs = 0u;
				UnflipOrResetLocalVehicle();
			}
			return;
		}
	}
	gSpCarFlippedSinceMs = 0u;
}

} // namespace

bool HasQuickSnapshot()
{
	if(!gProbedQuickSnapshot){
		gProbedQuickSnapshot = true;
		const std::string path = GetQuickSnapshotSavePath();
		gHasQuickSnapshot = !path.empty() && VerifyTempSaveFile(path);
		if(gHasQuickSnapshot && gQuickSnapshotLabel.empty())
			gQuickSnapshotLabel = "READY";
	}
	return gHasQuickSnapshot;
}

std::string GetQuickSnapshotLabel()
{
	if(!HasQuickSnapshot())
		return "EMPTY";
	return gQuickSnapshotLabel.empty() ? "READY" : gQuickSnapshotLabel;
}

bool CanSaveQuickSnapshot()
{
	if(gRole != SessionRole::Offline)
		return false;
	CPlayerPed *lp = FindPlayerPed();
	if(lp == nil || lp->DyingOrDead() || FrontEndMenuManager.m_bGameNotLoaded || CGame::playingIntro)
		return false;
	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing())
		return false;
	if(CTheScripts::IsPlayerOnAMission() || gSoloArcade.IsActive())
		return false;
	return true;
}

bool SaveQuickSnapshot()
{
	if(!CanSaveQuickSnapshot()){
		ShowModeHudBanner("QUICK SNAPSHOT UNAVAILABLE RIGHT NOW", 2000u, SOUND_FRONTEND_FAIL);
		return false;
	}
	const std::string path = GetQuickSnapshotSavePath();
	if(path.empty() || path.size() >= sizeof(LoadFileName))
		return false;

	CFileMgr::SetDir("");
	const int file = CFileMgr::OpenFile(path.c_str(), "wb");
	if(file == 0){
		ShowModeHudBanner("QUICK SNAPSHOT WRITE FAILED", 2000u, SOUND_FRONTEND_FAIL);
		return false;
	}
	CGame::TidyUpMemory(true, false);
#ifdef MISSION_REPLAY
	const int8 prevQuickSave = IsQuickSave;
	IsQuickSave = SAVE_TYPE_QUICKSAVE;
#endif
	const bool ok = GenericSave(file);
#ifdef MISSION_REPLAY
	IsQuickSave = prevQuickSave;
#endif
	const bool closedOk = (CFileMgr::CloseFile(file) == 0);
	const bool valid = ok && closedOk && VerifyTempSaveFile(path);
	gProbedQuickSnapshot = true;
	if(!valid){
		std::remove(path.c_str());
		gHasQuickSnapshot = false;
		gQuickSnapshotLabel.clear();
		ShowModeHudBanner("QUICK SNAPSHOT FAILED", 2000u, SOUND_FRONTEND_FAIL);
		return false;
	}

	gHasQuickSnapshot = true;
	const CVector lp = FindPlayerPed()->GetPosition();
	const char *island = (lp.x >= 550.0f) ? "PORTLAND" : ((lp.x >= -500.0f) ? "STAUNTON" : "SHORESIDE");
	char lbl[48];
	std::snprintf(lbl, sizeof(lbl), "%s %02d:%02d",
	              island, static_cast<int>(CClock::GetHours()), static_cast<int>(CClock::GetMinutes()));
	gQuickSnapshotLabel = lbl;
	PushNetPager(std::string("QUICK SNAPSHOT SAVED (") + lbl + ")");
	ShowModeHudBanner("QUICK SNAPSHOT SAVED!", 2200u, SOUND_FRONTEND_MENU_SETTING_CHANGE);
	return true;
}

bool DeleteQuickSnapshot()
{
	const std::string path = GetQuickSnapshotSavePath();
	if(!path.empty())
		std::remove(path.c_str());
	gProbedQuickSnapshot = true;
	gHasQuickSnapshot = false;
	gQuickSnapshotLabel.clear();
	return true;
}

void StepSoloArcade(CPlayerPed *localPed, uint32_t nowMs)
{
	if(!gSoloArcade.IsActive())
		return;

	// Auto-stop and clean up cleanly if player starts a story mission, triggers a cutscene,
	// loads a save / starts new game (player pointer changed), or leaves offline mode.
	if(IsSoloArcadeBlockedByStory() || localPed == nil ||
	   (gSoloArcadeOwnerPed != nil && localPed != gSoloArcadeOwnerPed)){
		StopSoloArcade();
		return;
	}

	const CVector lp = localPed->GetPosition();
	const Vec3 playerPos{ lp.x, lp.y, lp.z };
	const bool playerAlive = !localPed->DyingOrDead() && localPed->m_fHealth > 0.0f &&
		CWorld::Players[CWorld::PlayerInFocus].m_WBState == WBSTATE_PLAYING;
	const bool inVeh = localPed->bInVehicle && localPed->m_pMyVehicle != nil;
	const uint8_t seat = inVeh ? (IsLocalPlayerPassenger() ? 1u : 0u) : 7u;

	switch(gSoloArcade.ActiveMode()){
	case SoloArcadeMode::WaveSurvival: {
		// 1. Track deaths/despawns & keep enemies aggressively hunting the player.
		CPedPool *pPool = CPools::GetPedPool();
		const bool refreshAi = (nowMs - gSoloLastAiRefreshMs >= 1100u);
		if(refreshAi)
			gSoloLastAiRefreshMs = nowMs;

		CPed *nearestEnemy = nil;
		float nearestD2 = 1e12f;
		for(auto it = gSoloWaveEnemyRefs.begin(); it != gSoloWaveEnemyRefs.end(); ){
			CPed *ep = (pPool != nil) ? pPool->GetAt(*it) : nil;
			if(ep == nil){
				gSoloArcade.RecordWaveEnemyDespawned();
				it = gSoloWaveEnemyRefs.erase(it);
				continue;
			}
			if(ep->DyingOrDead() || ep->m_fHealth <= 0.0f){
				uint32_t cash = 0u;
				bool cleared = false;
				if(gSoloArcade.RecordWaveEnemyKilled(nowMs, cash, cleared)){
					if(cash > 0u)
						CWorld::Players[0].m_nMoney += static_cast<int32>(cash);
					if(cleared){
						localPed->m_fHealth = 100.0f;
						localPed->m_fArmour = 100.0f;
						GiveWeaponLoaded(localPed, WEAPONTYPE_UZI, 180);
						GiveWeaponLoaded(localPed, WEAPONTYPE_SHOTGUN, 24);
						char msg[96];
						std::snprintf(msg, sizeof(msg), "WAVE %u CLEARED! RESUPPLIED (+$%u)",
						              unsigned(gSoloArcade.Wave().waveNumber), unsigned(cash));
						gSoloArcadeNotice = msg;
						PushNetPager(msg);
						ShowModeHudBanner(msg, 2800u, SOUND_PART_MISSION_COMPLETE);
					}
				}
				ep->CharCreatedBy = RANDOM_CHAR;
				it = gSoloWaveEnemyRefs.erase(it);
				continue;
			}
			const CVector epPos = ep->GetPosition();
			const float dx = epPos.x - lp.x;
			const float dy = epPos.y - lp.y;
			const float d2 = dx * dx + dy * dy;
			if(d2 > 240.0f * 240.0f){
				CWorld::Remove(ep);
				delete ep;
				gSoloArcade.RecordWaveEnemyDespawned();
				it = gSoloWaveEnemyRefs.erase(it);
				continue;
			}
			if(d2 < nearestD2){
				nearestD2 = d2;
				nearestEnemy = ep;
			}
			if(refreshAi && playerAlive){
				if(ep->m_objective != OBJECTIVE_KILL_CHAR_ON_FOOT || ep->m_pedInObjective != localPed){
					ep->SetObjective(OBJECTIVE_KILL_CHAR_ON_FOOT, localPed);
					ep->SetAttack(localPed);
				}
			}
			++it;
		}

		// Guide the player to the final stragglers when <= 3 enemies remain!
		if(nearestEnemy != nil && gSoloArcade.Wave().remainingAlive <= 3u && !gSoloArcade.Wave().intermission){
			const CVector np = nearestEnemy->GetPosition();
			UpdateSoloArcadeBlip({ np.x, np.y, np.z }, 0u);
			CVector arrowPos(np.x, np.y, np.z + 1.85f);
			C3dMarkers::PlaceMarker(0x5C000001u, MARKERTYPE_ARROW, arrowPos, 1.4f, 245, 55, 55, 230, 512, 0.25f, 0);
		}else{
			ClearSoloArcadeBlip();
		}

		// 2. Player death check.
		if(!playerAlive){
			if(!gSoloPlayerDeathRecorded){
				gSoloPlayerDeathRecorded = true;
				gSoloArcade.RecordWavePlayerDeath(nowMs);
				if(gSoloArcade.Wave().teamWiped){
					CleanupSoloWaveEnemies(true);
					char msg[88];
					std::snprintf(msg, sizeof(msg), "WAVE OVER! REACHED WAVE %u ($%u)",
					              unsigned(gSoloArcade.Wave().waveNumber), unsigned(gSoloArcade.TotalCashEarned()));
					gSoloArcadeNotice = msg;
					PushNetPager(msg);
					ShowModeHudBanner(msg, 3000u, SOUND_FRONTEND_FAIL);
				}
			}
		}else{
			gSoloPlayerDeathRecorded = false;
		}

		// 3. Step wave machine & spawn new wave combatants.
		std::vector<WaveEnemySpawnSpec> spawns;
		bool waveStarted = false, waveCleared = false;
		gSoloArcade.StepWave(nowMs, playerPos, playerAlive, LocalHostTier(), spawns, waveStarted, waveCleared);
		if(waveStarted){
			char msg[80];
			std::snprintf(msg, sizeof(msg), "SOLO WAVE %u: %s!",
			              unsigned(gSoloArcade.Wave().waveNumber), WaveFactionName(gSoloArcade.Wave().faction));
			gSoloArcadeNotice = msg;
			PushNetPager(msg);
			ShowModeHudBanner(msg, 2400u, SOUND_CLOCK_TICK);
		}
		for(const auto &sp : spawns){
			const int32 ref = SpawnSoloCombatantPed(
				sp.pedModelId, sp.weaponType, sp.health, sp.position,
				gSoloArcade.Config().waveArena, static_cast<uint8_t>((gSoloWaveSpawnSeq++) & 0xFFu), localPed);
			if(ref >= 0){
				gSoloWaveEnemyRefs.push_back(ref);
			}else{
				// Model still streaming or pool full: return slot so controller retries cleanly next tick.
				gSoloArcade.RecordWaveEnemyDespawned();
			}
		}
		break;
	}

	case SoloArcadeMode::SideActivity: {
		const CoopActivityState preState = gSoloArcade.Activity();
		uint32_t cash = 0u;
		gSoloArcade.StepSideActivity(nowMs, playerPos, playerAlive, inVeh, cash);
		if(cash > 0u)
			CWorld::Players[0].m_nMoney += static_cast<int32>(cash);

		if(!gSoloArcade.IsActive()){
			const bool soloWon = gSoloArcade.Activity().completed;
			CleanupSoloWaveEnemies(true);
			ClearSoloArcadeBlip();
			gSoloArcadeNotice = gSoloArcade.LastNotice();
			PushNetPager(gSoloArcadeNotice);
			ShowModeHudBanner(gSoloArcadeNotice.c_str(), 2800u,
			                  soloWon ? SOUND_PART_MISSION_COMPLETE : SOUND_FRONTEND_FAIL);
			return;
		}

		const CoopActivityState &cs = gSoloArcade.Activity();
		// Rampage / Vigilante local kill detection.
		if((cs.kind == CoopActivityKind::Rampage || cs.kind == CoopActivityKind::Vigilante) &&
		   nowMs - gSoloLastRampageScanMs >= 150u){
			gSoloLastRampageScanMs = nowMs;
			if(CPedPool *pPool = CPools::GetPedPool()){
				const int32 poolSz = pPool->GetSize();
				for(int32 i = 0; i < poolSz; ++i){
					CPed *p = pPool->GetSlot(i);
					if(p == nil || p == localPed) continue;
					if(!p->DyingOrDead() && p->m_fHealth > 0.0f) continue;
					const int32 ref = CPools::GetPedRef(p);
					if(!gSoloCountedDeadPedRefs.insert(ref).second) continue;
					const CVector pp = p->GetPosition();
					const float dx = pp.x - lp.x;
					const float dy = pp.y - lp.y;
					if(dx * dx + dy * dy > 130.0f * 130.0f) continue;
					uint32_t evCash = 0u;
					if(gSoloArcade.RecordSideActivityEvent(cs.kind, { pp.x, pp.y, pp.z }, nowMs, evCash)){
						if(evCash > 0u)
							CWorld::Players[0].m_nMoney += static_cast<int32>(evCash);
						if(!gSoloArcade.IsActive()){
							CleanupSoloWaveEnemies(true);
							ClearSoloArcadeBlip();
							gSoloArcadeNotice = gSoloArcade.LastNotice();
							PushNetPager(gSoloArcadeNotice);
							ShowModeHudBanner(gSoloArcadeNotice.c_str(), 2800u, SOUND_PART_MISSION_COMPLETE);
							return;
						}
						DMAudio.PlayFrontEndSound(SOUND_PART_MISSION_COMPLETE, 0);
					}
				}
			}
		}

		// Waypoint rendering, Vigilante criminal spawn, and Firefighter live fire.
		const CoopActivityState &cur = gSoloArcade.Activity();
		if(cur.kind != CoopActivityKind::Rampage){
			const Vec3 wp = cur.carryingTarget ? cur.dropoffPos : cur.targetPos;
			const uint8 blipCol =
				(cur.kind == CoopActivityKind::Vigilante) ? 0u :
				((cur.kind == CoopActivityKind::Paramedic) ? 1u :
				((cur.kind == CoopActivityKind::Firefighter) ? 3u : 4u));
			UpdateSoloArcadeBlip(wp, blipCol);
			CVector mPos = SnapMarkerToStreet(wp, 0.25f);
			CVector mArrow(mPos.x, mPos.y, mPos.z + 3.2f);
			uint8 rCol = 255u, gCol = 210u, bCol = 40u;
			if(cur.kind == CoopActivityKind::Vigilante){ rCol = 245u; gCol = 55u; bCol = 55u; }
			else if(cur.kind == CoopActivityKind::Paramedic){ rCol = 55u; gCol = 235u; bCol = 95u; }
			else if(cur.kind == CoopActivityKind::Firefighter){ rCol = 255u; gCol = 120u; bCol = 30u; }
			const uint32_t soloMarkerBase = 0x5C000000u |
				((static_cast<uint32_t>(cur.kind) & 0x0Fu) << 12u) |
				((static_cast<uint32_t>(cur.level) & 0xFFu) << 3u) |
				(cur.carryingTarget ? 2u : 0u);
			C3dMarkers::PlaceMarkerSet(soloMarkerBase, MARKERTYPE_CYLINDER, mPos,
				cur.carryingTarget ? 3.5f : 2.8f, rCol, gCol, bCol, 200, 512, 0.2f, 0);
			C3dMarkers::PlaceMarker(soloMarkerBase | 1u, MARKERTYPE_ARROW, mArrow,
				2.4f, rCol, gCol, bCol, 240, 512, 0.28f, 0);

			const float wdx = lp.x - mPos.x;
			const float wdy = lp.y - mPos.y;
			const float distSq = wdx * wdx + wdy * wdy;

			// Vigilante: spawn an armed street criminal at the waypoint once player is in range!
			if(cur.kind == CoopActivityKind::Vigilante){
				const float tdx = wp.x - gSoloVigilanteTargetPos.x;
				const float tdy = wp.y - gSoloVigilanteTargetPos.y;
				if(!gSoloVigilanteSpawnedForPos || (tdx * tdx + tdy * tdy) > 9.0f){
					CleanupSoloWaveEnemies(false);
					if(distSq <= 150.0f * 150.0f){
						const int32 ref = SpawnSoloCombatantPed(
							MI_GANG01, static_cast<uint8_t>(WEAPONTYPE_COLT45), 110u,
							wp, ArenaMapId::LibertyCity, 0u, localPed);
						if(ref >= 0){
							gSoloWaveEnemyRefs.push_back(ref);
							gSoloVigilanteSpawnedForPos = true;
							gSoloVigilanteTargetPos = wp;
						}
					}
				}
			}

			// Firefighter: ignite real fire at targetPos & detect water-cannon extinguishing!
			if(cur.kind == CoopActivityKind::Firefighter){
				const float fdx = wp.x - gSoloFirePos.x;
				const float fdy = wp.y - gSoloFirePos.y;
				if(!gSoloFireLitForPos || (fdx * fdx + fdy * fdy) > 9.0f){
					if(distSq <= 150.0f * 150.0f){
						gFireManager.StartFire(mPos, 1.8f, false);
						gSoloFireLitForPos = true;
						gSoloFirePos = wp;
						gSoloFireLitAtMs = nowMs;
					}
				}else if(nowMs - gSoloFireLitAtMs >= 700u && distSq <= 30.0f * 30.0f){
					bool anyFireBurning = false;
					for(int i = 0; i < NUM_FIRES; ++i){
						const CFire &f = gFireManager.m_aFires[i];
						if(!f.m_bIsOngoing) continue;
						const float bx = f.m_vecPos.x - mPos.x;
						const float by = f.m_vecPos.y - mPos.y;
						if(bx * bx + by * by <= 14.0f * 14.0f){
							anyFireBurning = true;
							break;
						}
					}
					const bool sprayingWater = inVeh &&
						localPed->m_pMyVehicle->GetModelIndex() == MI_FIRETRUCK &&
						distSq <= 26.0f * 26.0f &&
						CPad::GetPad(0)->GetCarGunFired();
					if(sprayingWater){
						for(int i = 0; i < NUM_FIRES; ++i){
							CFire &f = gFireManager.m_aFires[i];
							if(!f.m_bIsOngoing) continue;
							const float bx = f.m_vecPos.x - mPos.x;
							const float by = f.m_vecPos.y - mPos.y;
							if(bx * bx + by * by <= 14.0f * 14.0f)
								f.Extinguish();
						}
						uint32_t fCash = 0u;
						if(gSoloArcade.RecordSideActivityEvent(CoopActivityKind::Firefighter, wp, nowMs, fCash)){
							gSoloFireLitForPos = false;
							if(fCash > 0u)
								CWorld::Players[0].m_nMoney += static_cast<int32>(fCash);
							DMAudio.PlayFrontEndSound(SOUND_PART_MISSION_COMPLETE, 0);
							ShowModeHudBanner("FIRE EXTINGUISHED!", 1600u, SOUND_PART_MISSION_COMPLETE);
						}
					}else if(!anyFireBurning && nowMs - gSoloFireLitAtMs >= 3000u){
						// Re-ignite fire if it burned out naturally without being sprayed by a Firetruck!
						gFireManager.StartFire(mPos, 1.8f, false);
						gSoloFireLitAtMs = nowMs;
					}
				}
			}
		}else{
			ClearSoloArcadeBlip();
		}
		break;
	}

	case SoloArcadeMode::StreetRace: {
		uint32_t cash = 0u;
		bool cpHit = false, raceFinished = false;
		gSoloArcade.StepStreetRace(nowMs, playerPos, playerAlive, inVeh, seat, cash, cpHit, raceFinished);
		if(cash > 0u)
			CWorld::Players[0].m_nMoney += static_cast<int32>(cash);
		if(raceFinished){
			ClearSoloArcadeBlip();
			ReleaseSoloArcadeVehicle(false);
			gSoloArcadeNotice = gSoloArcade.LastNotice();
			PushNetPager(gSoloArcadeNotice);
			ShowModeHudBanner(gSoloArcadeNotice.c_str(), 3400u, SOUND_PART_MISSION_COMPLETE);
			return;
		}
		if(cpHit)
			DMAudio.PlayFrontEndSound(SOUND_PART_MISSION_COMPLETE, 0);

		// Render bright CYAN / RED finish checkpoints + subtle next checkpoint preview + radar blip!
		const auto &rs = gSoloArcade.Race();
		uint8_t curLap = 0u, curCp = 0u, totalCps = 0u, targetLaps = 1u;
		gSoloArcade.GetCurrentRaceProgress(curLap, curCp, totalCps, targetLaps);
		if(totalCps > 0u){
			const bool isFinalCp = (curLap + 1u >= targetLaps) && (curCp == 0u);
			const Vec3 cpWorld = rs.checkpoints[curCp % totalCps];
			UpdateSoloArcadeBlip(cpWorld, isFinalCp ? 0u : 5u);
			CVector cpNow = SnapMarkerToStreet(cpWorld);
			const uint32 curCpId = 0x5C100000u + (static_cast<uint32>(curCp) << 2) + (isFinalCp ? 1u : 0u);
			if(isFinalCp){
				C3dMarkers::PlaceMarkerSet(curCpId, MARKERTYPE_CYLINDER, cpNow, 10.0f, 245, 40, 40, 230, 512, 0.16f, 0);
			}else{
				C3dMarkers::PlaceMarkerSet(curCpId, MARKERTYPE_CYLINDER, cpNow, 10.0f, 35, 225, 255, 220, 768, 0.14f, 0);
			}
			if(totalCps > 1u && !isFinalCp){
				const uint8_t nextCp = static_cast<uint8_t>((curCp + 1u) % totalCps);
				const bool nextIsFinal = (curLap + 1u >= targetLaps) && (nextCp == 0u);
				CVector cpNext = SnapMarkerToStreet(rs.checkpoints[nextCp]);
				const uint32 nextCpId = 0x5C200000u + (static_cast<uint32>(nextCp) << 2) + (nextIsFinal ? 1u : 0u);
				C3dMarkers::PlaceMarkerSet(nextCpId, MARKERTYPE_CYLINDER, cpNext, 7.5f,
					nextIsFinal ? 245 : 35, nextIsFinal ? 45 : 195, nextIsFinal ? 45 : 235, 115, 1024, 0.08f, 0);
			}
		}

		// 3-second upside-down auto-recovery in Solo Street Race!
		if(inVeh && localPed->m_pMyVehicle != nil){
			CVehicle *rv = localPed->m_pMyVehicle;
			const bool upsideDown = (rv->GetUp().z < -0.35f) && (rv->m_vecMoveSpeed.MagnitudeSqr() < 0.04f);
			if(upsideDown){
				if(gSoloRaceFlippedSinceMs == 0u)
					gSoloRaceFlippedSinceMs = nowMs;
				else if(nowMs - gSoloRaceFlippedSinceMs >= 3000u)
					ResetSoloRaceVehicle();
			}else{
				gSoloRaceFlippedSinceMs = 0u;
			}
		}else{
			gSoloRaceFlippedSinceMs = 0u;
		}
		break;
	}

	case SoloArcadeMode::None:
	default:
		break;
	}

	// Refresh GTA III Classic/Immersive HUD help strip with live Solo Arcade status.
	if(nowMs - gSoloLastHudRefreshMs >= 1000u){
		gSoloLastHudRefreshMs = nowMs;
		const std::string sum = gSoloArcade.FormatSummary(nowMs);
		if(!sum.empty()){
			wchar wstrip[160]{};
			AsciiToUnicode(sum.c_str(), wstrip);
			CHud::SetHelpMessage(wstrip, true);
		}
	}
}

void CycleVoiceMode(int direction)
{
	const int cur = static_cast<int>(gSelectedVoice);
	gSelectedVoice = static_cast<VoiceChannelMode>((cur + 3 + direction) % 3);
}

void CycleVoiceInputMode(int /*direction*/)
{
	gSelectedVoiceInputMode = (gSelectedVoiceInputMode == VoiceInputMode::OpenMicVad)
		? VoiceInputMode::PushToTalk
		: VoiceInputMode::OpenMicVad;
}

void CycleMasterVoiceVolume(int direction)
{
	constexpr int kSteps[7] = { 0, 25, 50, 75, 100, 125, 150 };
	int idx = 4;
	for(int i = 0; i < 7; ++i){
		if(kSteps[i] == static_cast<int>(gMasterVoiceVolumePct)){ idx = i; break; }
	}
	idx = (idx + 7 + (direction % 7)) % 7;
	gMasterVoiceVolumePct = static_cast<uint8_t>(kSteps[idx]);
}

void CyclePeerVoiceVolume(uint8_t playerId, int direction)
{
	if(playerId == kInvalidPlayerId)
		return;
	auto &pref = gPeerVoicePrefs[playerId];
	// States: 0 = 100%, 1 = 150%, 2 = MUTED, 3 = 50%
	int state = pref.muted ? 2 : (pref.volumePct >= 140u ? 1 : (pref.volumePct <= 60u ? 3 : 0));
	state = (state + 4 + (direction % 4)) % 4;
	if(state == 2){
		pref.muted = true;
		pref.volumePct = 0u;
	}else{
		pref.muted = false;
		pref.volumePct = (state == 1) ? 150u : ((state == 3) ? 50u : 100u);
	}
}

void TogglePeerMuted(uint8_t playerId)
{
	if(playerId == kInvalidPlayerId)
		return;
	auto &pref = gPeerVoicePrefs[playerId];
	pref.muted = !pref.muted;
	if(!pref.muted && pref.volumePct == 0u)
		pref.volumePct = 100u;
}

void SetLocalPushToTalkHeld(bool held)
{
	gLocalPttHeld = held;
}

void CycleShowPlayerNameplates(int /*direction*/)
{
	gShowPlayerNameplates = !gShowPlayerNameplates;
}

void CycleShowMpHudStrip(int /*direction*/)
{
	gShowMpHudStrip = !gShowMpHudStrip;
}

bool IsShowMpHudStripEnabled()
{
	return gShowMpHudStrip;
}

bool FormatPersistentVrHudStrip(char *line1, size_t line1Cap, char *line2, size_t line2Cap)
{
	if(line1 != nullptr && line1Cap > 0u) line1[0] = '\0';
	if(line2 != nullptr && line2Cap > 0u) line2[0] = '\0';
	if(!gShowMpHudStrip || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;

	const uint32_t nowMs = SessionClockMs();
	const auto &m = gClient->ServerManifest();
	const auto &ms = gClient->CurrentMatchState();
	const auto &mv = gClient->CurrentMapVoteState();

	// Line 1: Mode / Match / Staging / Vote / Mission / Objective
	if(line1 != nullptr && line1Cap > 0u){
		if(ms.phase == MatchPhase::PostMatch && mv.active && mv.optionCount > 0u){
			std::snprintf(line1, line1Cap, "VOTE NEXT MAP IN CREW! (%us)", unsigned(ms.remainingSec));
		}else if(ms.phase == MatchPhase::WaitingForTeams){
			const char *reason = (ms.waitReason == MatchWaitReason::TeamsUnbalanced)
				? "BALANCE TEAMS"
				: (gRole == SessionRole::HostListenServer ? "HOST: FORCE START" : "NEED PLAYERS");
			std::snprintf(line1, line1Cap, "STAGING LOBBY %u/%u | %s",
				unsigned(ms.connectedPlayers), unsigned(ms.minPlayersRequired), reason);
		}else if(m.mode == GameModeId::StoryCoop){
			const auto &cs = gClient->CurrentStoryCoopMissionState();
			const char *mTitle = (cs.phase == CoopMissionPhase::MissionActive && !cs.missionTitle.empty())
				? cs.missionTitle.c_str() : "FREE ROAM";
			std::snprintf(line1, line1Cap, "CO-OP | %s | %u LIVES",
				mTitle, unsigned(cs.sharedLivesRemaining));
		}else if(IsPvpCombatMode(m.mode) || m.mode == GameModeId::WaveSurvival){
			const std::string summary = GetMatchSummary();
			if(ms.phase == MatchPhase::Active && ms.remainingSec > 0u){
				std::snprintf(line1, line1Cap, "%s | %u:%02u",
					summary.c_str(), unsigned(ms.remainingSec / 60u), unsigned(ms.remainingSec % 60u));
			}else{
				std::snprintf(line1, line1Cap, "%s", summary.c_str());
			}
		}else if(gClient->CurrentCoopActivityState().active){
			const auto &ca = gClient->CurrentCoopActivityState();
			std::snprintf(line1, line1Cap, "%s LVL %u | %u/%u",
				CoopActivityName(ca.kind), unsigned(ca.level),
				unsigned(ca.progress), unsigned(ca.target));
		}else{
			std::snprintf(line1, line1Cap, "FREE ROAM | %zu/%u | ROOM %s",
				gClient->LastScoreboard().size(), unsigned(m.maxPlayers),
				gClient->ServerRoomCode().c_str());
		}
	}

	// Line 2: Local stats / Spectator / Voice speaking status
	if(line2 != nullptr && line2Cap > 0u){
		std::string voiceTag;
		if(gLocalMicSpeakingUntilMs != 0u && nowMs <= gLocalMicSpeakingUntilMs){
			voiceTag = "MIC LIVE";
		}else{
			for(uint8_t pid = 0; pid < kMaxVoiceSpeakerSlots; ++pid){
				const auto &slot = gVoiceSlots[pid];
				const uint32_t lastMs = slot.lastVoiceActiveMs.load(std::memory_order_relaxed);
				if(!slot.muted.load(std::memory_order_relaxed) && lastMs != 0u && nowMs <= lastMs + 380u){
					voiceTag = "TALK: " + ResolveCrewMemberDisplayName(pid);
					break;
				}
			}
		}
		if(gCompSpectateCamActive && gCompSpectateTargetPid != kInvalidPlayerId){
			std::snprintf(line2, line2Cap, "SPEC: %s (L/R SWITCH)%s%s",
				ResolveCrewMemberDisplayName(gCompSpectateTargetPid).c_str(),
				voiceTag.empty() ? "" : " | ", voiceTag.c_str());
		}else{
			uint16_t myK = 0, myD = 0;
			uint32_t myS = 0;
			for(const auto &sc : gClient->LastScoreboard()){
				if(sc.playerId == gClient->LocalPlayerId()){
					myK = sc.kills; myD = sc.deaths; myS = sc.score;
					break;
				}
			}
			if(IsPvpCombatMode(m.mode) || m.mode == GameModeId::WaveSurvival){
				std::snprintf(line2, line2Cap, "K:%u D:%u PTS:%u%s%s",
					unsigned(myK), unsigned(myD), unsigned(myS),
					voiceTag.empty() ? "" : " | ", voiceTag.c_str());
			}else{
				std::snprintf(line2, line2Cap, "ROOM %s%s%s",
					gClient->ServerRoomCode().c_str(),
					voiceTag.empty() ? "" : " | ", voiceTag.c_str());
			}
		}
	}
	return true;
}

bool CastPostMatchMapVote(uint8_t optionIndex)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	const auto &mv = gClient->CurrentMapVoteState();
	if(!mv.active || optionIndex >= mv.optionCount)
		return false;
	if(gClient->SendMapVote(optionIndex)){
		gLocalVotedMapOption = optionIndex;
		return true;
	}
	return false;
}

void CycleLocalAvatarModel(int direction)
{
	const uint16_t nextId = PlayerAvatarModel::CycleCosmeticAvatar(direction);
	if(gClient && gClient->GetState() == NetClientSession::State::Connected &&
	   !IsRoleLockedAvatarMode(gClient->ServerManifest().mode)){
		gClient->SendPlayerAvatarSync(nextId);
		gLastSentAvatarId = nextId;
	}
}

bool SetLocalAvatarModel(uint16_t avatarId)
{
	if(!PlayerAvatarModel::SetCosmeticAvatarId(avatarId))
		return false;
	const uint16_t curId = PlayerAvatarModel::GetCosmeticAvatarId();
	if(gClient && gClient->GetState() == NetClientSession::State::Connected &&
	   !IsRoleLockedAvatarMode(gClient->ServerManifest().mode)){
		gClient->SendPlayerAvatarSync(curId);
		gLastSentAvatarId = curId;
	}
	return true;
}

uint16_t GetLocalAvatarModelId()
{
	return PlayerAvatarModel::GetCosmeticAvatarId();
}

const char *GetLocalAvatarModelName()
{
	return PlayerAvatarModel::GetActiveDisplayName();
}

GameModeId SelectedMode() { return gSelectedMode; }
ArenaMapId SelectedArena() { return gSelectedArena; }
TrafficDensityMode SelectedTraffic() { return gSelectedTraffic; }
WantedPolicy SelectedWanted() { return gSelectedWanted; }
uint8_t SelectedMaxWantedStars() { return gSelectedMaxWantedStars; }
bool SelectedCheatsAllowed() { return gSelectedCheatsAllowed; }
bool SelectedUnlockAllIslands() { return gSelectedUnlockAllIslands; }
bool SelectedStealthRuleset() { return gSelectedStealthRuleset; }
bool SelectedFriendlyFire() { return gSelectedFriendlyFire; }
uint8_t SelectedMinPlayers() { return gSelectedMinPlayers; }
uint8_t SelectedTargetRounds() { return gSelectedTargetRounds; }
uint16_t SelectedKillLimit() { return gSelectedKillLimit; }
uint16_t SelectedTimeLimitMin() { return gSelectedTimeLimitMin; }
uint16_t SelectedObjectiveTarget() { return gSelectedObjectiveTarget; }
RaceVehicleClass SelectedRaceVehicleClass() { return gSelectedRaceVehicleClass; }
bool SelectedRequireStrictEvenTeams() { return gSelectedRequireStrictEvenTeams; }
VoiceChannelMode SelectedVoiceMode() { return gSelectedVoice; }

std::string GetFavoritesFilePath()
{
	const char *root = platform::storageRoot();
	std::string path = (root != nullptr && root[0] != '\0')
		? (std::string(root) + "/lcvr_mp_favorites.ini")
		: std::string("lcvr_mp_favorites.ini");
	for(char &c : path){
		if(c == '\\') c = '/';
	}
	return path;
}

void EnsureFavoritesLoaded()
{
	if(gFavoritesLoaded)
		return;
	gFavoritesLoaded = true;
	LoadFavoriteServersFromFile(GetFavoritesFilePath(), gFavoriteServers);
}

std::string GetMpConfigFilePath()
{
	const char *root = platform::storageRoot();
	std::string path = (root != nullptr && root[0] != '\0')
		? (std::string(root) + "/lcvr_mp_config.ini")
		: std::string("lcvr_mp_config.ini");
	for(char &c : path){
		if(c == '\\') c = '/';
	}
	return path;
}

void EnsureMpConfigLoaded()
{
	if(gMpConfigLoaded)
		return;
	gMpConfigLoaded = true;
	SavedMultiplayerConfig cfg{};
	if(!LoadMultiplayerConfigFromFile(GetMpConfigFilePath(), cfg))
		return;
	gSelectedMode = cfg.mode;
	gSelectedArena = cfg.arena;
	gSelectedMaxPlayers = cfg.maxPlayers;
	gSelectedCoopDifficulty = cfg.coopDifficulty;
	gSelectedCoopSharedLives = cfg.coopSharedLives;
	gSavedCoopSavePathPref = cfg.coopSavePath;
	gSelectedTraffic = cfg.traffic;
	gSelectedWanted = cfg.wanted;
	gSelectedMaxWantedStars = cfg.maxWantedStars;
	gSelectedCheatsAllowed = cfg.cheatsAllowed;
	gSelectedUnlockAllIslands = cfg.unlockAllIslands;
	gSelectedFriendlyFire = cfg.friendlyFire;
	gSelectedStealthRuleset = cfg.stealthRuleset;
	gSelectedMinPlayers = cfg.minPlayers;
	gSelectedTargetRounds = cfg.targetRounds;
	gSelectedKillLimit = cfg.killLimit;
	gSelectedTimeLimitMin = cfg.timeLimitMin;
	gSelectedObjectiveTarget = cfg.objectiveTarget;
	gSelectedRaceVehicleClass = cfg.raceVehicleClass;
	gSelectedRequireStrictEvenTeams = cfg.strictEvenTeams;
	gSelectedInviteOnly = cfg.inviteOnly;
	gLobbyPassword = cfg.lobbyPassword;
	gSelectedVoice = cfg.voiceMode;
	gSelectedVoiceInputMode = cfg.voiceInputMode;
	gMasterVoiceVolumePct = cfg.masterVoiceVolumePct;
	gShowPlayerNameplates = cfg.showPlayerNameplates;
	if(!cfg.directHostIp.empty()) gDirectHostIp = cfg.directHostIp;
	if(cfg.directPort != 0u) gDirectPort = cfg.directPort;
	if(!cfg.playerName.empty()) gLocalPlayerName = cfg.playerName.substr(0, 23);
	gBrokerIp = cfg.brokerIp;
	if(cfg.brokerPort != 0u) gBrokerPort = cfg.brokerPort;
}

void SaveMpConfigNow()
{
	EnsureMpConfigLoaded();
	SavedMultiplayerConfig cfg{};
	cfg.mode = gSelectedMode;
	cfg.arena = gSelectedArena;
	cfg.maxPlayers = gSelectedMaxPlayers;
	cfg.coopDifficulty = gSelectedCoopDifficulty;
	cfg.coopSharedLives = gSelectedCoopSharedLives;
	if(gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size())
		cfg.coopSavePath = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx].savePath;
	else
		cfg.coopSavePath = gSavedCoopSavePathPref;
	gSavedCoopSavePathPref = cfg.coopSavePath;
	cfg.traffic = gSelectedTraffic;
	cfg.wanted = gSelectedWanted;
	cfg.maxWantedStars = gSelectedMaxWantedStars;
	cfg.cheatsAllowed = gSelectedCheatsAllowed;
	cfg.unlockAllIslands = gSelectedUnlockAllIslands;
	cfg.friendlyFire = gSelectedFriendlyFire;
	cfg.stealthRuleset = gSelectedStealthRuleset;
	cfg.minPlayers = gSelectedMinPlayers;
	cfg.targetRounds = gSelectedTargetRounds;
	cfg.killLimit = gSelectedKillLimit;
	cfg.timeLimitMin = gSelectedTimeLimitMin;
	cfg.objectiveTarget = gSelectedObjectiveTarget;
	cfg.raceVehicleClass = gSelectedRaceVehicleClass;
	cfg.strictEvenTeams = gSelectedRequireStrictEvenTeams;
	cfg.inviteOnly = gSelectedInviteOnly;
	cfg.lobbyPassword = gLobbyPassword;
	cfg.voiceMode = gSelectedVoice;
	cfg.voiceInputMode = gSelectedVoiceInputMode;
	cfg.masterVoiceVolumePct = gMasterVoiceVolumePct;
	cfg.showPlayerNameplates = gShowPlayerNameplates;
	cfg.directHostIp = gDirectHostIp;
	cfg.directPort = gDirectPort;
	cfg.playerName = gLocalPlayerName;
	cfg.brokerIp = gBrokerIp;
	cfg.brokerPort = gBrokerPort;
	SaveMultiplayerConfigToFile(GetMpConfigFilePath(), cfg);
}

constexpr const char *kVrPasswordPresets[5] = { "", "1234", "2001", "3333", "8BALL" };

std::string CyclePasswordPresetValue(const std::string &current, int direction)
{
	int idx = 0;
	for(int i = 0; i < 5; ++i){
		if(current == kVrPasswordPresets[i]){
			idx = i;
			break;
		}
	}
	idx = (idx + 5 + (direction >= 0 ? 1 : -1)) % 5;
	return kVrPasswordPresets[idx];
}

void SetDirectConnectTarget(const std::string &hostIp, uint16_t port)
{
	EnsureMpConfigLoaded();
	if(!hostIp.empty()) gDirectHostIp = hostIp;
	if(port != 0) gDirectPort = port;
	SaveMpConfigNow();
}

void SetLobbyPassword(const std::string &password)
{
	EnsureMpConfigLoaded();
	gLobbyPassword = password.substr(0, 32);
	if(gRole == SessionRole::HostListenServer && gHostCoordinator)
		HostApplyLiveHotReload();
	else
		SaveMpConfigNow();
}

void SetJoinPassword(const std::string &password)
{
	EnsureMpConfigLoaded();
	gJoinPassword = password.substr(0, 32);
}

void CycleSelectedInviteOnly(int /*direction*/)
{
	gSelectedInviteOnly = !gSelectedInviteOnly;
}

void CycleLobbyPasswordPreset(int direction)
{
	gLobbyPassword = CyclePasswordPresetValue(gLobbyPassword, direction);
}

void CycleJoinPasswordPreset(int direction)
{
	gJoinPassword = CyclePasswordPresetValue(gJoinPassword, direction);
}

bool SaveCurrentTargetAsFavorite(const std::string &customName)
{
	EnsureMpConfigLoaded();
	EnsureFavoritesLoaded();
	if(gDirectHostIp.empty() && gTargetJoinRoomCode.empty())
		return false;
	SavedFavoriteServer fav{};
	fav.hostIp = gDirectHostIp;
	fav.port = gDirectPort ? gDirectPort : kDefaultGamePort;
	fav.brokerIp = gBrokerIp;
	fav.brokerPort = gBrokerPort ? gBrokerPort : kDefaultBrokerPort;
	fav.roomCode = gTargetJoinRoomCode;
	fav.password = gJoinPassword;
	if(gClient && gClient->GetState() == NetClientSession::State::Connected)
		fav.serverKeyFingerprint = gClient->ConnectedServerKeyFingerprint();
	fav.name = !customName.empty()
		? customName
		: (!fav.roomCode.empty() ? ("ROOM " + fav.roomCode) : (fav.hostIp + ":" + std::to_string(fav.port)));
	UpsertFavoriteServer(gFavoriteServers, fav);
	return SaveFavoriteServersToFile(GetFavoritesFilePath(), gFavoriteServers);
}

bool RemoveFavoriteServer(size_t index)
{
	EnsureMpConfigLoaded();
	EnsureFavoritesLoaded();
	if(index >= gFavoriteServers.size())
		return false;
	gFavoriteServers.erase(gFavoriteServers.begin() + static_cast<ptrdiff_t>(index));
	return SaveFavoriteServersToFile(GetFavoritesFilePath(), gFavoriteServers);
}

void SetBrokerEndpoint(const std::string &brokerIp, uint16_t brokerPort)
{
	EnsureMpConfigLoaded();
	gBrokerIp = brokerIp;
	if(brokerPort != 0) gBrokerPort = brokerPort;
	SaveMpConfigNow();
}

void TriggerWanDirectoryRefresh()
{
	EnsureMpConfigLoaded();
	if(gBrokerIp.empty())
		return;
	const uint16_t bp = gBrokerPort ? gBrokerPort : kDefaultBrokerPort;
	if(!gBrokerClient.IsRunning())
		gBrokerClient.Start(0);
	gBrokerClient.SendPublicRoomListRequest(gBrokerIp, bp);
}

void SetTargetJoinRoomCode(const std::string &roomCode)
{
	gTargetJoinRoomCode = NormalizeRoomCode(roomCode);
}

void SetLocalPlayerName(const std::string &name)
{
	EnsureMpConfigLoaded();
	gLocalPlayerName = name.empty() ? "ClientVR" : name.substr(0, 23);
	SaveMpConfigNow();
}

void SetLocalSimulatedRigPose(const FlatSimulatedRigPose *overridePose)
{
	if(overridePose != nullptr && overridePose->active)
		gLocalSimulatedRig = *overridePose;
	else
		gLocalSimulatedRig = FlatSimulatedRigPose{};
}

bool SendTacticalPingAt(float x, float y, float z, uint8_t pingKind)
{
	if(!IsActive()){
		CPlayerPed *p = FindPlayerPed();
		if(p == nil || FrontEndMenuManager.m_bGameNotLoaded)
			return false;
		if(gSpPingBlip != 0)
			CRadar::ClearBlip(gSpPingBlip);
		gSpPingPos = { x, y, z };
		gSpPingBlip = CRadar::SetCoordBlip(
			BLIP_COORD, CVector(x, y, z), 4, BLIP_DISPLAY_BLIP_ONLY);
		gSpPingActive = true;
		gSpPingOwnerPed = p;
		const CVector lp = p->GetPosition();
		const int distM = static_cast<int>(std::round(std::hypot(x - lp.x, y - lp.y)));
		char msg[72];
		std::snprintf(msg, sizeof(msg), "3D WAYPOINT PING PLACED (%dm)", distM);
		PushNetPager(msg);
		ShowModeHudBanner(msg, 1800u, SOUND_CLOCK_TICK);
		return true;
	}
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	return gClient->SendPing3d({ x, y, z }, pingKind);
}

bool SendTacticalPingAtAimOrPos()
{
	CPlayerPed *p = FindPlayerPed();
	if(p == nil) return false;
	if(!IsActive()){
		CVector origin = TheCamera.GetPosition();
		CVector fwd = TheCamera.GetForward();
		if(fwd.MagnitudeSqr() < 1e-4f){
			origin = p->GetPosition() + CVector(0.0f, 0.0f, 1.5f);
			fwd = p->GetForward();
		}else{
			fwd.Normalise();
		}
		const CVector target = origin + fwd * 160.0f;
		CColPoint hitCol{};
		CEntity *hitEnt = nil;
		CVector pingWorld = p->GetPosition() + fwd * 16.0f;
		if(CWorld::ProcessLineOfSight(origin, target, hitCol, hitEnt,
				true, true, true, true, false, false, false)){
			pingWorld = hitCol.point;
		}
		return SendTacticalPingAt(pingWorld.x, pingWorld.y, pingWorld.z, 0u);
	}
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	const CVector pos = p->GetPosition();
	const CVector fwd = TheCamera.GetForward();
	const Vec3 pingPos{ pos.x + fwd.x * 12.0f, pos.y + fwd.y * 12.0f, pos.z + 1.2f };
	if(gClient->SendPing3d(pingPos, 0)){
		PushNetPager("TACTICAL 3D PING SENT");
		return true;
	}
	return false;
}

bool OnExteriorDoorGrabTriggered(CVehicle *vehicle, bool grabbedRightSide, bool grabbedRear)
{
	if(vehicle == nil)
		return false;

	// Singleplayer VR / Flatscreen Multi-Door Passenger Riding & NPC Ride-Along:
	if(!IsActive()){
		if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
		   FrontEndMenuManager.m_bGameNotLoaded || CGame::playingIntro)
			return false;
		const int32 vehRef = CPools::GetVehicleRef(vehicle);
		if(vehRef < 0)
			return false;
		if(IsLocalPlayerPassenger() && vehRef == gSpPassengerVehRef){
			RequestLeavePassengerSeat();
			return true;
		}
		const uint8_t maxSeats = MaxTotalSeatsForVehicle(vehicle);
		const bool allowRear = VehicleSupportsRearPassengerSeats(vehicle);
		const bool hasNpcDriver = (vehicle->pDriver != nil && !vehicle->pDriver->IsPlayer());
		uint8_t spSeat = 7u;
		if(!ResolveSinglePlayerPassengerSeat(
				vehicle->IsCar(),
				vehicle->GetStatus() == STATUS_WRECKED || vehicle->bRenderScorched || vehicle->m_fHealth <= 0.0f,
				grabbedRightSide, grabbedRear,
				CTheScripts::IsPlayerOnAMission(),
				vehicle->VehicleCreatedBy == MISSION_VEHICLE,
				hasNpcDriver, maxSeats, allowRear, spSeat)){
			return false;
		}
		if(CPlayerPed *lp = FindPlayerPed(); lp != nil && lp->EnteringCar()){
			lp->QuitEnteringCar();
			lp->ClearObjective();
		}
		gSpPassengerVehRef = vehRef;
		gSpPassengerSeat = spSeat;
		gSpPassengerDoorVehRef = vehRef;
		OpenVehicleDoorForSeat(vehicle, spSeat, 1.0f);
		return true;
	}

	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;

	const int32 vehRef = CPools::GetVehicleRef(vehicle);
	auto it = gVehRefToNetId.find(vehRef);
	uint16_t netId = kInvalidEntityId;
	if(it != gVehRefToNetId.end()){
		netId = it->second;
	}else{
		// Dynamically promote an un-networked parked car when a player grabs its handle.
		const CVector p = vehicle->GetPosition();
		gClient->RequestEntitySpawn(
			NetEntityKind::Vehicle,
			static_cast<uint16_t>(vehicle->GetModelIndex()),
			{ p.x, p.y, p.z },
			OwnershipTier::PromotedActive,
			vehicle->m_currentColour1, vehicle->m_currentColour2,
			vehicle->m_aExtras[0], vehicle->m_aExtras[1]);
		return grabbedRightSide || grabbedRear;
	}

	// Safety guard: if already riding as a passenger inside this vehicle, grabbing its door
	// exits cleanly instead of re-requesting the same seat.
	if(IsLocalPlayerPassenger() && netId == gClient->LocalVehicleId()){
		RequestLeavePassengerSeat();
		return true;
	}

	const uint8_t maxSeats = MaxTotalSeatsForVehicle(vehicle);
	const bool allowRear = VehicleSupportsRearPassengerSeats(vehicle);
	if(grabbedRear && !allowRear)
		grabbedRear = false;

	VehicleDoorSide doorSide = grabbedRightSide ? VehicleDoorSide::PassengerRight : VehicleDoorSide::DriverLeft;
	if(grabbedRear)
		doorSide = grabbedRightSide ? VehicleDoorSide::RearRight : VehicleDoorSide::RearLeft;
	uint8_t preferredSeat = PreferredSeatForDoorGrab(doorSide);

	// In Co-op / Team modes, grabbing the left door of a teammate's occupied vehicle automatically
	// boards as a passenger instead of carjacking your teammate.
	if(preferredSeat == 0){
		if(const ManagedNetEntity *me = gClient->FindEntity(netId)){
			const uint8_t curDriver = me->seatOccupants[0];
			if(curDriver != kInvalidPlayerId && curDriver != gClient->LocalPlayerId()){
				auto rIt = gRemoteProxies.find(curDriver);
				if(rIt != gRemoteProxies.end() &&
				   ShouldAutoBoardFriendlyPassenger(
					   IsTeamGameMode(gClient->ServerManifest().mode),
					   gClient->LocalTeamId(), rIt->second.teamId, true)){
					preferredSeat = 1;
				}
			}
		}
	}

	// Respect the vehicle's actual seat capacity (e.g. 2-door Banshee = seats 0..1 only;
	// 1-seat vehicles = driver seat 0 only) and never seat a player on top of a mission/NPC passenger.
	if(preferredSeat >= maxSeats){
		if(maxSeats <= 1u)
			return false;
		preferredSeat = 1u;
	}
	if(preferredSeat >= 1u){
		const ManagedNetEntity *me = gClient->FindEntity(netId);
		auto seatBlockedLocally = [&](uint8_t s) -> bool {
			if(s < 1u || s >= maxSeats) return true;
			if(me != nullptr && (me->IsSeatBlockedByNpc(s) ||
			   (me->seatOccupants[s] != kInvalidPlayerId && me->seatOccupants[s] != gClient->LocalPlayerId())))
				return true;
			if(s - 1u < static_cast<uint8_t>(vehicle->m_nNumMaxPassengers) && vehicle->pPassengers[s - 1u] != nil)
				return true;
			return false;
		};
		if(seatBlockedLocally(preferredSeat)){
			uint8_t altSeat = 7u;
			for(uint8_t s = 1u; s < maxSeats; ++s){
				if(!seatBlockedLocally(s)){
					altSeat = s;
					break;
				}
			}
			if(altSeat >= maxSeats){
				ShowModeHudBanner("VEHICLE FULL - MISSION CREW", 1800u, SOUND_FRONTEND_FAIL);
				return true;
			}
			preferredSeat = altSeat;
		}
	}

	const bool requestPassenger = (preferredSeat >= 1);
	gClient->RequestVehicleSeat(netId, preferredSeat, maxSeats);
	if(!requestPassenger){
		// 0 ms optimistic hijack: unlock physics and hide static AI driver proxy immediately while lease transfers.
		const uint32_t nowMs = SessionClockMs();
		gOptimisticHijackVehId = netId;
		gOptimisticHijackUntilMs = nowMs + 750u;
		auto wIt = gWorldEntities.find(netId);
		if(wIt != gWorldEntities.end()){
			SetEntityKinematicMode(vehicle, false, wIt->second.isKinematic);
			vehicle->SetMoveSpeed(0.0f, 0.0f, 0.0f);
			vehicle->SetTurnSpeed(0.0f, 0.0f, 0.0f);
			if(wIt->second.driverPoolRef >= 0){
				ScopedReplicaGuard guard;
				if(CPedPool *pPool = CPools::GetPedPool()){
					if(CPed *dp = pPool->GetAt(wIt->second.driverPoolRef)){
						CWorld::Remove(dp);
						delete dp;
					}
				}
				wIt->second.driverPoolRef = -1;
				wIt->second.driverModelId = 0;
				wIt->second.driverLastAnimId = -1;
			}
		}
	}else{
		if(CPlayerPed *lp = FindPlayerPed(); lp != nil && lp->EnteringCar()){
			lp->QuitEnteringCar();
			lp->ClearObjective();
		}
		OpenVehicleDoorForSeat(vehicle, preferredSeat, 1.0f);
	}
	// Intercept passenger grabs (front-right, rear-left, rear-right, or friendly-driver fallback)
	// so single-player driver entry doesn't fight it.
	return requestPassenger;
}

void RequestLeavePassengerSeat()
{
	if(!IsLocalPlayerPassenger())
		return;
	if(gPassengerPhase == PassengerTransitionPhase::Exiting)
		return;
	CVehicle *veh = nil;
	uint8_t seat = 7u;
	GetLocalPassengerVehicleAndSeat(&veh, &seat);
	const uint16_t vehId = (IsActive() && gClient) ? gClient->LocalVehicleId() : kSpPassengerSentinelVehId;
	if(veh == nil){
		FinalizePassengerExitNow(nil, vehId, seat);
		return;
	}
	// Begin smooth animated door-open + step-out right beside the open door.
	gPaxExitVehId = vehId;
	gPaxExitSeat = seat;
	gPaxTransStartMs = SessionClockMs();
	gPassengerPhase = PassengerTransitionPhase::Exiting;
	gLocalPassengerAnimId = -1;
}

void TriggerLanScan(bool forceRestartSweep)
{
	platform::setLanMulticastLock(true);
	if(!gLanScanner.IsRunning())
		gLanScanner.Start();
	if(gLanScanner.IsRunning())
		gLanScanner.SendBroadcastQueries(kDefaultDiscoveryPort, forceRestartSweep);
}

uint32_t gLastNetPumpMonoMs = 0;

void PollBackgroundNetwork()
{
	const uint32_t monoMs = MonotonicClockMs();
	if(gLanScanner.IsRunning())
		gLanScanner.Poll(monoMs, 10000u);
	if(gRole == SessionRole::Offline && gBrokerClient.IsRunning())
		gBrokerClient.Poll(monoMs);
	// Keep ENet host coordinator & client heartbeats alive whenever NetGameSession::Tick()
	// has not run recently (>= 25 ms) — covers Pause Menu, Main Menu, Multiplayer Hub, loading
	// screens, cutscenes, and taking off the VR headset (!shouldRender()).
	if(gRole != SessionRole::Offline &&
	   (gLastNetPumpMonoMs == 0u || monoMs - gLastNetPumpMonoMs >= 25u)){
		gLastNetPumpMonoMs = monoMs;
		const uint32_t netNowMs = SessionClockMs();
		if(gHostCoordinator)
			gHostCoordinator->Step(netNowMs);
		if(gClient){
			gClient->Step(netNowMs);
			if(gRole == SessionRole::HostListenServer && gHostCoordinator &&
			   gClient->GetState() == NetClientSession::State::Disconnected){
				const uint16_t bp = gHostCoordinator->BoundPort();
				if(bp != 0u){
					std::fprintf(stderr, "[NetSession] Host loopback client dropped in background; reconnecting to 127.0.0.1:%u\n", unsigned(bp));
					gClient->Connect("127.0.0.1", bp);
				}
			}
		}
	}
	if(gHostCoordinator && gLanResponder.IsRunning() && !gHostCoordinator->IsInviteOnly()){
		const LanDiscoveryBeacon beacon = gHostCoordinator->BuildDiscoveryBeacon();
		gLanResponder.PollAndRespond(beacon);
		if(gLastLanBeaconBroadcastMs == 0u || monoMs - gLastLanBeaconBroadcastMs >= 1500u){
			gLastLanBeaconBroadcastMs = monoMs;
			gLanResponder.BroadcastBeacon(beacon);
		}
	}
}

bool HostSession(GameModeId mode, ArenaMapId arena, uint16_t port)
{
	QuestPda::ForceCloseAll();
	// Preserve Story Co-op campaign selection across internal Disconnect() cleanup.
	const uint64_t savedCampaignId = gActiveCoopCampaignId;
	const std::string savedCoopPath = gActiveCoopSavePath;
	const coopsave::CoopSaveMetadata savedCoopMeta = gActiveCoopMeta;
	Disconnect();
	if(mode == GameModeId::StoryCoop){
		gActiveCoopCampaignId = savedCampaignId
			? savedCampaignId
			: coopsave::GenerateCampaignId(static_cast<uint64_t>(MonotonicClockMs()));
		gActiveCoopSavePath = savedCoopPath;
		gActiveCoopMeta = savedCoopMeta;
		gActiveCoopMeta.campaignId = gActiveCoopCampaignId;
	}
	gSelectedMode = mode;
	gSelectedArena = arena;

	CoordinatorConfig cfg{};
	cfg.manifest = BuildLocalManifest(mode, arena);
	cfg.matchKillLimit = cfg.manifest.matchKillLimit;
	cfg.matchTimeLimitSec = cfg.manifest.matchTimeLimitSec;
	cfg.port = port;
	cfg.serverName = std::string("LCVR ") + ArenaDisplayName(arena);
	cfg.lobbyPassword = gLobbyPassword;
	cfg.inviteOnly = gSelectedInviteOnly;

	FillSecureRandom(gHostBrokerToken.data(), gHostBrokerToken.size(), 0);
	std::unique_ptr<INetTransport> hostTransport = CreateEnetUdpTransport();
	if(!gBrokerIp.empty()){
		// Use Hybrid ENet + Reliable Broker Relay on the exact same ENet UDP socket so strict
		// symmetric NAT / CGNAT clients can join seamlessly alongside direct LAN / punched peers!
		LanDiscoveryBeacon preBeacon{};
		preBeacon.gamePort = port ? port : kDefaultGamePort;
		preBeacon.maxPlayers = cfg.manifest.maxPlayers;
		preBeacon.hostTier = cfg.manifest.hostTier;
		preBeacon.mode = cfg.manifest.mode;
		preBeacon.arena = cfg.manifest.arena;
		preBeacon.serverName = cfg.serverName;
		preBeacon.engine = cfg.manifest.engine;
		preBeacon.weapons = cfg.manifest.weapons;
		hostTransport = CreateHybridEnetRelayTransport(
			std::move(hostTransport), gBrokerIp, gBrokerPort, "", preBeacon, gHostBrokerToken);
	}
	auto srv = std::make_unique<NetCoordinator>(cfg, std::move(hostTransport));
	if(!srv->Start()){
		std::fprintf(stderr, "[NetSession] HostSession bind failed on UDP %u\n", unsigned(port));
		gStatusText = "HOST BIND FAILED";
		return false;
	}

	const uint16_t boundPort = srv->BoundPort();
	EnsureMpConfigLoaded();
	const std::string hostDisplayName =
		(!gLocalPlayerName.empty() && gLocalPlayerName != "ClientVR") ? gLocalPlayerName : std::string("HostVR");
	auto cli = std::make_unique<NetClientSession>(
		cfg.manifest, hostDisplayName, CreateEnetUdpTransport(), 0);
	cli->SetLobbyPassword(gLobbyPassword);
	if(!cli->Connect("127.0.0.1", boundPort)){
		std::fprintf(stderr, "[NetSession] HostSession loopback connect failed on 127.0.0.1:%u\n", unsigned(boundPort));
		srv->Stop();
		gStatusText = "LOOPBACK CONNECT FAILED";
		return false;
	}
	// Complete the fast 127.0.0.1 loopback ENet handshake immediately so the host registers
	// as 1/N players (and Script Lead P0 in Story Co-op) from frame 0 before any cutscene/UI renders!
	for(int h = 0; h < 20 && cli->GetState() != NetClientSession::State::Connected &&
	               cli->GetState() != NetClientSession::State::Rejected; ++h){
		const uint32_t tMs = static_cast<uint32_t>(h * 2);
		srv->Step(tMs);
		cli->Step(tMs);
		if(cli->GetState() == NetClientSession::State::Connected)
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	std::fprintf(stderr, "[NetSession] HostSession room=%s port=%u mode=%s players=%zu/%u clientState=%d\n",
		srv->RoomCode().c_str(), unsigned(boundPort), GameModeDisplayName(cfg.manifest.mode),
		srv->ConnectedPlayerCount(), unsigned(cfg.manifest.maxPlayers), int(cli->GetState()));

	gHostCoordinator = std::move(srv);
	gClient = std::move(cli);
	gRole = SessionRole::HostListenServer;
	SaveSinglePlayerWantedCapIfNeeded();
	gDisallowedCheatsResetDone = false;
	gAllIslandsUnlockedApplied = false;
	gSessionStart = std::chrono::steady_clock::now();
	gLastRigSendMs = 0;
	gLastAmbientSendMs = 0;
	gLastDriverVehSendMs = 0;
	gLastVehRamSendMs = 0;
	gProcessedDamageEvents = 0;
	gLastReportedWantedStars = 0;
	gLastNotifiedWave = 0;
	gLastNotifiedIntermission = false;
	gLastNotifiedWaveWiped = false;
	gModeRoleIntroShown = false;
	gPrevCtfFlagStatus = { CtfFlagStatus::AtBase, CtfFlagStatus::AtBase };
	gPrevCtfCaptures = { 0, 0 };
	gPrevDomOwner.fill(0xFFu);
	gPrevDomLockdownTeam = kInvalidPlayerId;
	gPrevDomLockdownSec = 0;
	gLastPersistentHudHintMs = 0;
	gWaveDeathRespawnAtMs = 0;
	gLastDomProgressBannerMs = 0;
	gHasPrevStashZonePos = false;
	gHasPrevLocalRaceProgress = false;
	gStealthAtmosphereApplied = false;
	gLastNotifiedWaitReason = MatchWaitReason::None;
	gLastNotifiedWaitCount = 0;
	gPendingCrewPassengerModel = 0;
	gPendingCrewPassengerSeat = 7;
	gPendingCrewPassengerUntilMs = 0;
	gPendingCountdownRoundSpawn = false;
	gLastNotifiedObjectiveRound = 0;
	gLastNotifiedObjectiveEnded = false;
	gLastBrokerRegisterMs = 0;
	gPickups.LoadArena(arena);
	platform::setLanMulticastLock(true);
	if(!gSelectedInviteOnly)
		gLanResponder.Start(kDefaultDiscoveryPort);
	gLastLanBeaconBroadcastMs = 0;
	if(!gBrokerIp.empty()){
		gBrokerClient.SetRawSender([](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
			return gHostCoordinator && gHostCoordinator->SendRawDatagram(ip, p, data, len);
		});
		gBrokerClient.SendRegister(
			gBrokerIp, gBrokerPort, gHostCoordinator->BuildDiscoveryBeacon(), gHostBrokerToken,
			/*publicListed=*/!gHostCoordinator->IsInviteOnly(),
			/*hasPassword=*/gHostCoordinator->HasLobbyPassword());
	}
	ApplyMultiplayerWorldPolicies(true, cfg.manifest.traffic, cfg.manifest.hostTier, 1);
	InstallDistributedWorldHooks();
	EnsureMultiplayerRestartPoints();
	EnsureClaudeModelLoaded();
	EnforceMultiplayerCheatPolicy(cfg.manifest.allowCheats);
	ApplyUnlockAllIslandsIfNeeded(cfg.manifest.unlockAllIslands);
	if(cfg.manifest.wanted == WantedPolicy::Disabled){
		CWanted::SetMaximumWantedLevel(0);
	}else{
		CWanted::SetMaximumWantedLevel(static_cast<int32>(std::clamp<uint8_t>(cfg.manifest.maxWantedStars, 1u, 6u)));
	}
	if(cfg.manifest.traffic == TrafficDensityMode::Off){
		PruneExistingAmbientWorld(arena, cfg.manifest.traffic, cfg.manifest.wanted, cfg.manifest.hostTier, 1, true);
	}
	if(cfg.manifest.mode == GameModeId::StoryCoop){
		// Story Co-op Listen-Host is the Script Lead (ClientId 0): keep main.scm active!
		QuestSetMultiplayerMissionless(false);
		gInitialArenaSpawnDone = true;
	}else if(!IsPvpCombatMode(cfg.manifest.mode)){
		TeleportLocalPlayerToSafeStreet(arena, 0, nullptr);
		gInitialArenaSpawnDone = true;
	}else{
		// Defer PvP/Objective initial placement until ServerWelcome + ObjectiveStateUpdate arrive
		// so the host spawns on the exact same Race Grid / Team Base as remote clients.
		gInitialArenaSpawnDone = false;
	}
	if(cfg.manifest.traffic == TrafficDensityMode::Off || cfg.manifest.wanted == WantedPolicy::Disabled){
		PruneExistingAmbientWorld(arena, cfg.manifest.traffic, cfg.manifest.wanted, cfg.manifest.hostTier, 1, true);
	}
	RecordPrunedAmbientPolicy(arena, cfg.manifest.traffic, cfg.manifest.wanted, cfg.manifest.hostTier, 1);
	gLastBoundaryTeleportMs = 0;
	gStoryCoopSpawnWaitStartMs = 0;

	SaveMpConfigNow();
	gStatusText = "HOSTING " + gHostCoordinator->RoomCode();
	PushNetPager(
		std::string("NET HOST STARTED - ROOM ") + gHostCoordinator->RoomCode() +
		" (" + GameModeDisplayName(cfg.manifest.mode) + ")");
	return true;
}

bool JoinSessionWithTransport(const std::string &hostIp, uint16_t port,
                              std::unique_ptr<INetTransport> preboundTransport)
{
	QuestPda::ForceCloseAll();
	Disconnect();
	SetDirectConnectTarget(hostIp, port);

	SessionManifest m = BuildLocalManifest(gSelectedMode, gSelectedArena);
	const std::string displayName = gLocalPlayerName.empty() ? "ClientVR" : gLocalPlayerName;
	auto cli = std::make_unique<NetClientSession>(
		m, displayName, preboundTransport ? std::move(preboundTransport) : CreateEnetUdpTransport(), 0);
	cli->SetLobbyPassword(gJoinPassword);
	if(gPendingExpectedServerKeyFingerprint != 0u){
		cli->SetExpectedServerKeyFingerprint(gPendingExpectedServerKeyFingerprint);
		gPendingExpectedServerKeyFingerprint = 0u;
	}
	if(!cli->Connect(gDirectHostIp, gDirectPort)){
		std::fprintf(stderr, "[NetSession] JoinSession connect failed -> %s:%u\n", gDirectHostIp.c_str(), unsigned(gDirectPort));
		gStatusText = "CONNECT FAILED";
		return false;
	}
	std::fprintf(stderr, "[NetSession] JoinSession connecting -> %s:%u (name=%s)\n",
		gDirectHostIp.c_str(), unsigned(gDirectPort), displayName.c_str());

	gClient = std::move(cli);
	gRole = SessionRole::RemoteClient;
	QuestSetMultiplayerMissionless(true);
	WorldSession::SetMode(WorldSession::EngineMode::MultiplayerClient);
	InstallDistributedWorldHooks();
	EnsureMultiplayerRestartPoints();
	EnsureClaudeModelLoaded();
	SaveSinglePlayerWantedCapIfNeeded();
	gDisallowedCheatsResetDone = false;
	gAllIslandsUnlockedApplied = false;
	gSessionStart = std::chrono::steady_clock::now();
	gLastRigSendMs = 0;
	gLastAmbientSendMs = 0;
	gLastDriverVehSendMs = 0;
	gLastVehRamSendMs = 0;
	gProcessedDamageEvents = 0;
	gLastReportedWantedStars = 0;
	gLastNotifiedWave = 0;
	gLastNotifiedIntermission = false;
	gLastNotifiedWaveWiped = false;
	gModeRoleIntroShown = false;
	gPrevCtfFlagStatus = { CtfFlagStatus::AtBase, CtfFlagStatus::AtBase };
	gPrevCtfCaptures = { 0, 0 };
	gPrevDomOwner.fill(0xFFu);
	gPrevDomLockdownTeam = kInvalidPlayerId;
	gPrevDomLockdownSec = 0;
	gLastPersistentHudHintMs = 0;
	gWaveDeathRespawnAtMs = 0;
	gLastDomProgressBannerMs = 0;
	gHasPrevStashZonePos = false;
	gHasPrevLocalRaceProgress = false;
	gStealthAtmosphereApplied = false;
	gLastNotifiedWaitReason = MatchWaitReason::None;
	gLastNotifiedWaitCount = 0;
	gPendingCrewPassengerModel = 0;
	gPendingCrewPassengerSeat = 7;
	gPendingCrewPassengerUntilMs = 0;
	gPendingCountdownRoundSpawn = false;
	gInitialArenaSpawnDone = false;
	gLastBoundaryTeleportMs = 0;
	gStoryCoopSpawnWaitStartMs = 0;
	gLastPrunedPolicyValid = false;
	gStatusText = "CONNECTING TO " + gDirectHostIp;
	return true;
}

bool JoinSession(const std::string &hostIp, uint16_t port)
{
	return JoinSessionWithTransport(hostIp, port, nullptr);
}

bool JoinByRoomCode(const std::string &roomCode)
{
	const std::string code = NormalizeRoomCode(roomCode);
	if(code.empty())
		return false;
	gTargetJoinRoomCode = code;

	// Fast path: match against already-discovered LAN servers (zero external broker needed).
	for(const auto &srv : gLanScanner.Servers()){
		if(NormalizeRoomCode(srv.beacon.roomCode) == code)
			return JoinSession(srv.hostIp, srv.beacon.gamePort);
	}

	// Fallback: query configured LC-XXXX Room-Code STUN/Relay broker over a pre-bound ENet UDP socket
	// so the NAT port mapping matches the exact socket used for ENet hole-punching and handshake!
	if(!gBrokerIp.empty()){
		gPendingWanTransport = CreateEnetUdpTransport();
		if(gPendingWanTransport && gPendingWanTransport->BindClientEphemeral()){
			gBrokerClient.SetRawSender([](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
				return gPendingWanTransport && gPendingWanTransport->SendRawDatagram(ip, p, data, len);
			});
		}else{
			gPendingWanTransport.reset();
			gBrokerClient.ClearRawSender();
			if(!gBrokerClient.IsRunning() && !gBrokerClient.Start(0))
				return false;
		}
		gBrokerClient.ClearLookupResult();
		gPendingBrokerLookupCode = code;
		gPendingBrokerLookupStartMs = SessionClockMs();
		gStatusText = "LOOKING UP " + code;
		return gBrokerClient.SendLookup(gBrokerIp, gBrokerPort, code,
			gPendingWanTransport ? gPendingWanTransport->LocalBoundPort() : 0u);
	}
	gStatusText = "ROOM " + code + " NOT FOUND ON LAN";
	return false;
}

void Disconnect()
{
	StopSoloArcade();
	ClearLocalTacticalPing();
	gSpPropVfxRefs.clear();
	gSpCarFlippedSinceMs = 0u;
	QuestPda::ForceCloseAll();
	if(NativeAudioOutput::IsMicCaptureActive())
		NativeAudioOutput::StopMicCapture();
	if(gVoiceMixRegistered){
		QuestAudio::SetVoiceMixCallback(nullptr);
		gVoiceMixRegistered = false;
	}
	gDisconnectCountdownActive = false;
	gDisconnectCountdownLastSec = 0;
	WorldSession::ClearDistributedClientHooks();
	DestroyAllProxies();
	gLanResponder.Stop();
	if(!gLanScanner.IsRunning())
		platform::setLanMulticastLock(false);
	gPendingBrokerLookupCode.clear();
	gPendingBrokerLookupStartMs = 0u;
	gWanRelayFallbackRoomCode.clear();
	gWanDirectConnectStartMs = 0u;
	gWanRelayFallbackAttempted = false;
	gPendingWanTransport.reset();
	gBrokerClient.ClearRawSender();
	if(gClient){
		gClient->Disconnect();
		gClient.reset();
	}
	if(gHostCoordinator){
		gHostCoordinator->Stop();
		gHostCoordinator.reset();
	}
	gRole = SessionRole::Offline;
	gLastSentAvatarId = 0xFFFFu;
	PlayerAvatarModel::ClearModeForcedModel();
	gBoundaryWarning = false;
	gInitialArenaSpawnDone = false;
	gLastBoundaryTeleportMs = 0;
	gStoryCoopSpawnWaitStartMs = 0;
	gLastPrunedPolicyValid = false;
	gDisallowedCheatsResetDone = false;
	if(CBuildingPool *bPool = CPools::GetBuildingPool()){
		for(int32 ref : gHiddenIslandBarrierBuildings){
			if(CBuilding *b = bPool->GetAt(ref)){
				b->bIsVisible = true;
				b->bUsesCollision = true;
			}
		}
	}
	if(CObjectPool *oPool = CPools::GetObjectPool()){
		for(int32 ref : gHiddenIslandBarrierObjects){
			if(CObject *obj = oPool->GetAt(ref)){
				obj->bIsVisible = true;
				obj->bUsesCollision = true;
			}
		}
	}
	gHiddenIslandBarrierBuildings.clear();
	gHiddenIslandBarrierObjects.clear();
	gSpSwappedBridgeBuildings.clear();
	gAllIslandsUnlockedApplied = false;
	gSpAllIslandsUnlocked = false;
	gSpAllIslandsOwnerPed = nil;
	gSpSavedIslandStatsValid = false;
	if(gSavedSinglePlayerWantedCapValid){
		CWanted::SetMaximumWantedLevel(gSavedSinglePlayerWantedCap);
		gSavedSinglePlayerWantedCapValid = false;
	}
	gStatusText = "OFFLINE";
	ResetStoryCoopRuntimeState();
	if(gCompSpectateCamActive){
		gCompSpectateCamActive = false;
		gCompSpectateTargetPid = kInvalidPlayerId;
		TheCamera.RestoreWithJumpCut();
	}
	gLocalVotedMapOption = 0xFFu;
	gLastAppliedMapVoteRotationSeq = 0u;
	ApplyMultiplayerWorldPolicies(false, TrafficDensityMode::Normal, HostTier::DesktopPcvr, 1);
}

namespace {
SessionTransitionRequest gPendingTransition{};
} // namespace

bool HostKickPlayer(uint8_t playerId)
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator || playerId == kInvalidPlayerId)
		return false;
	if(gClient && playerId == gClient->LocalPlayerId())
		return false;
	return gHostCoordinator->KickPlayer(playerId, "Kicked by VR host");
}

bool HostBanPlayer(uint8_t playerId)
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator || playerId == kInvalidPlayerId)
		return false;
	if(gClient && playerId == gClient->LocalPlayerId())
		return false;
	return gHostCoordinator->BanPlayer(playerId, "Banned by VR host");
}

bool HostApplyLiveHotReload()
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator)
		return false;
	const std::string serverName = gLocalPlayerName.empty() ? "LibertyVR Host" : (gLocalPlayerName + "'s Lobby");
	gHostCoordinator->HotReloadSettings(
		serverName,
		gLobbyPassword,
		gSelectedInviteOnly,
		/*idleTimeoutSec=*/0u,
		/*maxPacketsPerSec=*/240u,
		gSelectedCheatsAllowed,
		gSelectedFriendlyFire,
		static_cast<uint8_t>(std::clamp<uint8_t>(gSelectedMaxWantedStars, 1u, 6u)),
		gSelectedKillLimit,
		static_cast<uint16_t>(gSelectedTimeLimitMin * 60u),
		SessionClockMs());
	EnforceMultiplayerCheatPolicy(gSelectedCheatsAllowed);
	if(gHostCoordinator->Manifest().wanted != WantedPolicy::Disabled){
		CWanted::SetMaximumWantedLevel(
			static_cast<int32>(std::clamp<uint8_t>(gSelectedMaxWantedStars, 1u, 6u)));
	}
	if(gSelectedInviteOnly){
		if(gLanResponder.IsRunning())
			gLanResponder.Stop();
	}else{
		if(!gLanResponder.IsRunning())
			gLanResponder.Start(kDefaultDiscoveryPort);
	}
	SaveMpConfigNow();
	return true;
}

bool CancelPendingConnect()
{
	const bool pendingJoin = gPendingTransition.Pending() &&
		(gPendingTransition.kind == SessionTransitionKind::JoinDirect ||
		 gPendingTransition.kind == SessionTransitionKind::JoinRoomCode);
	const bool activeConnecting = (gRole != SessionRole::Offline) &&
		(!gClient || gClient->GetState() != NetClientSession::State::Connected);
	if(!pendingJoin && !activeConnecting)
		return false;
	if(pendingJoin)
		gPendingTransition.Clear();
	gPendingExpectedServerKeyFingerprint = 0u;
	if(activeConnecting)
		Disconnect();
	gStatusText = "CONNECTION CANCELLED";
	PushNetPager("MULTIPLAYER CONNECTION CANCELLED");
	return true;
}

void CycleSelectedQuickComms(int direction)
{
	const int cur = static_cast<int>(gSelectedQuickCommsIdx);
	gSelectedQuickCommsIdx = static_cast<uint8_t>(
		((cur + direction) % static_cast<int>(kQuickCommsCount) + static_cast<int>(kQuickCommsCount)) %
		static_cast<int>(kQuickCommsCount));
}

bool SendQuickCommsCallout(uint8_t calloutIndex)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	CPlayerPed *p = FindPlayerPed();
	if(p == nil)
		return false;
	const CVector pos = p->GetPosition();
	const uint8_t idx = static_cast<uint8_t>(calloutIndex % kQuickCommsCount);
	const uint8_t pingKind = static_cast<uint8_t>(kQuickCommsPingKindBase + idx);
	if(gClient->SendPing3d({ pos.x, pos.y, pos.z + 1.4f }, pingKind)){
		const std::string msg = std::string("QUICK COMMS: ") + QuickCommsLabel(idx);
		PushNetPager(msg);
		ShowModeHudBanner(msg.c_str(), 1800u, SOUND_CLOCK_TICK);
		return true;
	}
	return false;
}

void RequestHostWithReload(GameModeId mode, ArenaMapId arena, uint16_t port)
{
	gPendingTransition.Clear();
	gPendingTransition.kind = SessionTransitionKind::HostListenServer;
	gPendingTransition.mode = mode;
	gPendingTransition.arena = (mode == GameModeId::StoryCoop) ? ArenaMapId::LibertyCity : arena;
	gPendingTransition.port = port;
	gPendingTransition.fromMainMenu = FrontEndMenuManager.m_bGameNotLoaded;
	if(mode == GameModeId::StoryCoop && gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size()){
		const auto &ch = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx];
		if(ch.source == coopsave::CoopStartSource::CoopAutosave ||
		   ch.source == coopsave::CoopStartSource::CoopManualSlot ||
		   ch.source == coopsave::CoopStartSource::CoopMirrorSlot){
			gPendingTransition.coopSavePath = ch.savePath;
			gPendingTransition.coopCampaignId = ch.campaignId;
		}
	}
	gStatusText = "RELOADING WORLD FOR HOST...";
}

void RequestJoinWithReload(const std::string &hostIp, uint16_t port)
{
	gPendingTransition.Clear();
	gPendingTransition.kind = SessionTransitionKind::JoinDirect;
	gPendingTransition.hostIp = hostIp;
	gPendingTransition.port = port;
	gPendingTransition.fromMainMenu = FrontEndMenuManager.m_bGameNotLoaded;
	gStatusText = "RELOADING WORLD TO JOIN...";
}

void RequestJoinByRoomCodeWithReload(const std::string &roomCode)
{
	const std::string code = NormalizeRoomCode(roomCode);
	if(code.empty())
		return;
	gPendingTransition.Clear();
	gPendingTransition.kind = SessionTransitionKind::JoinRoomCode;
	gPendingTransition.roomCode = code;
	gPendingTransition.fromMainMenu = FrontEndMenuManager.m_bGameNotLoaded;
	gStatusText = "RELOADING WORLD FOR " + code + "...";
}

void RequestDisconnectToSinglePlayerWithReload()
{
	gPendingTransition.Clear();
	gPendingTransition.kind = SessionTransitionKind::ReturnToSinglePlayer;
	gStatusText = "RELOADING SINGLEPLAYER WORLD...";
}

void RequestDisconnectToMainMenuOrSpWithReload()
{
	gPendingTransition.Clear();
	if(gEnteredMpFromMainMenu){
		gPendingTransition.kind = SessionTransitionKind::ReturnToMainMenu;
		gStatusText = "RETURNING TO MAIN MENU...";
	}else{
		gPendingTransition.kind = SessionTransitionKind::ReturnToSinglePlayer;
		gStatusText = "RELOADING SINGLEPLAYER WORLD...";
	}
}

bool IsPendingTransitionReturnToMainMenu()
{
	return gPendingTransition.kind == SessionTransitionKind::ReturnToMainMenu;
}

bool RequestReloadStoryCoopHostWorld(const std::string &coopSavePath,
                                     uint64_t campaignId,
                                     bool fromSpSlot)
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator || !gClient ||
	   gHostCoordinator->Manifest().mode != GameModeId::StoryCoop)
		return false;
	if(!coopSavePath.empty() && !VerifyTempSaveFile(coopSavePath)){
		ShowModeHudBanner("CANNOT LOAD SAVE - CORRUPT OR MISSING PLAYER DATA", 3200u, SOUND_FRONTEND_FAIL);
		return false;
	}
	gPendingTransition.Clear();
	gPendingTransition.kind = SessionTransitionKind::ReloadStoryCoopHostWorld;
	gPendingTransition.mode = GameModeId::StoryCoop;
	gPendingTransition.arena = ArenaMapId::LibertyCity;
	gPendingTransition.coopSavePath = coopSavePath;
	gPendingTransition.coopCampaignId = campaignId;
	gPendingTransition.coopReloadFromSpSlot = fromSpSlot;
	gStatusText = coopSavePath.empty() ? "STARTING NEW CO-OP GAME..." : "LOADING CO-OP SAVE...";
	return true;
}

bool RequestHostStoryCoopMenuRestart(bool wantToLoad, int32_t saveSlot)
{
	if(gRole != SessionRole::HostListenServer || !gHostCoordinator || !gClient ||
	   gHostCoordinator->Manifest().mode != GameModeId::StoryCoop)
		return false;
	if(!wantToLoad)
		return RequestReloadStoryCoopHostWorld("", 0u, false);
	MakeValidSaveName(saveSlot);
	std::string spPath(ValidSaveName);
	if(spPath.empty() || !VerifyTempSaveFile(spPath)){
		if(LoadFileName[0] != '\0' && VerifyTempSaveFile(LoadFileName))
			spPath = LoadFileName;
		else
			return false;
	}
	return RequestReloadStoryCoopHostWorld(spPath, 0u, /*fromSpSlot=*/true);
}

bool RequestRestoreQuickSnapshot()
{
	if(gRole != SessionRole::Offline || !HasQuickSnapshot())
		return false;
	const std::string path = GetQuickSnapshotSavePath();
	if(path.empty() || !VerifyTempSaveFile(path)){
		gHasQuickSnapshot = false;
		gQuickSnapshotLabel.clear();
		ShowModeHudBanner("QUICK SNAPSHOT CORRUPT OR EMPTY", 2000u, SOUND_FRONTEND_FAIL);
		return false;
	}
	QuestPda::ForceCloseAll();
	gPendingTransition.Clear();
	gPendingTransition.kind = SessionTransitionKind::RestoreQuickSnapshot;
	return true;
}

bool HasPendingWorldTransition()
{
	return gPendingTransition.Pending();
}

bool ExecutePendingWorldTransition()
{
	if(!gPendingTransition.Pending())
		return false;

	SessionTransitionRequest req = gPendingTransition;
	gPendingTransition.Clear();

	// Resolve LAN room code BEFORE ShutDownForRestart() stops gLanScanner.
	if(req.kind == SessionTransitionKind::JoinRoomCode){
		const std::string code = NormalizeRoomCode(req.roomCode);
		for(const auto &srv : gLanScanner.Servers()){
			if(NormalizeRoomCode(srv.beacon.roomCode) == code){
				req.kind = SessionTransitionKind::JoinDirect;
				req.hostIp = srv.hostIp;
				req.port = srv.beacon.gamePort;
				break;
			}
		}
	}

	// 0. Close LovePad / legacy VR overlay cleanly before world transition so a held PDA
	//    never turns into a floating pinned overlay during ShutDownForRestart().
	QuestPda::ForceCloseAll();
	FrontEndMenuManager.m_bMenuActive = false;

	if(req.kind == SessionTransitionKind::ReturnToMainMenu){
		Disconnect();
		gEnteredMpFromMainMenu = false;
		QuestSetMultiplayerMissionless(false);
		WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);
		return true;
	}

	// Story Co-op Listen-Host in-session world reload (New Game or Load Save) WITHOUT
	// shutting down the listen server, dropping the room code, or disconnecting joined peers!
	if(req.kind == SessionTransitionKind::ReloadStoryCoopHostWorld){
		if(gRole != SessionRole::HostListenServer || !gHostCoordinator || !gClient ||
		   gHostCoordinator->Manifest().mode != GameModeId::StoryCoop)
			return false;
		if(!req.coopSavePath.empty() && !VerifyTempSaveFile(req.coopSavePath)){
			ShowModeHudBanner("CANNOT LOAD SAVE - CORRUPT OR MISSING PLAYER DATA", 3200u, SOUND_FRONTEND_FAIL);
			return false;
		}

		// Ensure Host (P0) owns Script Lead so the newly reloaded main.scm is authoritative.
		if(gHostCoordinator->ScriptLeadPlayerId() != 0u)
			gHostCoordinator->TransferScriptLead(0u);

		// Release any active cutscene BEFORE CGame::ShutDownForRestart() deletes FindPlayerPed().
		if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded()){
			if(CCutsceneMgr::IsRunning())
				CCutsceneMgr::FinishCutscene();
			CCutsceneMgr::DeleteCutsceneData();
		}

		// Destroy local rendered proxies & world mirrors without disconnecting ENet or stopping the coordinator.
		WorldSession::ClearDistributedClientHooks();
		DestroyAllProxies();
		ResetStoryCoopRuntimeState();
		gClient->ClearTransientWorldStateForCoopReload();
		PlayerAvatarModel::ResetForWorldReload(true);
		CPad::ResetCheats();
		CPad::StopPadsShaking();
		DMAudio.ChangeMusicMode(MUSICMODE_DISABLE);
		CTimer::Stop();

		bool loadedStoryCoopSave = false;
		if(!req.coopSavePath.empty() && VerifyTempSaveFile(req.coopSavePath)){
			CStreaming::DeleteAllRwObjects();
			CFileMgr::SetDir("");
			std::snprintf(LoadFileName, sizeof(LoadFileName), "%s", req.coopSavePath.c_str());
			FrontEndMenuManager.m_bWantToLoad = true;
			b_FoundRecentSavedGameWantToLoad = true;
			loadedStoryCoopSave = true;
			if(req.coopReloadFromSpSlot){
				// Loading an SP slot in-session: never overwrite the user's SP slot on Co-op autosave!
				gActiveCoopSavePath.clear();
				gActiveCoopCampaignId = coopsave::GenerateCampaignId(static_cast<uint64_t>(SessionClockMs()));
				gActiveCoopMeta = coopsave::CoopSaveMetadata{};
				gActiveCoopMeta.campaignId = gActiveCoopCampaignId;
				gActiveCoopMeta.lastMissionName = "CO-OP CAMPAIGN";
			}else{
				gActiveCoopSavePath = req.coopSavePath;
				gActiveCoopCampaignId = req.coopCampaignId
					? req.coopCampaignId
					: coopsave::GenerateCampaignId(static_cast<uint64_t>(SessionClockMs()));
				coopsave::ReadMetadata(coopsave::MetaPathForSave(req.coopSavePath), gActiveCoopMeta);
			}
		}else{
			FrontEndMenuManager.m_bWantToLoad = false;
			b_FoundRecentSavedGameWantToLoad = false;
			gActiveCoopSavePath.clear();
			gActiveCoopCampaignId = coopsave::GenerateCampaignId(static_cast<uint64_t>(SessionClockMs()));
			gActiveCoopMeta = coopsave::CoopSaveMetadata{};
			gActiveCoopMeta.campaignId = gActiveCoopCampaignId;
			gActiveCoopMeta.lastMissionName = "NEW CO-OP CAMPAIGN";
		}

		// Reset server world entities & broadcast the bumped worldReloadSeq to all connected peers
		// BEFORE the blocking restart so peers immediately purge the previous world and stay alive!
		gHostCoordinator->ResetWorldForCoopReload(gActiveCoopCampaignId, !loadedStoryCoopSave);
		for(int p = 0; p < 4; ++p){
			const uint32_t tNow = SessionClockMs();
			gHostCoordinator->Step(tNow);
			gClient->Step(tNow);
		}

		QuestSetMultiplayerMissionless(false);
		WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);
		gInWorldTransition = true;
		CGame::ShutDownForRestart();
		CGame::InitialiseWhenRestarting();
		gInWorldTransition = false;
		const bool loadSucceeded = loadedStoryCoopSave && FrontEndMenuManager.m_bWantToLoad;
		FrontEndMenuManager.m_bWantToLoad = false;
		b_FoundRecentSavedGameWantToLoad = false;
		FrontEndMenuManager.m_bWantToRestart = false;
		FrontEndMenuManager.m_bFirstTime = false;
		DMAudio.ChangeMusicMode(MUSICMODE_GAME);

		// If an attempted save load failed and GTA III fell back to New Game, notify peers as New Game.
		if(loadedStoryCoopSave && !loadSucceeded)
			gHostCoordinator->ResetWorldForCoopReload(gActiveCoopCampaignId, true);

		// Pump network right after reload so ENet heartbeats never time out during heavy save loads.
		for(int p = 0; p < 4; ++p){
			const uint32_t tNow = SessionClockMs();
			gHostCoordinator->Step(tNow);
			gClient->Step(tNow);
		}

		WorldSession::SetMode(WorldSession::EngineMode::MultiplayerClient);
		for(int i = 0; i < 4 && (FindPlayerPed() == nil || CGarages::NumGarages == 0); ++i)
			CTheScripts::Process();
		QuestSetMultiplayerMissionless(false);

		const SessionManifest &m = gHostCoordinator->Manifest();
		const size_t playerCount = std::max<size_t>(1u, gHostCoordinator->ConnectedPlayerCount());
		ApplyMultiplayerWorldPolicies(true, m.traffic, m.hostTier, playerCount);
		InstallDistributedWorldHooks();
		EnsureMultiplayerRestartPoints();
		EnsureClaudeModelLoaded();
		gDisallowedCheatsResetDone = false;
		gAllIslandsUnlockedApplied = false;
		EnforceMultiplayerCheatPolicy(m.allowCheats);
		ApplyUnlockAllIslandsIfNeeded(m.unlockAllIslands);
		if(m.wanted == WantedPolicy::Disabled){
			CWanted::SetMaximumWantedLevel(0);
		}else{
			CWanted::SetMaximumWantedLevel(static_cast<int32>(std::clamp<uint8_t>(m.maxWantedStars, 1u, 6u)));
		}
		if(loadSucceeded){
			CGame::playingIntro = false;
			TheCamera.m_WideScreenOn = false;
			TheCamera.Fade(0.0f, FADE_IN);
			TheCamera.RestoreWithJumpCut();
			if(gActiveCoopMeta.isSyncedMirror){
				const std::string localName = gLocalPlayerName.empty() ? "HostVR" : gLocalPlayerName;
				coopsave::CoopPlayerProfileEntry myProf{};
				if(coopsave::FindCrewProfile(gActiveCoopMeta, localName, myProf))
					ApplyRestoredCoopCrewProfile(myProf);
			}
		}
		FrontEndMenuManager.m_bMenuActive = false;
		FrontEndMenuManager.m_bGameNotLoaded = false;
		FrontEndMenuManager.m_bMultiplayerMenuActive = false;
		CWorld::Players[0].MakePlayerSafe(false);

		gInitialArenaSpawnDone = true;
		gStarterLoadoutApplied = true;
		gLastRigSendMs = 0u;
		gLastAmbientSendMs = 0u;
		gLastDriverVehSendMs = 0u;
		gLastCoopMissionStateSyncMs = 0u;
		gLastCoopMissionBlipSyncMs = 0u;
		gLastCoopGarageSyncMs = 0u;
		gLastPrunedPolicyValid = false;
		gStatusText = "HOSTING " + gHostCoordinator->RoomCode();
		ShowModeHudBanner(loadSucceeded ? "CO-OP SAVE LOADED - SERVER KEPT!" : "NEW CO-OP GAME STARTED!",
		                  2400u, SOUND_CLOCK_TICK);
		std::fprintf(stderr, "[NetSession] Story Co-op host in-session reload complete (load=%d succeeded=%d players=%zu)\n",
			loadedStoryCoopSave ? 1 : 0, loadSucceeded ? 1 : 0, gHostCoordinator->ConnectedPlayerCount());
		QuestPda::ForceCloseAll();
		return true;
	}

	// If transitioning from Singleplayer into Multiplayer, seamlessly auto-save the current
	// SP state as-is into a hidden temporary file so returning to SP restores it cleanly.
	// If launching directly from Main Menu (m_bGameNotLoaded), remember to return to Main Menu on disconnect!
	if(req.EntersMultiplayer() && gRole == SessionRole::Offline){
		if(req.fromMainMenu || FrontEndMenuManager.m_bGameNotLoaded){
			gEnteredMpFromMainMenu = true;
		}else{
			gEnteredMpFromMainMenu = false;
			SaveSinglePlayerTempSnapshot();
		}
	}

	// 1. Cleanly tear down active ENet session & destroy all MP proxies BEFORE engine restart.
	Disconnect();
	// Cleanly release any active/loaded cutscene BEFORE CGame::ShutDownForRestart() deletes
	// FindPlayerPed() — otherwise CWorld::ClearForRestart -> CCutsceneMgr::DeleteCutsceneData()
	// dereferences a null FindPlayerPed()!
	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded()){
		if(CCutsceneMgr::IsRunning())
			CCutsceneMgr::FinishCutscene();
		CCutsceneMgr::DeleteCutsceneData();
	}
	PlayerAvatarModel::ResetForWorldReload(req.EntersMultiplayer());
	CPad::ResetCheats();
	CPad::StopPadsShaking();
	DMAudio.ChangeMusicMode(MUSICMODE_DISABLE);
	CTimer::Stop();

	// 2. Hard world reload via native CGame::ShutDownForRestart + InitialiseWhenRestarting.
	//    Keep SinglePlayer mode & missionless=false during InitialiseWhenRestarting() so
	//    main.scm executes COMMAND_CREATE_PLAYER and allocates a fresh CWorld::Players[0].
	QuestSetMultiplayerMissionless(false);
	WorldSession::SetMode(WorldSession::EngineMode::SinglePlayer);

	bool restoredTempSpSave = false;
	bool loadedStoryCoopSave = false;
	const bool hadTempSave = gHasTempSinglePlayerSave;
	const bool isQuickSnapRestore = (req.kind == SessionTransitionKind::RestoreQuickSnapshot);
	std::string tempPath;
	bool verified = false;
	if(req.kind == SessionTransitionKind::HostListenServer &&
	   req.mode == GameModeId::StoryCoop && !req.coopSavePath.empty()){
		if(VerifyTempSaveFile(req.coopSavePath)){
			CStreaming::DeleteAllRwObjects();
			CFileMgr::SetDir("");
			std::snprintf(LoadFileName, sizeof(LoadFileName), "%s", req.coopSavePath.c_str());
			FrontEndMenuManager.m_bWantToLoad = true;
			b_FoundRecentSavedGameWantToLoad = true;
			loadedStoryCoopSave = true;
			gActiveCoopSavePath = req.coopSavePath;
			gActiveCoopCampaignId = req.coopCampaignId
				? req.coopCampaignId
				: coopsave::GenerateCampaignId(static_cast<uint64_t>(SessionClockMs()));
			coopsave::ReadMetadata(coopsave::MetaPathForSave(req.coopSavePath), gActiveCoopMeta);
		}
	}else if(req.kind == SessionTransitionKind::HostListenServer && req.mode == GameModeId::StoryCoop){
		gActiveCoopSavePath.clear();
		gActiveCoopCampaignId = coopsave::GenerateCampaignId(static_cast<uint64_t>(SessionClockMs()));
		gActiveCoopMeta = coopsave::CoopSaveMetadata{};
		gActiveCoopMeta.campaignId = gActiveCoopCampaignId;
		gActiveCoopMeta.lastMissionName = "NEW CO-OP CAMPAIGN";
	}
	if(isQuickSnapRestore){
		tempPath = GetQuickSnapshotSavePath();
		verified = !tempPath.empty() && VerifyTempSaveFile(tempPath);
		if(verified){
			CStreaming::DeleteAllRwObjects();
			CFileMgr::SetDir("");
			std::snprintf(LoadFileName, sizeof(LoadFileName), "%s", tempPath.c_str());
			FrontEndMenuManager.m_bWantToLoad = true;
			b_FoundRecentSavedGameWantToLoad = true;
			restoredTempSpSave = true;
		}
	}else if(req.kind == SessionTransitionKind::ReturnToSinglePlayer && hadTempSave){
		tempPath = GetTempSinglePlayerSavePath();
		verified = !tempPath.empty() && VerifyTempSaveFile(tempPath);
		if(verified){
			CStreaming::DeleteAllRwObjects();
			CFileMgr::SetDir("");
			std::snprintf(LoadFileName, sizeof(LoadFileName), "%s", tempPath.c_str());
			FrontEndMenuManager.m_bWantToLoad = true;
			b_FoundRecentSavedGameWantToLoad = true;
			restoredTempSpSave = true;
		}
	}

	gInWorldTransition = true;
	CGame::ShutDownForRestart();
	CGame::InitialiseWhenRestarting();
	gInWorldTransition = false;
	// CGame::InitialiseWhenRestarting() clears m_bWantToLoad on GenericLoad() failure and
	// leaves it true on success, so this verifies the temp snapshot actually loaded!
	const bool tempSpLoadSucceeded = restoredTempSpSave && FrontEndMenuManager.m_bWantToLoad;
	FrontEndMenuManager.m_bWantToLoad = false;
	b_FoundRecentSavedGameWantToLoad = false;
	FrontEndMenuManager.m_bWantToRestart = false;
	FrontEndMenuManager.m_bFirstTime = false;
	if(req.kind == SessionTransitionKind::ReturnToSinglePlayer){
		std::fprintf(stderr, "[NetSession] Temp SP restore: has=%d verified=%d attempted=%d succeeded=%d\n",
			hadTempSave ? 1 : 0, verified ? 1 : 0,
			restoredTempSpSave ? 1 : 0, tempSpLoadSucceeded ? 1 : 0);
		DeleteTempSinglePlayerSave();
	}else if(isQuickSnapRestore){
		std::fprintf(stderr, "[NetSession] Quick Snapshot restore: verified=%d attempted=%d succeeded=%d\n",
			verified ? 1 : 0, restoredTempSpSave ? 1 : 0, tempSpLoadSucceeded ? 1 : 0);
	}
	DMAudio.ChangeMusicMode(MUSICMODE_GAME);
	if(req.EntersMultiplayer()){
		const bool isStoryCoopHost =
			(req.kind == SessionTransitionKind::HostListenServer && req.mode == GameModeId::StoryCoop);
		// Run main.scm initialization ticks BEFORE enabling missionless mode so retail GTA III
		// registers all 3 Pay'n'Spray garages, Bomb Shops, and street Bribe/Health/Armour pickups!
		for(int i = 0; i < 4 && (FindPlayerPed() == nil || CGarages::NumGarages == 0); ++i)
			CTheScripts::Process();
		QuestSetMultiplayerMissionless(!isStoryCoopHost);
		if(!isStoryCoopHost){
			// Purge any intro/mission peds or vehicles (e.g. Callahan Bridge 8-Ball & Kuruma)
			// spawned during those bootstrap ticks so non-host clients never create duplicate story entities!
			ScopedReplicaGuard guard;
			if(CPedPool *pPool = CPools::GetPedPool()){
				for(int32 i = pPool->GetSize() - 1; i >= 0; --i){
					if(CPed *p = pPool->GetSlot(i)){
						if(!p->IsPlayer()){
							CWorld::Remove(p);
							delete p;
						}
					}
				}
			}
			if(CVehiclePool *vPool = CPools::GetVehiclePool()){
				for(int32 i = vPool->GetSize() - 1; i >= 0; --i){
					if(CVehicle *v = vPool->GetSlot(i)){
						// Never delete CTrain wagons initialized by CTrain::InitTrains()!
						if(v->IsTrain())
							continue;
						CWorld::Remove(v);
						delete v;
					}
				}
			}
		}
		EnsureMultiplayerRestartPoints();
		EnsureClaudeModelLoaded();
		if(!isStoryCoopHost &&
		   (CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() || CCutsceneMgr::HasLoaded())){
			if(CCutsceneMgr::IsRunning())
				CCutsceneMgr::FinishCutscene();
			CCutsceneMgr::DeleteCutsceneData();
		}
		if(!isStoryCoopHost || loadedStoryCoopSave){
			CGame::playingIntro = false;
			TheCamera.m_WideScreenOn = false;
			TheCamera.Fade(0.0f, FADE_IN);
			TheCamera.RestoreWithJumpCut();
			if(isStoryCoopHost && loadedStoryCoopSave && gActiveCoopMeta.isSyncedMirror){
				const std::string localName = gLocalPlayerName.empty() ? "HostVR" : gLocalPlayerName;
				coopsave::CoopPlayerProfileEntry myProf{};
				if(coopsave::FindCrewProfile(gActiveCoopMeta, localName, myProf))
					ApplyRestoredCoopCrewProfile(myProf);
			}
		}
		FrontEndMenuManager.m_bMenuActive = false;
		FrontEndMenuManager.m_bGameNotLoaded = false;
		CWorld::Players[0].MakePlayerSafe(false);
		// Ensure starting non-story multiplayer cash covers Pay'n'Spray ($1000) and Bomb Shops right away.
		if(!isStoryCoopHost && CWorld::Players[0].m_nMoney < 10000)
			CWorld::Players[0].m_nMoney = 10000;
	}else if(tempSpLoadSucceeded){
		TheCamera.m_WideScreenOn = false;
		TheCamera.Fade(0.0f, FADE_IN);
		TheCamera.RestoreWithJumpCut();
		FrontEndMenuManager.m_bMenuActive = false;
		FrontEndMenuManager.m_bGameNotLoaded = false;
		if(isQuickSnapRestore)
			ShowModeHudBanner("QUICK SNAPSHOT RESTORED!", 2200u, SOUND_CLOCK_TICK);
	}

	// 3. If entering Multiplayer, switch cleanly into MultiplayerClient and start/join session.
	bool ok = true;
	switch(req.kind){
	case SessionTransitionKind::HostListenServer:
		ok = HostSession(req.mode, req.arena, req.port);
		break;
	case SessionTransitionKind::JoinDirect:
		ok = JoinSession(req.hostIp, req.port);
		break;
	case SessionTransitionKind::JoinRoomCode:
		ok = JoinByRoomCode(req.roomCode);
		break;
	case SessionTransitionKind::ReturnToSinglePlayer:
		PushNetPager(tempSpLoadSucceeded
			? "RETURNED TO SINGLEPLAYER - PROGRESS RESTORED"
			: "RETURNED TO SINGLEPLAYER - WORLD RELOADED");
		ok = true;
		break;
	default:
		break;
	}
	QuestPda::ForceCloseAll();
	return ok;
}

UiSnapshot GetUiSnapshot()
{
	UiSnapshot out{};
	out.role = gRole;
	out.connected = gClient && gClient->GetState() == NetClientSession::State::Connected;
	out.statusText = gStatusText;
	out.directHostIp = gDirectHostIp;
	out.directPort = gDirectPort;
	out.selectedMode = gSelectedMode;
	out.selectedArena = gSelectedArena;
	out.selectedTraffic = gSelectedTraffic;
	out.selectedWanted = gSelectedWanted;
	out.selectedMaxWantedStars = gSelectedMaxWantedStars;
	EnsureMpConfigLoaded();
	EnsureFavoritesLoaded();
	out.selectedCheatsAllowed = gSelectedCheatsAllowed;
	out.selectedUnlockAllIslands = gSelectedUnlockAllIslands;
	out.selectedInviteOnly = gSelectedInviteOnly;
	out.lobbyPassword = gLobbyPassword;
	out.joinPassword = gJoinPassword;
	out.brokerIp = gBrokerIp;
	out.brokerPort = gBrokerPort;
	out.favoriteServers = gFavoriteServers;
	out.selectedStealthRuleset = gSelectedStealthRuleset;
	out.selectedFriendlyFire = gSelectedFriendlyFire;
	out.selectedMinPlayers = gSelectedMinPlayers;
	out.selectedTargetRounds = gSelectedTargetRounds;
	out.selectedKillLimit = gSelectedKillLimit;
	out.selectedTimeLimitMin = gSelectedTimeLimitMin;
	out.selectedObjectiveTarget = gSelectedObjectiveTarget;
	out.selectedRaceVehicleClass = gSelectedRaceVehicleClass;
	out.selectedRequireStrictEvenTeams = gSelectedRequireStrictEvenTeams;
	out.selectedVoice = gSelectedVoice;
	out.selectedVoiceInputMode = gSelectedVoiceInputMode;
	out.masterVoiceVolumePct = gMasterVoiceVolumePct;
	const uint32_t uiNowMs = SessionClockMs();
	out.localMicTransmitting = (gLocalMicSpeakingUntilMs != 0u && uiNowMs <= gLocalMicSpeakingUntilMs);
	out.localMicCaptureReady = NativeAudioOutput::IsMicCaptureActive();
	out.localPttHeld = gLocalPttHeld;
	out.showPlayerNameplates = gShowPlayerNameplates;
	if(gClient)
		out.localPlayerId = gClient->LocalPlayerId();
	out.objectiveSummary = GetObjectiveSummary();
	out.matchSummary = GetMatchSummary();
	out.soloArcadeMode = gSoloArcade.ActiveMode();
	out.soloArcadeMissionBlocked = IsSoloArcadeBlockedByStory();
	out.soloWaveArena = gSoloArcade.Config().waveArena;
	out.soloRaceArena = gSoloArcade.Config().raceArena;
	out.soloRaceVehicleClass = gSoloArcade.Config().raceVehicleClass;
	out.soloRaceLaps = gSoloArcade.Config().raceLaps;
	out.soloArcadeSummary = gSoloArcade.FormatSummary(uiNowMs);
	out.soloArcadeNotice = gSoloArcadeNotice;
	out.spAllIslandsUnlocked = IsSinglePlayerAllIslandsUnlocked();
	out.spHighStarEvasionDecay = WorldSession::singlePlayerHighStarEvasionDecay;
	out.quickSnapshotAvailable = HasQuickSnapshot();
	out.quickSnapshotLabel = GetQuickSnapshotLabel();
	out.spPingActive = HasLocalTacticalPing();
	if(out.spPingActive){
		if(CPlayerPed *lp = FindPlayerPed()){
			const CVector p = lp->GetPosition();
			out.spPingDistanceM = std::hypot(gSpPingPos.x - p.x, gSpPingPos.y - p.y);
		}
	}
	out.spAutoUnflipCar = WorldSession::singlePlayerAutoUnflipCar;
	out.comfortCurbDragRecovery = WorldSession::comfortCurbDragRecovery;
	out.localAvatarId = PlayerAvatarModel::GetCosmeticAvatarId();
	out.localAvatarName = PlayerAvatarModel::GetActiveDisplayName();
	out.avatarLockedByMode = (gRole != SessionRole::Offline && gClient &&
		gClient->GetState() == NetClientSession::State::Connected &&
		IsRoleLockedAvatarMode(gClient->ServerManifest().mode));
	out.targetJoinRoomCode = gTargetJoinRoomCode;
	out.arenaBoundaryWarning = gBoundaryWarning;
	out.lanServers = gLanScanner.Servers();

	if(gClient){
		if(gClient->GetState() == NetClientSession::State::Connected){
			out.selectedMode = gClient->ServerManifest().mode;
			out.selectedArena = gClient->ServerManifest().arena;
			out.selectedKillLimit = gClient->ServerManifest().matchKillLimit;
			out.selectedTimeLimitMin = static_cast<uint16_t>(std::max<uint16_t>(1u, gClient->ServerManifest().matchTimeLimitSec / 60u));
			out.selectedObjectiveTarget = gClient->ServerManifest().objectiveTargetValue;
			out.selectedRaceVehicleClass = gClient->ServerManifest().raceVehicleClass;
		}
		out.effectiveWantedStars = gClient->EffectiveWantedStars();
		out.localVehicleSeat = gClient->LocalVehicleSeat();
		out.localTeamId = gClient->LocalTeamId();
		out.syncedEntityCount = gClient->KnownEntities().size();
		out.waveState = gClient->CurrentWaveState();
		out.matchState = gClient->CurrentMatchState();
		out.coopActivityState = gClient->CurrentCoopActivityState();
		out.coopActivitySummary = FormatCoopActivitySummary(out.coopActivityState);
	}

	if(gHostCoordinator){
		out.roomCode = gHostCoordinator->RoomCode();
		out.activePlayers = static_cast<uint8_t>(gHostCoordinator->ConnectedPlayerCount());
		out.maxPlayers = gHostCoordinator->Manifest().maxPlayers;
		out.scoreboard = gHostCoordinator->GetScoreboard();
	}else if(gClient){
		out.roomCode = gClient->ServerRoomCode();
		out.maxPlayers = gClient->ServerManifest().maxPlayers;
		out.scoreboard = gClient->LastScoreboard();
		out.activePlayers = static_cast<uint8_t>(out.scoreboard.size());
	}else{
		out.maxPlayers = MaxPlayersForTier(LocalHostTier());
	}
	{
		for(const auto &row : out.scoreboard){
			UiSnapshot::PeerVoiceUiState pvs{};
			pvs.playerId = row.playerId;
			if(row.playerId == out.localPlayerId){
				pvs.speaking = out.localMicTransmitting;
				pvs.muted = (gSelectedVoice == VoiceChannelMode::Off);
				pvs.volumePct = gMasterVoiceVolumePct;
			}else{
				const auto pIt = gPeerVoicePrefs.find(row.playerId);
				if(pIt != gPeerVoicePrefs.end()){
					pvs.muted = pIt->second.muted;
					pvs.volumePct = pIt->second.volumePct;
				}
				if(row.playerId < kMaxVoiceSpeakerSlots){
					const uint32_t lastMs = gVoiceSlots[row.playerId].lastVoiceActiveMs.load(std::memory_order_relaxed);
					pvs.speaking = !pvs.muted && lastMs != 0u && (uiNowMs <= lastMs + 380u);
				}
			}
			out.peerVoiceStates.push_back(pvs);
		}
	}
	return out;
}

void Tick()
{
	if(!gCleanedStartupTempSave){
		gCleanedStartupTempSave = true;
		if(!gHasTempSinglePlayerSave)
			DeleteTempSinglePlayerSave();
	}

	const uint32_t nowMs = SessionClockMs();
	PollBackgroundNetwork();

	if(gDisconnectCountdownActive){
		const uint32_t elapsedMs = (nowMs >= gDisconnectCountdownStartMs)
			? (nowMs - gDisconnectCountdownStartMs)
			: 0u;
		if(elapsedMs >= 3000u){
			gDisconnectCountdownActive = false;
			gDisconnectCountdownLastSec = 0;
			RequestDisconnectToMainMenuOrSpWithReload();
		}else{
			const int secLeft = 3 - static_cast<int>(elapsedMs / 1000u);
			if(secLeft != gDisconnectCountdownLastSec){
				gDisconnectCountdownLastSec = secLeft;
				ShowDisconnectCountdownBanner(secLeft);
			}
		}
		return;
	}

	if(gPendingWanTransport){
		std::vector<TransportEvent> ignoredEvents;
		gPendingWanTransport->Poll(nowMs, ignoredEvents);
		RawDatagram raw{};
		while(gPendingWanTransport->PopInterceptedRawDatagram(raw))
			gBrokerClient.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
	}
	if(gBrokerClient.IsRunning()){
		gBrokerClient.Poll(nowMs);
		if(gHostCoordinator){
			RawDatagram raw{};
			while(gHostCoordinator->PopInterceptedRawDatagram(raw))
				gBrokerClient.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			RoomPunchHintInfo hint{};
			while(gBrokerClient.PopPunchHint(hint)){
				for(int p = 0; p < 3; ++p)
					gHostCoordinator->SendNatPunchTo(hint.clientPublicIp, hint.clientPublicPort);
			}
		}
		if(!gPendingBrokerLookupCode.empty()){
			const auto &res = gBrokerClient.LastLookupResult();
			if(res.received && NormalizeRoomCode(res.roomCode) == gPendingBrokerLookupCode){
				gPendingBrokerLookupCode.clear();
				gPendingBrokerLookupStartMs = 0u;
				if(res.found){
					// Prefer hostPublicPort (NAT-mapped port of the single-socket ENet host), falling back to local port.
					const uint16_t connectPort = res.hostPublicPort ? res.hostPublicPort : res.hostLocalGamePort;
					std::unique_ptr<INetTransport> punched = std::move(gPendingWanTransport);
					if(punched){
						for(int p = 0; p < 3; ++p)
							punched->SendRawPunchDatagram(res.hostPublicIp, connectPort);
					}
					const std::string resolvedCode = NormalizeRoomCode(res.roomCode);
					JoinSessionWithTransport(res.hostPublicIp, connectPort, std::move(punched));
					gWanRelayFallbackRoomCode = resolvedCode;
					gWanDirectConnectStartMs = nowMs;
					gWanRelayFallbackAttempted = false;
				}else{
					gPendingWanTransport.reset();
					gBrokerClient.ClearRawSender();
					gStatusText = "ROOM NOT FOUND ON BROKER";
				}
			}else if(gPendingBrokerLookupStartMs != 0u && nowMs >= gPendingBrokerLookupStartMs &&
			         (nowMs - gPendingBrokerLookupStartMs) >= 8000u){
				gPendingBrokerLookupCode.clear();
				gPendingBrokerLookupStartMs = 0u;
				gPendingWanTransport.reset();
				gBrokerClient.ClearRawSender();
				gStatusText = "BROKER LOOKUP TIMED OUT";
			}
		}
	}

	if(!gAvatarHooksInitialized){
		PlayerAvatarModel::InitializeHooks();
		gAvatarHooksInitialized = true;
	}

	if(gRole == SessionRole::Offline){
		PlayerAvatarModel::ClearModeForcedModel();
		CPlayerPed *spPed = FindPlayerPed();
		if(gSpAllIslandsUnlocked && gSpAllIslandsOwnerPed != nil && spPed != gSpAllIslandsOwnerPed){
			// World reloaded (New Game / Load Save): drop stale pool refs cleanly.
			gHiddenIslandBarrierBuildings.clear();
			gHiddenIslandBarrierObjects.clear();
			gSpSwappedBridgeBuildings.clear();
			gAllIslandsUnlockedApplied = false;
			gSpAllIslandsUnlocked = false;
			gSpAllIslandsOwnerPed = nil;
			gSpSavedIslandStatsValid = false;
		}
		if(gSpPassengerVehRef >= 0 || gWasLocalPassenger ||
		   gPassengerPhase != PassengerTransitionPhase::None ||
		   gLocalPassengerDoorOpenUntilMs != 0u || gPaxDragPostHoldPullerRef >= 0){
			StepLocalPassengerLifecycle(spPed, nowMs);
		}
		if(gSoloArcade.IsActive()){
			StepSoloArcade(spPed, nowMs);
		}
		if(spPed != nil && !FrontEndMenuManager.m_bGameNotLoaded && !CGame::playingIntro){
			StepSinglePlayerTacticalPingAndMapMarkers(spPed);
			StepSinglePlayerPropVfx(spPed, nowMs);
			StepSinglePlayerVehicleAutoUnflip(spPed, nowMs);
			PlayerAvatarModel::Tick(false);
		}
		return;
	}

	gLastNetPumpMonoMs = MonotonicClockMs();
	if(gHostCoordinator){
		gHostCoordinator->Step(nowMs);
		RawDatagram raw{};
		while(gHostCoordinator->PopInterceptedRawDatagram(raw))
			gBrokerClient.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
		RoomPunchHintInfo hint{};
		while(gBrokerClient.PopPunchHint(hint)){
			for(int p = 0; p < 3; ++p)
				gHostCoordinator->SendNatPunchTo(hint.clientPublicIp, hint.clientPublicPort);
		}
		if(!gBrokerIp.empty() && nowMs - gLastBrokerRegisterMs >= 5000u){
			gLastBrokerRegisterMs = nowMs;
			gBrokerClient.SetRawSender([](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
				return gHostCoordinator && gHostCoordinator->SendRawDatagram(ip, p, data, len);
			});
			gBrokerClient.SendRegister(
			gBrokerIp, gBrokerPort, gHostCoordinator->BuildDiscoveryBeacon(), gHostBrokerToken,
			/*publicListed=*/!gHostCoordinator->IsInviteOnly(),
			/*hasPassword=*/gHostCoordinator->HasLobbyPassword());
		}
	}

	if(!gClient)
		return;

	gClient->Step(nowMs);

	// Automatic reliable zero-trust relay fallback for strict symmetric NAT / CGNAT:
	// if direct WAN NAT-punched ENet handshake hasn't connected within 4.5 s, switch to BrokerRelayTransport!
	if(gRole == SessionRole::RemoteClient &&
	   gClient->GetState() == NetClientSession::State::Connecting &&
	   !gWanRelayFallbackAttempted && !gWanRelayFallbackRoomCode.empty() && !gBrokerIp.empty() &&
	   gWanDirectConnectStartMs != 0u && nowMs >= gWanDirectConnectStartMs &&
	   (nowMs - gWanDirectConnectStartMs) >= 4500u){
		const std::string fallbackCode = gWanRelayFallbackRoomCode;
		uint64_t slotTok = 0u;
		FillSecureRandom(reinterpret_cast<uint8_t *>(&slotTok), sizeof(slotTok), 0);
		if(slotTok == 0u) slotTok = 0x52454C4159000042ull;
		auto relayTx = CreateBrokerRelayTransport(gBrokerIp, gBrokerPort, fallbackCode, slotTok);
		std::fprintf(stderr, "[NetSession] Direct WAN NAT punch timed out -> switching to encrypted relay for room %s\n",
			fallbackCode.c_str());
		JoinSessionWithTransport(gBrokerIp, gBrokerPort, std::move(relayTx));
		gWanRelayFallbackAttempted = true;
		gStatusText = "RELAY CONNECTING " + fallbackCode;
		PushNetPager("NAT BLOCKED - USING ENCRYPTED RELAY");
		return;
	}

	if(gClient->GetState() == NetClientSession::State::Rejected){
		const char *why = RejectReasonName(gClient->LastRejectReason());
		std::fprintf(stderr, "[NetSession] Client rejected by server: %s\n", why);
		QuestPda::ForceCloseAll();
		if(NativeAudioOutput::IsMicCaptureActive())
			NativeAudioOutput::StopMicCapture();
		if(gVoiceMixRegistered){
			QuestAudio::SetVoiceMixCallback(nullptr);
			gVoiceMixRegistered = false;
		}
		gClient->Disconnect();
		gClient.reset();
		gStatusText = std::string("REJECTED: ") + why;
		gDisconnectBannerPrefix = gStatusText;
		PushNetPager(std::string("NET REJECTED - ") + why);
		gDisconnectCountdownActive = true;
		gDisconnectCountdownStartMs = nowMs;
		gDisconnectCountdownLastSec = 3;
		ShowDisconnectCountdownBanner(3);
		if(DMAudio.IsAudioInitialised())
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_FAIL, 0);
		return;
	}

	// If the Listen-Host's own loopback client ever gets disconnected (e.g. after a long OS pause),
	// automatically reconnect it to 127.0.0.1 instead of stranding the host at 0/N players.
	if(gRole == SessionRole::HostListenServer && gHostCoordinator &&
	   gClient->GetState() == NetClientSession::State::Disconnected){
		const uint16_t bp = gHostCoordinator->BoundPort();
		if(bp != 0u){
			std::fprintf(stderr, "[NetSession] Host loopback client dropped; reconnecting to 127.0.0.1:%u\n", unsigned(bp));
			gClient->Connect("127.0.0.1", bp);
		}
		return;
	}

	if(gRole == SessionRole::RemoteClient && gClient->WasUnexpectedlyDisconnected()){
		const RejectReason dcReason = gClient->LastRejectReason();
		std::fprintf(stderr, "[NetSession] Remote client unexpectedly disconnected (state=%d reason=%s)\n",
			int(gClient->GetState()), RejectReasonName(dcReason));
		QuestPda::ForceCloseAll();
		if(NativeAudioOutput::IsMicCaptureActive())
			NativeAudioOutput::StopMicCapture();
		if(gVoiceMixRegistered){
			QuestAudio::SetVoiceMixCallback(nullptr);
			gVoiceMixRegistered = false;
		}
		gClient->Disconnect();
		gClient.reset();
		if(dcReason != RejectReason::None){
			gStatusText = RejectReasonName(dcReason);
			gDisconnectBannerPrefix = gStatusText;
		}else{
			gStatusText = "DISCONNECTED FROM SERVER";
			gDisconnectBannerPrefix = "Disconnected from server";
		}
		gDisconnectCountdownActive = true;
		gDisconnectCountdownStartMs = nowMs;
		gDisconnectCountdownLastSec = 3;
		ShowDisconnectCountdownBanner(3);
		return;
	}

	if(gClient->GetState() != NetClientSession::State::Connected)
		return;

	const SessionManifest &srvManifest = gClient->ServerManifest();
	const uint8_t activeCount = gHostCoordinator
		? static_cast<uint8_t>(gHostCoordinator->ConnectedPlayerCount())
		: static_cast<uint8_t>(std::max<size_t>(1, gClient->KnownRemoteRigCount() + 1));
	const HostTier lowestTier = gHostCoordinator ? gHostCoordinator->LowestConnectedTier() : srvManifest.hostTier;
	const bool localAmbientAuth = IsLocalAmbientAuthority();
	// V3 Distributed World: every client runs native GTA III population/traffic according to srvManifest.traffic.
	ApplyMultiplayerWorldPolicies(true, srvManifest.traffic, lowestTier, activeCount);

	if(srvManifest.mode == GameModeId::FenTy1_DeathmatchStealth){
		gSelectedMode = GameModeId::FenTy0_Deathmatch;
		gSelectedStealthRuleset = true;
	}else if(srvManifest.mode == GameModeId::FenTy3_TeamDeathmatchStealth){
		gSelectedMode = GameModeId::FenTy2_TeamDeathmatch;
		gSelectedStealthRuleset = true;
	}else{
		gSelectedMode = srvManifest.mode;
		if(srvManifest.mode == GameModeId::FenTy0_Deathmatch ||
		   srvManifest.mode == GameModeId::FenTy2_TeamDeathmatch)
			gSelectedStealthRuleset = false;
	}
	if(gClient->MapVoteRotationSeq() != gLastAppliedMapVoteRotationSeq){
		gLastAppliedMapVoteRotationSeq = gClient->MapVoteRotationSeq();
		gLocalVotedMapOption = 0xFFu;
		gPickups.LoadArena(srvManifest.arena, IsStealthRadarMode(srvManifest.mode));
		gModeRoleIntroShown = false;
		gInitialArenaSpawnDone = false;
		char rotMsg[96]{};
		std::snprintf(rotMsg, sizeof(rotMsg), "NEXT MATCH: %s @ %s",
			GameModeDisplayName(srvManifest.mode), ArenaDisplayName(srvManifest.arena));
		PushNetPager(rotMsg);
		ShowModeHudBanner(rotMsg, 2800u, SOUND_PART_MISSION_COMPLETE);
	}
	if(!gClient->CurrentMapVoteState().active)
		gLocalVotedMapOption = 0xFFu;

	gSelectedMode = srvManifest.mode;
	gSelectedArena = srvManifest.arena;
	gSelectedTraffic = srvManifest.traffic;
	gSelectedWanted = srvManifest.wanted;
	gSelectedMaxWantedStars = std::clamp<uint8_t>(srvManifest.maxWantedStars, 1u, 6u);
	gSelectedCheatsAllowed = srvManifest.allowCheats;
	gSelectedUnlockAllIslands = srvManifest.unlockAllIslands;
	EnforceMultiplayerCheatPolicy(srvManifest.allowCheats);
	ApplyUnlockAllIslandsIfNeeded(srvManifest.unlockAllIslands);
	if(CRestart::NumberOfHospitalRestarts == 0 || CRestart::NumberOfPoliceRestarts == 0 ||
	   CRestart::bOverrideRestart || CRestart::OverrideHospitalLevel != LEVEL_GENERIC ||
	   CRestart::OverridePoliceStationLevel != LEVEL_GENERIC){
		EnsureMultiplayerRestartPoints();
	}
	gStatusText = (gRole == SessionRole::HostListenServer ? "HOSTING " : "CONNECTED ") + gClient->ServerRoomCode();

	// Ensure joining clients (and host if deferred) start on a safe, open-sky street position.
	CPlayerPed *localPed = FindPlayerPed();
	{
		// Wave Survival squad-vicinity death recovery: bypass GTA III's hospital fade entirely
		// and respawn right near alive squadmates after 2.2 s (skip if teamWiped!).
		if(srvManifest.mode == GameModeId::WaveSurvival && localPed != nil && gInitialArenaSpawnDone &&
		   !gClient->CurrentWaveState().teamWiped){
			const bool pedDeadOrWasted = localPed->DyingOrDead() || localPed->m_fHealth <= 0.0f ||
				CWorld::Players[CWorld::PlayerInFocus].m_WBState == WBSTATE_WASTED;
			if(pedDeadOrWasted && gWaveDeathRespawnAtMs == 0u){
				gWaveDeathRespawnAtMs = nowMs + 2200u;
				ShowModeHudBanner("DOWN! RESPAWNING NEAR SQUAD...", 2200u, SOUND_FRONTEND_FAIL);
			}
			if(gWaveDeathRespawnAtMs != 0u && nowMs >= gWaveDeathRespawnAtMs){
				gWaveDeathRespawnAtMs = 0u;
				if(gCompSpectateCamActive){
					gCompSpectateCamActive = false;
					gCompSpectateTargetPid = kInvalidPlayerId;
					TheCamera.RestoreWithJumpCut();
				}
				CWorld::Players[CWorld::PlayerInFocus].m_WBState = WBSTATE_PLAYING;
				localPed->m_fHealth = 100.0f;
				localPed->m_fArmour = 50.0f;
				localPed->SetPedState(PED_IDLE);
				localPed->bFadeOut = false;
				std::vector<Vec3> aliveSquad;
				for(const auto &rkv : gRemoteProxies){
					if((rkv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0)
						aliveSquad.push_back(rkv.second.lastSampled.rootPos);
				}
				const Vec3 squadSpot = SelectWaveSurvivalSquadSpawn(
					srvManifest.arena, gClient->LocalPlayerId(), aliveSquad, nowMs);
				TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(), &squadSpot, nullptr);
				GrantModeStarterLoadout(srvManifest.mode, gClient->LocalTeamId(), localPed, false);
				gClient->SendPlayerHealthSync(100u, 50u, true, false);
				ShowModeHudBanner("RESPAWNED NEAR SQUAD!", 2200u, SOUND_CLOCK_TICK);
			}
		}

		const uint8_t curWb = CWorld::Players[CWorld::PlayerInFocus].m_WBState;
		// Competitive VR Spectator Camera while dead/waiting to respawn in PvP & Wave Survival!
		const bool canCompSpectate = (IsPvpCombatMode(srvManifest.mode) || srvManifest.mode == GameModeId::WaveSurvival) &&
			gInitialArenaSpawnDone && localPed != nil &&
			(localPed->DyingOrDead() || localPed->m_fHealth <= 0.0f ||
			 curWb == WBSTATE_WASTED || gWaveDeathRespawnAtMs != 0u);
		if(canCompSpectate){
			std::vector<uint8_t> targets;
			const bool preferTeam = IsTeamGameMode(srvManifest.mode) && !IsCooperativeMode(srvManifest.mode);
			for(const auto &rkv : gRemoteProxies){
				if((rkv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) == 0)
					continue;
				if(preferTeam && (rkv.second.teamId % 2u) != (gClient->LocalTeamId() % 2u))
					continue;
				targets.push_back(rkv.first);
			}
			if(targets.empty()){
				for(const auto &rkv : gRemoteProxies){
					if((rkv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0)
						targets.push_back(rkv.first);
				}
			}
			std::sort(targets.begin(), targets.end());
			if(!targets.empty()){
				auto foundIt = std::find(targets.begin(), targets.end(), gCompSpectateTargetPid);
				if(foundIt == targets.end())
					gCompSpectateTargetPid = targets.front();
				if(targets.size() > 1u && nowMs - gLastCompSpectateSwitchMs >= 260u){
					if(CPad *pad = CPad::GetPad(0)){
						const bool prevBtn = pad->GetDPadLeftJustDown() || pad->GetLeftStickX() < -90;
						const bool nextBtn = pad->GetDPadRightJustDown() || pad->GetLeftStickX() > 90;
						if(prevBtn || nextBtn){
							auto it = std::find(targets.begin(), targets.end(), gCompSpectateTargetPid);
							size_t idx = (it != targets.end()) ? static_cast<size_t>(std::distance(targets.begin(), it)) : 0u;
							idx = nextBtn ? ((idx + 1u) % targets.size()) : ((idx + targets.size() - 1u) % targets.size());
							gCompSpectateTargetPid = targets[idx];
							gLastCompSpectateSwitchMs = nowMs;
						}
					}
				}
				if(auto tIt = gRemoteProxies.find(gCompSpectateTargetPid); tIt != gRemoteProxies.end()){
					const NetVrRigSnapshot &ts = tIt->second.lastSampled;
					const float fwdX = -std::sin(ts.bodyYawRad);
					const float fwdY = std::cos(ts.bodyYawRad);
					const CVector lookAt = ClampToSafeWorldSectorBounds({ ts.rootPos.x, ts.rootPos.y, ts.rootPos.z + 0.85f });
					const CVector camPos = ClampToSafeWorldSectorBounds({
						ts.rootPos.x - fwdX * 4.4f,
						ts.rootPos.y - fwdY * 4.4f,
						ts.rootPos.z + 2.3f
					});
					gCompSpectateCamActive = true;
					TheCamera.SetCamPositionForFixedMode(camPos, CVector(0.0f, 0.0f, 0.0f));
					TheCamera.TakeControlNoEntity(lookAt, JUMP_CUT, CAMCONTROL_SCRIPT);
				}
			}
		}else if(gCompSpectateCamActive){
			gCompSpectateCamActive = false;
			gCompSpectateTargetPid = kInvalidPlayerId;
			TheCamera.RestoreWithJumpCut();
		}

		if(gLastLocalWbState != WBSTATE_PLAYING && curWb == WBSTATE_PLAYING){
			ArmAllWantedPeerHolds(0u, nowMs);
			gLastAppliedWantedStars = 0;
			gOwnEarnedWantedStars = 0;
			gLocalWantedBorrowed = false;
			if(localPed != nil)
				DisengageLocalPolicePursuit(localPed);
			if(gLastReportedWantedStars != 0){
				gLastReportedWantedStars = 0;
				gClient->ReportLocalWantedLevel(0u);
			}
			// Non-PvP mid-round death (e.g. car explosion / fall) handling by mode:
			if(srvManifest.mode == GameModeId::WaveSurvival && localPed != nil){
				std::vector<Vec3> aliveSquad;
				for(const auto &rkv : gRemoteProxies){
					if((rkv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0)
						aliveSquad.push_back(rkv.second.lastSampled.rootPos);
				}
				const Vec3 squadSpot = SelectWaveSurvivalSquadSpawn(
					srvManifest.arena, gClient->LocalPlayerId(), aliveSquad, nowMs);
				TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(), &squadSpot, nullptr);
				GrantModeStarterLoadout(srvManifest.mode, gClient->LocalTeamId(), localPed, false);
				ShowModeHudBanner("RESPAWNED NEAR SQUAD!", 2200u, SOUND_CLOCK_TICK);
			}else if(srvManifest.mode == GameModeId::CopsAndCrooks &&
			   gClient->CurrentMatchState().phase == MatchPhase::Active &&
			   !gClient->CurrentObjectiveState().roundEnded &&
			   localPed != nil){
				const CVector lp = localPed->GetPosition();
				const ArenaBounds b = GetArenaBounds(srvManifest.arena);
				const float dist = (b.openWorld || b.useBox) ? 250.0f : std::clamp(b.radiusMeters * 0.85f, 75.0f, 250.0f);
				const float ang = static_cast<float>((nowMs / 17u + gClient->LocalPlayerId() * 97u) % 360u) * (3.14159265f / 180.0f);
				Vec3 hint{ lp.x + std::cos(ang) * dist, lp.y + std::sin(ang) * dist, lp.z };
				if(!b.openWorld && !b.ContainsXY(hint.x, hint.y, 24.0f))
					hint = { b.centerX + std::cos(ang) * (dist * 0.5f), b.centerY + std::sin(ang) * (dist * 0.5f), b.streetZ };
				TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(), &hint, nullptr);
				GrantModeStarterLoadout(srvManifest.mode, gClient->LocalTeamId(), localPed, false);
				ShowModeHudBanner("RESPAWNED ON FOOT (~250m)", 2200u, SOUND_CLOCK_TICK);
			}else if(IsPvpCombatMode(srvManifest.mode) && srvManifest.mode != GameModeId::GtaRace &&
			         srvManifest.mode != GameModeId::CopsAndCrooks && localPed != nil){
				std::vector<Vec3> aliveOthers;
				for(const auto &rkv : gRemoteProxies){
					if((rkv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0)
						aliveOthers.push_back(rkv.second.lastSampled.rootPos);
				}
				const Vec3 safeSpot = SelectBestFreeForAllSpawnSeed(
					srvManifest.arena, gClient->LocalPlayerId(), aliveOthers, nowMs, 35.0f);
				TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(), &safeSpot, nullptr);
				GrantModeStarterLoadout(srvManifest.mode, gClient->LocalTeamId(), localPed, false);
				ShowModeHudBanner("RESPAWNED - SPAWN PROTECTED (7s)", 2400u, SOUND_CLOCK_TICK);
			}
		}
		gLastLocalWbState = curWb;
	}
	const bool objectiveStateReady = !IsObjectiveGameMode(srvManifest.mode) ||
		(gClient->HasReceivedObjectiveState() &&
		 (srvManifest.mode != GameModeId::CopsAndCrooks ||
		  gClient->CurrentMatchState().phase == MatchPhase::WaitingForTeams ||
		  !gClient->CurrentObjectiveState().crewAssignments.empty()));
	if(!gInitialArenaSpawnDone && localPed != nil && objectiveStateReady){
		const bool isStoryCoopJoiner = (srvManifest.mode == GameModeId::StoryCoop && !gClient->IsLocalScriptLead());
		bool haveLeadAnchor = false;
		NetVrRigSnapshot leadAnchor{};
		if(isStoryCoopJoiner){
			const uint32_t sampleServerMs = gClient->EstimatedServerTimeMs(nowMs);
			const uint8_t leadPid = gClient->ScriptLeadPlayerId();
			if(leadPid != kInvalidPlayerId && leadPid != gClient->LocalPlayerId() &&
			   gClient->SampleRemoteRig(leadPid, sampleServerMs, leadAnchor)){
				haveLeadAnchor = true;
			}else{
				for(uint8_t pid = 0; pid < srvManifest.maxPlayers; ++pid){
					if(pid != gClient->LocalPlayerId() &&
					   gClient->SampleRemoteRig(pid, sampleServerMs, leadAnchor)){
						haveLeadAnchor = true;
						break;
					}
				}
			}
			if(!haveLeadAnchor){
				if(gStoryCoopSpawnWaitStartMs == 0u)
					gStoryCoopSpawnWaitStartMs = nowMs;
				// Wait briefly (up to 1.5 s) for the Host/Lead's rig pose so we spawn beside them
				// rather than falling back to Luigi's Club!
				if(nowMs >= gStoryCoopSpawnWaitStartMs && (nowMs - gStoryCoopSpawnWaitStartMs) < 1500u){
					haveLeadAnchor = false;
				}
			}
		}
		const bool readyToSpawnNow = !isStoryCoopJoiner || haveLeadAnchor ||
			(gStoryCoopSpawnWaitStartMs != 0u && nowMs >= gStoryCoopSpawnWaitStartMs &&
			 (nowMs - gStoryCoopSpawnWaitStartMs) >= 1500u);
		if(readyToSpawnNow){
			const TrafficDensityMode effTraffic = srvManifest.traffic;
			if(effTraffic == TrafficDensityMode::Off){
				PruneExistingAmbientWorld(srvManifest.arena, effTraffic, srvManifest.wanted, lowestTier, activeCount, true);
			}
			if(isStoryCoopJoiner && haveLeadAnchor){
				SpawnLocalPlayerNearCoopLead(gClient->LocalPlayerId(), leadAnchor.rootPos, leadAnchor.bodyYawRad);
			}else{
				SpawnLocalPlayerForMode(srvManifest.mode, srvManifest.arena, gClient->LocalPlayerId(), gClient->LocalTeamId());
			}
			gStarterLoadoutApplied = true;
			if(effTraffic == TrafficDensityMode::Off || srvManifest.wanted == WantedPolicy::Disabled){
				PruneExistingAmbientWorld(srvManifest.arena, effTraffic, srvManifest.wanted, lowestTier, activeCount, true);
			}
			RecordPrunedAmbientPolicy(srvManifest.arena, effTraffic, srvManifest.wanted, lowestTier, activeCount);
			gInitialArenaSpawnDone = true;
			gLastNotifiedMatchRound = gClient->CurrentMatchState().roundNumber;
			gLastNotifiedMatchPhase = gClient->CurrentMatchState().phase;
			if(IsObjectiveGameMode(srvManifest.mode))
				gLastNotifiedObjectiveRound = gClient->CurrentObjectiveState().roundNumber;
			gLastBoundaryTeleportMs = nowMs;
		}
	}
	if(gInitialArenaSpawnDone && !gStarterLoadoutApplied && localPed != nil){
		gStarterLoadoutApplied = true;
		GrantModeStarterLoadout(srvManifest.mode, gClient->LocalTeamId(), localPed, true);
	}

	// Re-prune pre-existing ambient world whenever traffic/wanted/arena policy disables traffic or cops.
	const TrafficDensityMode effTraffic = srvManifest.traffic;
	const bool policyChanged = !gLastPrunedPolicyValid ||
		gLastPrunedTraffic != effTraffic ||
		gLastPrunedWanted != srvManifest.wanted ||
		gLastPrunedArena != srvManifest.arena;
	if(gInitialArenaSpawnDone && policyChanged){
		if(effTraffic == TrafficDensityMode::Off || srvManifest.wanted == WantedPolicy::Disabled)
			PruneExistingAmbientWorld(srvManifest.arena, effTraffic, srvManifest.wanted, lowestTier, activeCount, false);
		RecordPrunedAmbientPolicy(srvManifest.arena, effTraffic, srvManifest.wanted, lowestTier, activeCount);
	}
	if(effTraffic == TrafficDensityMode::Off){
		ScrubUnsyncedClientEntities();
	}

	// Suppress ambient gang hostility (Cartel, Mafia, Triads, Diablos, Yakuza, Yardies, Hoods) against
	// players in all non-Co-op Sandbox/Story modes so story/Claude gang grudges never interfere with competitive modes.
	{
		const bool suppressGangs = (srvManifest.mode != GameModeId::FreeRoamCoop && srvManifest.mode != GameModeId::StoryCoop);
		if(suppressGangs){
			if(!gGangHostilitySuppressed || (nowMs - gLastGangNeutralizeMs >= 300u)){
				constexpr uint32 kAllPlayerFlags =
					PED_FLAG_PLAYER1 | PED_FLAG_PLAYER2 | PED_FLAG_PLAYER3 | PED_FLAG_PLAYER4;
				for(int pt = PEDTYPE_GANG1; pt <= PEDTYPE_GANG9; ++pt)
					CPedType::RemoveThreat(pt, kAllPlayerFlags);
				if(CPedPool *pPool = CPools::GetPedPool()){
					const int size = pPool->GetSize();
					for(int i = 0; i < size; ++i){
						CPed *p = pPool->GetSlot(i);
						if(p == nil || p == localPed || p->DyingOrDead())
							continue;
						if(p->m_nPedType < PEDTYPE_GANG1 || p->m_nPedType > PEDTYPE_GANG9)
							continue;
						// Preserve Wave Survival mission-scripted enemies.
						if(srvManifest.mode == GameModeId::WaveSurvival && p->CharCreatedBy == MISSION_CHAR)
							continue;
						p->m_fearFlags &= ~kAllPlayerFlags;
						const bool targetingPlayer =
							(p->m_threatEntity == localPed) ||
							(p->m_pedInObjective == localPed) ||
							(p->m_pPointGunAt == localPed);
						if(targetingPlayer){
							p->m_threatEntity = nil;
							p->ClearPointGunAt();
							p->ClearObjective();
							p->SetWanderPath(CGeneral::GetRandomNumber() & 7);
						}
					}
				}
				gGangHostilitySuppressed = true;
				gLastGangNeutralizeMs = nowMs;
			}
		}else if(gGangHostilitySuppressed){
			CPedType::LoadPedData();
			gGangHostilitySuppressed = false;
		}
	}

	// Enforce FEM_MA soft warning & safe street-level arena boundary pullback on local player.
	if(localPed != nil){
		CVehicle *paxVeh = nil;
		const bool isPax = GetLocalPassengerVehicleAndSeat(&paxVeh, nullptr);
		const CVector lp = (localPed->InVehicle() && localPed->m_pMyVehicle != nil)
			? localPed->m_pMyVehicle->GetPosition()
			: ((isPax && paxVeh != nil) ? paxVeh->GetPosition() : localPed->GetPosition());
		const auto boundRes = EvaluateArenaBoundary(srvManifest.arena, { lp.x, lp.y, lp.z });
		gBoundaryWarning = boundRes.warningActive;
		if(!boundRes.inside && (nowMs - gLastBoundaryTeleportMs >= 1000u)){
			gLastBoundaryTeleportMs = nowMs;
			if(isPax){
				// If an AI-driven car still crosses past the arena boundary, cleanly exit at the
				// boundary edge rather than riding out of bounds and teleporting back later.
				const ManagedNetEntity *me = gClient->FindEntity(gClient->LocalVehicleId());
				const bool aiDriven = (me == nullptr || me->seatOccupants[0] == kInvalidPlayerId);
				const ArenaBounds b = GetArenaBounds(srvManifest.arena);
				if(aiDriven && !b.openWorld && b.SignedDistanceToEdgeXY(lp.x, lp.y) < -4.0f && !IsLocalPassengerTransitioning()){
					RequestLeavePassengerSeat();
					PushNetPager("AI DRIVER AT ARENA EDGE - EXITING");
				}
			}else{
				const ArenaBounds b = GetArenaBounds(srvManifest.arena);
				Vec3 inwardHint{ b.centerX, b.centerY, b.streetZ };
				if(!b.openWorld){
					if(b.useBox){
						inwardHint.x = std::clamp(lp.x, b.minX + 22.0f, b.maxX - 22.0f);
						inwardHint.y = std::clamp(lp.y, b.minY + 22.0f, b.maxY - 22.0f);
						inwardHint.z = lp.z;
					}else{
						const float dx = lp.x - b.centerX;
						const float dy = lp.y - b.centerY;
						const float dist = std::sqrt(dx * dx + dy * dy);
						if(dist > 1e-4f){
							const float safeR = b.radiusMeters * 0.88f;
							inwardHint.x = b.centerX + (dx / dist) * safeR;
							inwardHint.y = b.centerY + (dy / dist) * safeR;
							inwardHint.z = lp.z;
						}
					}
				}
				const bool pulledInCar =
					localPed->bInVehicle && localPed->m_pMyVehicle != nil &&
					localPed->m_pMyVehicle->pDriver == localPed &&
					PullDrivenVehicleBackInsideArena(localPed, localPed->m_pMyVehicle, srvManifest.arena, inwardHint);
				if(!pulledInCar){
					const float inwardYaw = std::atan2(-(b.centerX - inwardHint.x), b.centerY - inwardHint.y);
					TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(), &inwardHint, &inwardYaw);
					TheCamera.RestoreWithJumpCut();
				}
				PushNetPager("RETURNED TO ARENA STREET");
			}
		}
	}

	// Publish local 6DoF VR rig snapshot at device-tier tick rate (20 Hz Quest 3-4p, 30 Hz default).
	const uint32_t intervalMs = 1000u / RecommendedSnapshotHz(srvManifest.hostTier, activeCount);
	if(nowMs - gLastRigSendMs >= intervalMs){
		gLastRigSendMs = nowMs;
		gClient->SendVrRigSnapshot(SampleLocalPlayerRig());
	}

	// Publish victim-authoritative local player health/armour/alive/invulnerable state on change or 2 Hz heartbeat.
	if(localPed != nil){
		const bool aliveNow = !localPed->DyingOrDead() && localPed->m_fHealth > 0.0f;
		const uint8_t hpNow = aliveNow ? static_cast<uint8_t>(std::clamp(localPed->m_fHealth, 0.0f, 255.0f)) : 0u;
		const uint8_t armNow = static_cast<uint8_t>(std::clamp(localPed->m_fArmour, 0.0f, 255.0f));
		const bool invulnNow = srvManifest.allowCheats && IsLocalPlayerInvulnerable(localPed);
		const bool changed = (hpNow != gLastSentLocalHp) || (armNow != gLastSentLocalArmour) ||
		                     (aliveNow != gLastSentLocalAlive) || (invulnNow != gLastSentLocalInvuln);
		if(changed || (nowMs - gLastLocalHealthSyncMs >= 500u)){
			uint16_t deathAnim = 0xFFFFu;
			if(!aliveNow){
				NetPedAnimLayer deadLayer{};
				anim_sync::CapturePrimaryPlayerBodyAnim(localPed, deadLayer);
				if(deadLayer.Valid())
					deathAnim = deadLayer.animId;
			}
			gClient->SendPlayerHealthSync(hpNow, armNow, aliveNow, invulnNow, deathAnim);
			// Phase V3-10: Drop currently equipped weapon as a shared timed pickup when dying.
			if(gLastSentLocalAlive && !aliveNow){
				if(CWeapon *wep = localPed->GetWeapon()){
					const eWeaponType wt = wep->m_eWeaponType;
					if(wt >= WEAPONTYPE_BASEBALLBAT && wt <= WEAPONTYPE_FLAMETHROWER && wep->m_nAmmoTotal > 0){
						const int32 wModel = CPickups::ModelForWeapon(wt);
						if(wModel > 0){
							const CVector dp = localPed->GetPosition();
							gClient->SendPickupTaken(
								SharedPickupKind::DroppedWeapon,
								{ dp.x, dp.y, dp.z + 0.35f },
								0xFFu,
								static_cast<uint16_t>(wModel),
								static_cast<uint16_t>(std::min<uint32>(wep->m_nAmmoTotal, 250u)));
						}
					}
				}
			}
			gLastSentLocalHp = hpNow;
			gLastSentLocalArmour = armNow;
			gLastSentLocalAlive = aliveNow;
			gLastSentLocalInvuln = invulnNow;
			gLastLocalHealthSyncMs = nowMs;
		}
	}

	// Drain incoming victim-authoritative player health & spawn-shield notifications.
	PlayerHealthNotification hpEv{};
	while(gClient->PopPlayerHealthEvent(hpEv)){
		if(hpEv.playerId == gClient->LocalPlayerId()){
			if(hpEv.spawnProtected && hpEv.shieldRemainingSec > 0u){
				const bool wasShielded = (nowMs < gLocalSpawnProtectedUntilMs);
				gLocalSpawnProtectedUntilMs = nowMs + static_cast<uint32_t>(hpEv.shieldRemainingSec) * 1000u;
				if(!wasShielded && localPed != nil)
					gLocalSpawnShieldFloorHp = std::max(100.0f, localPed->m_fHealth);
			}else{
				gLocalSpawnProtectedUntilMs = 0u;
			}
			continue;
		}
		auto &rp = gRemoteProxies[hpEv.playerId];
		rp.playerId = hpEv.playerId;
		rp.syncedHealth = hpEv.health;
		rp.syncedArmour = hpEv.armour;
		rp.syncedAlive = hpEv.alive;
		rp.syncedInvulnerable = hpEv.invulnerable;
		rp.syncedSpawnProtected = hpEv.spawnProtected;
		rp.syncedShieldRemSec = hpEv.shieldRemainingSec;
		rp.syncedDeathAnimId = hpEv.deathAnimId;
		rp.hasSyncedHealth = true;
	}

	// Enforce replicated 7 s spawn shield locally (blocks local NPC/explosion/car damage + live HUD countdown).
	if(localPed != nil && !localPed->DyingOrDead() && nowMs < gLocalSpawnProtectedUntilMs){
		localPed->bBulletProof = true;
		localPed->bFireProof = true;
		localPed->bExplosionProof = true;
		localPed->bCollisionProof = true;
		localPed->bMeleeProof = true;
		if(localPed->m_fHealth < gLocalSpawnShieldFloorHp)
			localPed->m_fHealth = gLocalSpawnShieldFloorHp;
		gLocalSpawnShieldApplied = true;
		const uint8_t remSec = static_cast<uint8_t>(std::min<uint32_t>(255u, (gLocalSpawnProtectedUntilMs - nowMs + 999u) / 1000u));
		if(remSec != gLastShieldHudSec && remSec > 0u){
			gLastShieldHudSec = remSec;
			char smsg[64];
			std::snprintf(smsg, sizeof(smsg), "SPAWN SHIELD ACTIVE: %us", unsigned(remSec));
			ShowPersistentModeHudTip(smsg, nowMs, 300u);
		}
	}else if(gLocalSpawnShieldApplied){
		if(localPed != nil && localPed->m_bCanBeDamaged){
			localPed->bBulletProof = false;
			localPed->bFireProof = false;
			localPed->bExplosionProof = false;
			localPed->bCollisionProof = false;
			localPed->bMeleeProof = false;
		}
		gLocalSpawnShieldApplied = false;
		gLastShieldHudSec = 0u;
	}

	// Handle incoming damage & respawn notifications (respecting local invulnerability when cheats are allowed).
	const auto &dmgEvents = gClient->ReceivedDamageEvents();
	while(gProcessedDamageEvents < dmgEvents.size()){
		const DamageOutcome &d = dmgEvents[gProcessedDamageEvents++];
		if(d.targetId == gClient->LocalPlayerId() && localPed != nil){
			if(srvManifest.allowCheats && IsLocalPlayerInvulnerable(localPed))
				continue;
			if(d.killed){
				localPed->m_fHealth = 100.0f;
				localPed->m_fArmour = 0.0f;
				Vec3 respawnTarget = d.respawnPos;
				float respawnYaw = localPed->m_fRotationCur;
				bool useYaw = false;
				if(IsCooperativeMode(srvManifest.mode) && srvManifest.mode != GameModeId::WaveSurvival &&
				   CRestart::NumberOfHospitalRestarts > 0){
					CVector hospPos{};
					float hospDeg = 0.0f;
					CRestart::FindClosestHospitalRestartPoint(localPed->GetPosition(), &hospPos, &hospDeg);
					respawnTarget = { hospPos.x, hospPos.y, hospPos.z };
					respawnYaw = DEGTORAD(hospDeg);
					useYaw = true;
				}
				TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(),
					&respawnTarget, useYaw ? &respawnYaw : nullptr);
				// Never spawn extra crew vehicles on mid-round respawn in Cops 'n' Crooks!
				const bool spawnVehOnRespawn = (srvManifest.mode == GameModeId::GtaRace);
				GrantModeStarterLoadout(srvManifest.mode, gClient->LocalTeamId(), localPed, spawnVehOnRespawn);
				PruneExistingAmbientWorld(srvManifest.arena, srvManifest.traffic, srvManifest.wanted, lowestTier, activeCount, true);
				char msg[112];
				if(srvManifest.mode == GameModeId::WaveSurvival){
					std::snprintf(msg, sizeof(msg), "DOWNED - RESPAWNED NEAR SQUAD (7s SHIELD)");
				}else if(srvManifest.mode == GameModeId::CopsAndCrooks){
					std::snprintf(msg, sizeof(msg), d.headshot
						? "ELIMINATED BY P%u (HEADSHOT) - RESPAWNED ON FOOT (~250m)"
						: "ELIMINATED BY P%u - RESPAWNED ON FOOT (~250m)", unsigned(d.shooterId));
				}else{
					std::snprintf(msg, sizeof(msg), d.headshot
						? "ELIMINATED BY P%u (HEADSHOT) - 7s SPAWN PROTECTION"
						: "ELIMINATED BY P%u - 7s SPAWN PROTECTION", unsigned(d.shooterId));
				}
				PushNetPager(msg);
				ShowModeHudBanner(msg, 2400u, SOUND_FRONTEND_FAIL);
			}else{
				localPed->m_fHealth = static_cast<float>(d.remainingHealth);
				localPed->m_fArmour = static_cast<float>(d.remainingArmour);
				gLastSentLocalHp = d.remainingHealth;
				gLastSentLocalArmour = d.remainingArmour;
				if(localPed->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised())
					DMAudio.PlayOneShot(localPed->m_audioEntityId, SOUND_PED_BULLET_HIT, 1.0f);
				const CVector hp = localPed->GetPosition();
				CParticle::AddParticle(PARTICLE_BLOOD_SMALL, CVector(hp.x, hp.y, hp.z + 0.25f), CVector(0.0f, 0.0f, 0.08f));
			}
		}else if(d.shooterId == gClient->LocalPlayerId()){
			if(d.killed){
				char msg[96];
				std::snprintf(msg, sizeof(msg), d.headshot
					? "ELIMINATED P%u (+150 HEADSHOT)"
					: "ELIMINATED P%u (+100)", unsigned(d.targetId));
				PushNetPager(msg);
				ShowModeHudBanner(msg, 2200u, SOUND_PART_MISSION_COMPLETE);
			}else{
				// Instant shooter hit-confirm feedback (blood burst + hit audio on struck remote player).
				if(auto rIt = gRemoteProxies.find(d.targetId); rIt != gRemoteProxies.end()){
					const Vec3 &tp = rIt->second.lastSampled.rootPos;
					CParticle::AddParticle(PARTICLE_BLOOD_SMALL, CVector(tp.x, tp.y, tp.z + 0.25f), CVector(0.0f, 0.0f, 0.08f));
					if(CPedPool *pp = CPools::GetPedPool()){
						if(CPed *rped = (rIt->second.pedPoolRef >= 0) ? pp->GetAt(rIt->second.pedPoolRef) : nil){
							if(rped->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised())
								DMAudio.PlayOneShot(rped->m_audioEntityId, SOUND_PED_HIT, 1.0f);
						}
					}
				}
			}
		}else if(d.killed){
			char msg[96];
			std::snprintf(msg, sizeof(msg), d.headshot
				? "P%u HEADSHOTTED P%u"
				: "P%u ELIMINATED P%u", unsigned(d.shooterId), unsigned(d.targetId));
			ShowModeHudBanner(msg, 1800u, -1);
		}
	}

	StepDistributedAmbientWorld(nowMs);
	SyncWorldEntitiesAndPassengers(nowMs);
	StepStoryCoopRuntime(nowMs);

	// Keep the local player's first-person & third-person body model matched to their role/team
	// in Cops 'n' Crooks / Team modes, or to their synced custom cosmetic avatar in Free Roam / FFA.
	if(IsRoleLockedAvatarMode(srvManifest.mode)){
		const uint8_t bossPid = (srvManifest.mode == GameModeId::CopsAndCrooks)
			? gClient->CurrentObjectiveState().bossPlayerId : kInvalidPlayerId;
		const uint8_t captainPid = (srvManifest.mode == GameModeId::CopsAndCrooks)
			? gClient->CurrentObjectiveState().captainPlayerId : kInvalidPlayerId;
		const int32 localModeModel = ResolveAvatarModelForMode(
			srvManifest.mode, gClient->LocalPlayerId(), gClient->LocalTeamId(),
			bossPid, captainPid, 0u);
		if(localModeModel == MI_SPECIAL01){
			PlayerAvatarModel::SetModeForcedModel(MI_GANG01, "frankie");
		}else{
			PlayerAvatarModel::SetModeForcedModel(localModeModel);
		}
	}else{
		PlayerAvatarModel::ClearModeForcedModel();
		const uint16_t curAvatar = PlayerAvatarModel::GetCosmeticAvatarId();
		if(gLastSentAvatarId != curAvatar){
			if(gClient->SendPlayerAvatarSync(curAvatar))
				gLastSentAvatarId = curAvatar;
		}
	}
	PlayerAvatarModel::Tick(true);

	// Reconcile remote VR player proxies (Claude model 0 + held weapons + seated/on-foot + full 6DoF VrBodyIK).
	CVehiclePool *vPool = CPools::GetVehiclePool();
	auto findVehicleByNetId = [&](uint16_t netVehId) -> CVehicle * {
		return FindSyncedVehicleByNetId(netVehId);
	};

	const float dtSec = std::clamp(CTimer::GetTimeStepInSeconds(), 0.001f, 0.05f);
	const uint32_t renderServerMs = gClient->EstimatedServerTimeMs(nowMs);
	const Vec3 viewerPos = localPed != nil
		? Vec3{ localPed->GetPosition().x, localPed->GetPosition().y, localPed->GetPosition().z }
		: Vec3{};
	for(uint8_t pid = 0; pid < srvManifest.maxPlayers; ++pid){
		if(pid == gClient->LocalPlayerId())
			continue;
		NetVrRigSnapshot sampled{};
		if(!gClient->SampleRemoteRig(pid, renderServerMs, sampled))
			continue;

		auto &proxy = gRemoteProxies[pid];
		proxy.playerId = pid;
		uint8_t resolvedTeamId = IsCooperativeMode(srvManifest.mode)
			? 0u
			: (IsTeamGameMode(srvManifest.mode) ? static_cast<uint8_t>(pid % 2u) : pid);
		if(!IsCooperativeMode(srvManifest.mode) && IsTeamGameMode(srvManifest.mode)){
			for(const auto &se : gClient->LastScoreboard()){
				if(se.playerId == pid){
					resolvedTeamId = se.teamId;
					break;
				}
			}
		}
		proxy.teamId = resolvedTeamId;
		proxy.lastSeenMs = nowMs;
		proxy.lastSampled = sampled;

		CPed *proxyPed = ResolveAvatarProxyPed(proxy);
		const float rdx = sampled.rootPos.x - viewerPos.x;
		const float rdy = sampled.rootPos.y - viewerPos.y;
		const float remoteDistSq = rdx * rdx + rdy * rdy;
		const bool farAwayAvatar = (proxyPed != nil)
			? (remoteDistSq > 240.0f * 240.0f)
			: (remoteDistSq > 220.0f * 220.0f);
		const uint16_t remoteAvatarId = gClient->GetPlayerAvatarId(pid);
		const int32 desiredModel = ResolveAvatarModelForMode(
			srvManifest.mode, pid, proxy.teamId,
			(srvManifest.mode == GameModeId::CopsAndCrooks) ? gClient->CurrentObjectiveState().bossPlayerId : kInvalidPlayerId,
			(srvManifest.mode == GameModeId::CopsAndCrooks) ? gClient->CurrentObjectiveState().captainPlayerId : kInvalidPlayerId,
			remoteAvatarId);
		const bool avatarChanged = (!IsRoleLockedAvatarMode(srvManifest.mode) && proxy.spawnedAvatarId != remoteAvatarId);
		const bool modelChanged = (proxyPed != nil && ((proxy.spawnedModelId >= 0 && proxy.spawnedModelId != desiredModel) || avatarChanged));
		if(proxyPed != nil && (farAwayAvatar || modelChanged || proxyPed->DyingOrDead() || proxyPed->m_rwObject == nil || SafeGetClump(proxyPed) == nil)){
			ClearProxyLeftWeapon(proxyPed, proxy.leftWeaponAtomic, proxy.equippedLeftWeaponType);
			VrBodyIK::UnregisterRemoteRig(proxyPed);
			if(proxy.radarBlip != 0){
				CRadar::ClearBlip(proxy.radarBlip);
				proxy.radarBlip = 0;
				proxy.radarBlipColor = -1;
				proxy.radarBlipVisible = false;
			}
			CWorld::Remove(proxyPed);
			delete proxyPed;
			proxyPed = nil;
			proxy.pedPoolRef = -1;
			proxy.spawnedModelId = -1;
			proxy.spawnedAvatarId = 0;
			proxy.lastAnimId = -1;
			proxy.equippedWeaponType = WEAPONTYPE_UNARMED;
		}
		if(farAwayAvatar)
			continue;
		if(proxyPed == nil){
			proxyPed = SpawnRemotePlayerAvatar(sampled.rootPos, desiredModel);
			proxy.pedPoolRef = (proxyPed != nil) ? CPools::GetPedRef(proxyPed) : -1;
			proxy.spawnedModelId = (proxyPed != nil) ? desiredModel : -1;
			proxy.spawnedAvatarId = (proxyPed != nil) ? remoteAvatarId : 0;
			proxy.lastAnimId = -1;
			proxy.equippedWeaponType = WEAPONTYPE_UNARMED;
			proxy.equippedLeftWeaponType = WEAPONTYPE_UNARMED;
			proxy.leftWeaponAtomic = nil;
		}

		if(proxyPed != nil){
			const bool alive = (sampled.postureFlags & VR_POSTURE_ALIVE) != 0;
			const auto bodyMode = static_cast<NetPlayerBodyAnimMode>(sampled.weaponAimMode);
			const bool carTransition =
				bodyMode == NetPlayerBodyAnimMode::EnteringCar ||
				bodyMode == NetPlayerBodyAnimMode::ExitingCar ||
				bodyMode == NetPlayerBodyAnimMode::Carjacking;
			const bool fullBodyOverride = !alive ||
				bodyMode == NetPlayerBodyAnimMode::Knockdown ||
				bodyMode == NetPlayerBodyAnimMode::GetUp ||
				bodyMode == NetPlayerBodyAnimMode::Dead ||
				carTransition;
			uint8_t explicitAnim = 0;
			if(!alive || bodyMode == NetPlayerBodyAnimMode::Dead)
				explicitAnim = static_cast<uint8_t>(NetPedAnimState::Dead);
			else if(bodyMode == NetPlayerBodyAnimMode::Knockdown)
				explicitAnim = static_cast<uint8_t>(NetPedAnimState::Knockdown);
			else if(bodyMode == NetPlayerBodyAnimMode::GetUp)
				explicitAnim = static_cast<uint8_t>(NetPedAnimState::GetUp);
			else if(bodyMode == NetPlayerBodyAnimMode::EnteringCar)
				explicitAnim = static_cast<uint8_t>(NetPedAnimState::EnteringCar);
			else if(bodyMode == NetPlayerBodyAnimMode::ExitingCar)
				explicitAnim = static_cast<uint8_t>(NetPedAnimState::ExitingCar);
			else if(bodyMode == NetPlayerBodyAnimMode::Carjacking)
				explicitAnim = static_cast<uint8_t>(NetPedAnimState::Carjacking);

			SyncProxyHeldWeapon(proxyPed, proxy.equippedWeaponType,
				proxy.equippedLeftWeaponType, proxy.leftWeaponAtomic, sampled);
			proxyPed->m_fHealth = proxy.hasSyncedHealth
				? static_cast<float>(std::max<uint8_t>(1u, proxy.syncedHealth))
				: 100.0f;
			proxyPed->m_fArmour = proxy.hasSyncedHealth ? static_cast<float>(proxy.syncedArmour) : 0.0f;
			proxyPed->bRespondsToThreats = false;

			CVehicle *transitionVeh = (carTransition && sampled.vehicleNetId != kInvalidEntityId)
				? findVehicleByNetId(sampled.vehicleNetId)
				: nil;
			if(transitionVeh != nil && transitionVeh->IsCar()){
				if(sampled.vehicleSeat >= 1u && sampled.vehicleSeat <= 3u){
					OpenVehicleDoorForSeat(transitionVeh, sampled.vehicleSeat, 1.0f);
				}else{
					const uint8_t aid = sampled.bodyAnim.animId;
					const bool rhsDoor =
						aid == static_cast<uint8_t>(ANIM_STD_CAR_OPEN_DOOR_RHS) ||
						aid == static_cast<uint8_t>(ANIM_STD_CAR_GET_IN_RHS) ||
						aid == static_cast<uint8_t>(ANIM_STD_CAR_GET_IN_LO_RHS) ||
						aid == static_cast<uint8_t>(ANIM_STD_GETOUT_RHS) ||
						aid == static_cast<uint8_t>(ANIM_STD_GETOUT_LO_RHS) ||
						aid == static_cast<uint8_t>(ANIM_STD_CAR_PULL_OUT_PED_RHS) ||
						aid == static_cast<uint8_t>(ANIM_STD_CAR_PULL_OUT_PED_LO_RHS);
					static_cast<CAutomobile *>(transitionVeh)->OpenDoor(
						rhsDoor ? CAR_DOOR_RF : CAR_DOOR_LF,
						rhsDoor ? DOOR_FRONT_RIGHT : DOOR_FRONT_LEFT,
						1.0f);
				}
			}

			NetVrRigSnapshot ikRig = sampled;
			CVehicle *seatVeh = (sampled.inVehicle && !carTransition) ? findVehicleByNetId(sampled.vehicleNetId) : nil;
			if(sampled.inVehicle && !carTransition && seatVeh == nil && vPool != nil){
				// Only fall back to a vehicle that explicitly lists `pid` in seatOccupants, or an owned
				// vehicle right at `sampled.rootPos` (<= 6 m) — NEVER teleport the remote driver into a
				// random distant ambient traffic car that happens to share `ownerPlayerId == pid`!
				float bestOwnedDistSq = 6.0f * 6.0f;
				CVehicle *nearestOwnedVeh = nil;
				for(const auto &ekv : gClient->KnownEntities()){
					const ManagedNetEntity &me = ekv.second;
					if(me.kind != NetEntityKind::Vehicle) continue;
					bool explicitlySeated = false;
					for(uint8_t s = 0; s < 4; ++s){
						if(me.seatOccupants[s] == pid){ explicitlySeated = true; break; }
					}
					if(explicitlySeated){
						seatVeh = findVehicleByNetId(me.entityId);
						if(seatVeh != nil) break;
					}else if(me.ownerPlayerId == pid){
						if(CVehicle *cand = findVehicleByNetId(me.entityId)){
							const CVector cp = cand->GetPosition();
							const float dx = cp.x - sampled.rootPos.x;
							const float dy = cp.y - sampled.rootPos.y;
							const float d2 = dx * dx + dy * dy;
							if(d2 < bestOwnedDistSq){
								bestOwnedDistSq = d2;
								nearestOwnedVeh = cand;
							}
						}
					}
				}
				if(seatVeh == nil)
					seatVeh = nearestOwnedVeh;
			}

			const bool cutsceneActive = CCutsceneMgr::IsRunning() || CCutsceneMgr::HasLoaded() ||
				CGame::playingIntro || TheCamera.m_WideScreenOn || gLocalApplyingScriptedCam;
			if(seatVeh != nil){
				proxy.onTrain = false;
				proxyPed->bUsesCollision = false;
				PositionPedInVehicleSeat(proxyPed, seatVeh, sampled.vehicleSeat, proxy.lastAnimId, dtSec, alive, &sampled.bodyAnim);
				const CVector sp = proxyPed->GetPosition();
				ikRig.rootPos = { sp.x, sp.y, sp.z };
				ikRig.bodyYawRad = proxyPed->m_fRotationCur;
				ikRig.inVehicle = true;
			}else{
				const bool remoteOnTrain = alive && sampled.bodyAnim.Valid() &&
					(sampled.bodyAnim.animId == static_cast<uint8_t>(ANIM_STD_TRAIN_GETIN) ||
					 sampled.bodyAnim.animId == static_cast<uint8_t>(ANIM_STD_TRAIN_GETOUT));
				proxy.onTrain = false;
				proxyPed->bInVehicle = false;
				proxyPed->m_pMyVehicle = nil;
				CPedModelInfo *proxyMi = static_cast<CPedModelInfo *>(CModelInfo::GetModelInfo(proxyPed->GetModelIndex()));
				const bool hasSafeCol = (SafeGetClump(proxyPed) != nil && proxyMi != nil && proxyMi->GetHitColModel() != nil);
				proxyPed->bUsesCollision = alive && !cutsceneActive && hasSafeCol && !fullBodyOverride && !sampled.inVehicle && !remoteOnTrain;
				if(!proxyPed->GetIsStatic() || proxyPed->m_movingListNode != nil){
					proxyPed->RemoveFromMovingList();
					proxyPed->SetIsStatic(true);
				}
				CVector targetPedPos = ClampToSafeWorldSectorBounds(sampled.rootPos);
				float targetPedYaw = sampled.bodyYawRad;
				if(remoteOnTrain && vPool != nil){
					// Lock remote train riders directly to the synchronized local CTrain wagon slot
					// (matching CPed::LineUpPedWithTrain verbatim) to eliminate 100 ms track lag while
					// ANIM_STD_TRAIN_GETIN/GETOUT applies its native +1.5 m interior cabin offset!
					float bestSlotD2 = 16.0f * 16.0f;
					CVector bestLineUpPos = targetPedPos;
					CVector bestInteriorPos = targetPedPos;
					float bestTrainYaw = targetPedYaw;
					bool foundTrain = false;
					const CVector enterOffset(1.5f, 0.0f, -0.2f);
					for(int32 ti = 0; ti < vPool->GetSize(); ++ti){
						CVehicle *tv = vPool->GetSlot(ti);
						if(tv == nil || !tv->IsTrain())
							continue;
						CVehicleModelInfo *tmi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(tv->GetModelIndex()));
						if(tmi == nil)
							continue;
						for(int slot = TRAIN_POS_LEFT_ENTRY; slot <= TRAIN_POS_RIGHT_ENTRY; ++slot){
							const CVector lineUp = Multiply3x3(tv->GetMatrix(), tmi->m_positions[slot] - enterOffset) + tv->GetPosition();
							const float dx = lineUp.x - targetPedPos.x;
							const float dy = lineUp.y - targetPedPos.y;
							const float dz = lineUp.z - targetPedPos.z;
							const float d2 = dx * dx + dy * dy + dz * dz;
							if(d2 < bestSlotD2){
								bestSlotD2 = d2;
								bestLineUpPos = lineUp;
								bestInteriorPos = Multiply3x3(tv->GetMatrix(), tmi->m_positions[slot]) + tv->GetPosition();
								bestTrainYaw = tv->GetForward().Heading() - HALFPI;
								foundTrain = true;
							}
						}
					}
					if(foundTrain){
						targetPedPos = bestLineUpPos;
						targetPedYaw = bestTrainYaw;
						proxy.onTrain = true;
						proxy.trainInteriorPos = { bestInteriorPos.x, bestInteriorPos.y, bestInteriorPos.z };
						ikRig.rootPos = proxy.trainInteriorPos;
						ikRig.bodyYawRad = targetPedYaw;
					}
				}
				proxyPed->SetPosition(targetPedPos);
				proxyPed->m_pCurSurface = nil;
				proxyPed->m_pCurrentPhysSurface = nil;
				proxyPed->SetMoveSpeed(0.0f, 0.0f, 0.0f);
				proxyPed->SetTurnSpeed(0.0f, 0.0f, 0.0f);
				proxyPed->m_fRotationCur = targetPedYaw;
				proxyPed->m_fRotationDest = targetPedYaw;
				proxyPed->SetHeading(targetPedYaw);
				proxyPed->bIsDucking = sampled.crouchFraction > 0.45f;
				const bool isJumpOrFallAnim = sampled.bodyAnim.Valid() &&
					sampled.bodyAnim.animId >= static_cast<uint8_t>(ANIM_STD_JUMP_LAUNCH) &&
					sampled.bodyAnim.animId <= static_cast<uint8_t>(ANIM_STD_FALL_COLLAPSE);
				if((fullBodyOverride || remoteOnTrain || isJumpOrFallAnim) && sampled.bodyAnim.Valid() &&
				   anim_sync::ApplyReplicatedPlayerBodyAnim(proxyPed, sampled.bodyAnim, proxy.lastAnimId, dtSec)){
					// Replicated exact directional death/knockdown/getup/car-entry/train/jump animation.
				}else if(alive && !fullBodyOverride && !sampled.inVehicle &&
				         anim_sync::ApplyLocomotionLegs(proxyPed, sampled.locoWeight, sampled.locoPhase, proxy.lastAnimId, dtSec)){
					// V3-4 Foot-slide-free 5-channel leg locomotion underneath 6DoF upper-body VrBodyIK.
				}else{
					UpdatePedLocomotionAnim(
						proxyPed, proxy.lastAnimId,
						std::hypot(sampled.velocity.x, sampled.velocity.y),
						alive, (sampled.postureFlags & VR_POSTURE_SPRINTING) != 0, dtSec,
						sampled.inVehicle && !carTransition, sampled.vehicleSeat,
						transitionVeh != nil ? transitionVeh->bLowVehicle : false, explicitAnim);
				}
				proxyPed->GetMatrix().UpdateRW();
				proxyPed->UpdateRwFrame();
				proxyPed->RemoveAndAdd();
			}
			if(cutsceneActive){
				proxyPed->bUsesCollision = false;
				proxyPed->bIsVisible = false;
			}

			// Smooth remote passenger/driver door swing handoff whenever an occupant boards or exits a seat.
			const bool nowInVeh = (seatVeh != nil);
			const uint16_t curVehId = nowInVeh ? sampled.vehicleNetId : kInvalidEntityId;
			if(nowInVeh && (!proxy.prevInVehicle || proxy.prevVehicleSeat != sampled.vehicleSeat)){
				if(sampled.vehicleSeat >= 1u){
					proxy.doorSwingVehId = curVehId;
					proxy.doorSwingSeat = sampled.vehicleSeat;
					proxy.doorSwingUntilMs = nowMs + 650u;
				}
			}else if(!nowInVeh && proxy.prevInVehicle && proxy.prevVehicleNetId != kInvalidEntityId && proxy.prevVehicleSeat >= 1u){
				proxy.doorSwingVehId = proxy.prevVehicleNetId;
				proxy.doorSwingSeat = proxy.prevVehicleSeat;
				proxy.doorSwingUntilMs = nowMs + 650u;
			}
			proxy.prevInVehicle = nowInVeh;
			proxy.prevVehicleSeat = nowInVeh ? sampled.vehicleSeat : 7u;
			proxy.prevVehicleNetId = curVehId;
			if(proxy.doorSwingUntilMs != 0u){
				CVehicle *swingVeh = findVehicleByNetId(proxy.doorSwingVehId);
				if(swingVeh != nil && nowMs < proxy.doorSwingUntilMs){
					OpenVehicleDoorForSeat(swingVeh, proxy.doorSwingSeat, 1.0f);
				}else{
					if(swingVeh != nil)
						OpenVehicleDoorForSeat(swingVeh, proxy.doorSwingSeat, 0.0f);
					proxy.doorSwingUntilMs = 0u;
				}
			}

			if(alive && !fullBodyOverride){
				const auto ikInput = VrRemoteBodyIK::BuildRemoteVrRigInput(ikRig);
				VrBodyIK::RegisterRemoteRig(proxyPed, ikInput);
			}else{
				VrBodyIK::UnregisterRemoteRig(proxyPed);
			}

			RadarTargetState rt{};
			rt.playerId = pid;
			rt.teamId = proxy.teamId;
			rt.position = sampled.rootPos;
			rt.alive = alive;
			rt.sprinting = (sampled.postureFlags & VR_POSTURE_SPRINTING) != 0;
			rt.lastLoudFireMs = proxy.lastLoudFireMs;
			rt.hasFiredLoud = proxy.hasFiredLoud;

			bool showBlip = IsPlayerBlipVisible(
				srvManifest.mode, gClient->LocalTeamId(), viewerPos, rt, nowMs);
			// In Cops 'n' Crooks when the Police Captain is dead and Boss intel is STALE, conceal the Boss's
			// live entity radar blip from Cops so they only see the static grey Last Known Position until re-spotted!
			if(srvManifest.mode == GameModeId::CopsAndCrooks && (gClient->LocalTeamId() % 2u) == 1u){
				const auto &os = gClient->CurrentObjectiveState();
				if(os.bossIntelStale && (proxy.teamId % 2u) == 0u)
					showBlip = false;
			}
			// Role- & team-aware radar colors:
			// 0=Red (Enemy), 1=Green (Co-op Ally), 2=Yellow/Gold (Carrier/Boss), 5=Cyan/Blue (Team Ally)
			int32 desiredBlipColor = 0;
			if(IsCooperativeMode(srvManifest.mode)){
				static constexpr int32 kCoopPalette[4] = { 1, 5, 2, 4 };
				desiredBlipColor = kCoopPalette[pid % 4u];
			}else if(IsTeamGameMode(srvManifest.mode)){
				desiredBlipColor = (proxy.teamId == gClient->LocalTeamId()) ? 5 : 0;
			}
			if(IsObjectiveGameMode(srvManifest.mode)){
				const auto &os = gClient->CurrentObjectiveState();
				const bool isSpecialTarget =
					(os.mode == GameModeId::FenTy4_StashTheCash && pid < 32u && os.playerCarriedCash[pid] > 0u) ||
					(os.mode == GameModeId::FenTy5_CaptureTheFlag && (os.carrierPlayerId[0] == pid || os.carrierPlayerId[1] == pid)) ||
					(os.mode == GameModeId::FenTy6_RatRace && os.ratCarrierPlayerId == pid) ||
					(os.mode == GameModeId::CopsAndCrooks && os.bossPlayerId == pid);
				if(isSpecialTarget)
					desiredBlipColor = 2; // Gold highlight for Boss / Carrier
			}
			if(showBlip && (proxy.radarBlip == 0 || proxy.radarBlipColor != desiredBlipColor)){
				if(proxy.radarBlip != 0)
					CRadar::ClearBlip(proxy.radarBlip);
				proxy.radarBlip = CRadar::SetEntityBlip(BLIP_CHAR, CPools::GetPedRef(proxyPed), desiredBlipColor, BLIP_DISPLAY_BLIP_ONLY);
				proxy.radarBlipColor = desiredBlipColor;
				proxy.radarBlipVisible = (proxy.radarBlip != 0);
			}else if(!showBlip && proxy.radarBlip != 0){
				CRadar::ClearBlip(proxy.radarBlip);
				proxy.radarBlip = 0;
				proxy.radarBlipColor = -1;
				proxy.radarBlipVisible = false;
			}
		}
	}

	// Evict remote player avatars promptly when a peer disconnects (removed from authoritative
	// scoreboard or silent for >4 s), so disconnected players never leave frozen clones behind!
	{
		const auto &sb = gClient->LastScoreboard();
		for(auto it = gRemoteProxies.begin(); it != gRemoteProxies.end(); ){
			const uint8_t pid = it->first;
			bool inScoreboard = sb.empty();
			for(const auto &se : sb){
				if(se.playerId == pid){
					inScoreboard = true;
					break;
				}
			}
			const bool timedOut = (nowMs > it->second.lastSeenMs && (nowMs - it->second.lastSeenMs) >= 4000u);
			if(!inScoreboard || timedOut){
				DestroyProxy(it->second);
				it = gRemoteProxies.erase(it);
			}else{
				++it;
			}
		}
	}

	// Render incoming remote weapon fire VFX (muzzle flash, tracers, impact sparks) & 3D gunshot SFX
	// for BOTH remote VR players AND authoritative server NPCs (Police, SWAT, FBI, Army, Helicopters).
	WeaponFireNotification fireEv{};
	while(gClient->PopWeaponFireEvent(fireEv)){
		CPed *shooterPed = nil;
		if(fireEv.shooterPlayerId == kServerWorldOwnerId){
			if(fireEv.shooterEntityId != kInvalidEntityId){
				auto wIt = gWorldEntities.find(fireEv.shooterEntityId);
				if(wIt != gWorldEntities.end() && wIt->second.kind == NetEntityKind::AmbientPed &&
				   wIt->second.poolRef >= 0 && CPools::GetPedPool() != nil){
					shooterPed = CPools::GetPedPool()->GetAt(wIt->second.poolRef);
				}
			}
		}else{
			auto rIt = gRemoteProxies.find(fireEv.shooterPlayerId);
			if(rIt != gRemoteProxies.end()){
				shooterPed = ResolveAvatarProxyPed(rIt->second);
				if(fireEv.weaponType >= WEAPONTYPE_COLT45){
					rIt->second.lastLoudFireMs = nowMs;
					rIt->second.hasFiredLoud = true;
				}
			}
		}
		PlayRemoteWeaponFireEffects(shooterPed, fireEv);
		// If shot came from a Police Helicopter or an out-of-AOI NPC ped (shooterPed == nil),
		// still emit authentic 3D gunshot audio from the matching CHeli audio entity or nearby synced ped!
		if(shooterPed == nil && fireEv.shooterPlayerId == kServerWorldOwnerId && DMAudio.IsAudioInitialised()){
			int32 audioId = -1;
			float bestDistSq = 1e12f;
			for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
				if(CHeli *h = GetRemotePoliceHeli(slot); h != nil && h->m_audioEntityId >= 0){
					const CVector hp = h->GetPosition();
					const float dx = hp.x - fireEv.muzzlePos.x;
					const float dy = hp.y - fireEv.muzzlePos.y;
					const float dz = hp.z - fireEv.muzzlePos.z;
					const float d2 = dx * dx + dy * dy + dz * dz;
					if(d2 < bestDistSq && d2 < 25.0f * 25.0f){
						bestDistSq = d2;
						audioId = h->m_audioEntityId;
					}
				}
			}
			if(audioId >= 0){
				DMAudio.PlayOneShot(audioId, SOUND_WEAPON_SHOT_FIRED, 0.0f);
			}else if(CPedPool *pPool = CPools::GetPedPool()){
				// Find the closest synced ped within 3.5 m of the muzzle (handles late-spawned cops)
				CPed *nearestPed = nil;
				float bestPedD2 = 3.5f * 3.5f;
				for(const auto &wkv : gWorldEntities){
					if(wkv.second.kind != NetEntityKind::AmbientPed || wkv.second.poolRef < 0) continue;
					if(CPed *p = pPool->GetAt(wkv.second.poolRef); p != nil && p->m_audioEntityId >= 0){
						const CVector pp = p->GetPosition();
						const float dx = pp.x - fireEv.muzzlePos.x;
						const float dy = pp.y - fireEv.muzzlePos.y;
						const float d2 = dx * dx + dy * dy;
						if(d2 < bestPedD2){
							bestPedD2 = d2;
							nearestPed = p;
						}
					}
				}
				if(nearestPed != nil){
					const eWeaponType wt = (fireEv.weaponType < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
						? static_cast<eWeaponType>(fireEv.weaponType)
						: WEAPONTYPE_COLT45;
					CWeapon *activeSlot = nearestPed->GetWeapon();
					const eWeaponType prevWep = (activeSlot != nil) ? activeSlot->m_eWeaponType : WEAPONTYPE_UNARMED;
					if(activeSlot != nil && wt > WEAPONTYPE_UNARMED && wt < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
						activeSlot->m_eWeaponType = wt;
					DMAudio.PlayOneShot(nearestPed->m_audioEntityId, SOUND_WEAPON_SHOT_FIRED, 0.0f);
					if(activeSlot != nil)
						activeSlot->m_eWeaponType = prevWep;
				}
			}
		}
	}

	// Synchronize shared world environment (CClock, CWeather, CTrafficLights, CTrain & CBridge).
	if(localAmbientAuth && gHostCoordinator){
		// Listen-server host broadcasts its own clock, weather, train cycle (0x3FFFF) & bridge cycle (0xFFFF) at 1 Hz.
		if(gLastHostEnvSyncMs == 0u || (nowMs - gLastHostEnvSyncMs >= 1000u)){
			gLastHostEnvSyncMs = nowMs;
			NetWorldEnvironmentSnapshot env{};
			env.gameHour = CClock::ms_nGameClockHours % 24u;
			env.gameMinute = CClock::ms_nGameClockMinutes % 60u;
			env.msPerGameMinute = static_cast<uint16_t>(std::clamp<uint32>(CClock::ms_nMillisecondsPerGameMinute, 100u, 60000u));
			env.oldWeather = static_cast<int8_t>(std::clamp<int>(CWeather::OldWeatherType, 0, 3));
			env.newWeather = static_cast<int8_t>(std::clamp<int>(CWeather::NewWeatherType, 0, 3));
			env.forcedWeather = (CWeather::ForcedWeatherType >= 0 && CWeather::ForcedWeatherType <= 3)
				? static_cast<int8_t>(CWeather::ForcedWeatherType)
				: static_cast<int8_t>(-1);
			env.SetWeatherInterp(CWeather::InterpolationValue);
			const uint32 hostGameMs = CTimer::GetTimeInMilliseconds();
			env.worldCyclePhaseMs = hostGameMs & 0x3FFFFu;
			env.trafficLightPhaseMs = static_cast<uint16_t>(hostGameMs & 0x3FFFu);
			if(CStats::CommercialPassed){
				if(CBridge::TimeOfBridgeBecomingOperational == 0u)
					CBridge::TimeOfBridgeBecomingOperational = (hostGameMs != 0u) ? hostGameMs : 0x10000u;
				env.bridgePhaseMs = static_cast<uint16_t>(std::min<uint32_t>((hostGameMs - CBridge::TimeOfBridgeBecomingOperational) & 0xFFFFu, 65534u));
				ComputeBridgeStateAndLiftFromPhase(env.bridgePhaseMs, env.bridgeState, env.bridgeLiftQ);
			}else{
				env.bridgeState = static_cast<uint8_t>(std::clamp(CBridge::State, 0, 5));
				env.SetBridgeLiftRatio(std::clamp(CBridge::OldLift / 25.0f, 0.0f, 1.0f));
			}
			gHostCoordinator->ServerUpdateWorldEnvironment(env, nowMs);
		}
	}else if(!localAmbientAuth && gClient->HasWorldEnvironment()){
		const NetWorldEnvironmentSnapshot &env = gClient->WorldEnvironment();
		if(gClient->WorldEnvironmentSeq() != gLastAppliedEnvSeq){
			gLastAppliedEnvSeq = gClient->WorldEnvironmentSeq();
			ApplyRemoteWorldEnvironment(env);
		}
		// Pin authoritative host weather every single tick AND keep ForcedWeatherType set to
		// env.newWeather so CWeather::Update() crossing :59 -> :00 can never roll a local
		// random weather type and flicker between 1 Hz environment updates!
		const int16 oldW = std::clamp<int16>(env.oldWeather, 0, 3);
		const int16 newW = std::clamp<int16>(env.newWeather, 0, 3);
		CWeather::OldWeatherType = oldW;
		CWeather::NewWeatherType = newW;
		CWeather::ForcedWeatherType = (env.forcedWeather >= 0 && env.forcedWeather <= 3)
			? static_cast<int16>(env.forcedWeather)
			: newW;
		CWeather::InterpolationValue = env.WeatherInterp();
	}

	// Drain incoming remote explosions, fires, projectiles, and destructible prop breaks, and poll local projectiles/props.
	WorldEffectNotification fxEv{};
	while(gClient->PopWorldEffectEvent(fxEv))
		ApplyRemoteWorldEffect(fxEv);
	NetProjectileEvent projEv{};
	while(gClient->PopProjectileEvent(projEv))
		ApplyRemoteProjectileEvent(projEv);
	if(localAmbientAuth && gHostCoordinator){
		NetProjectileEvent hostProj{};
		while(gHostCoordinator->PopServerProjectileEvent(hostProj)){
			if(hostProj.op == NetProjectileOp::Detonate){
				if(CVehiclePool *vPool = CPools::GetVehiclePool()){
					for(const auto &kv : gBridgedHostNetToVehRef){
						if(CVehicle *v = vPool->GetAt(kv.second)){
							const CVector vp = v->GetPosition();
							const BlastEvaluation ev = EvaluateBlastFalloff(
								hostProj.type, hostProj.position, { vp.x, vp.y, vp.z }, true, false);
							if(ev.inRange && !v->IsTrain()){
								if(v->GetStatus() == STATUS_SIMPLE){
									v->SetStatus(STATUS_PHYSICS);
									CCarCtrl::SwitchVehicleToRealPhysics(v);
								}
								v->m_vecMoveSpeed += CVector(ev.impulseMps.x / 50.0f, ev.impulseMps.y / 50.0f, ev.impulseMps.z / 50.0f);
							}
						}
					}
				}
			}
		}
	}
	PollLocalProjectilesAndFires(nowMs);
	ScanLocalBrokenProps(nowMs);

	// Replicate native button drive-by Uzi shots (CAutomobile::DoDriveByShootings -> weapon->FireFromCar)
	// which bypass OculusVR::BeginTrackedWeaponFire() in Default / 3rd-person driving mode.
	if(CPlayerPed *lp = FindPlayerPed(); lp != nil && lp->InVehicle() && lp->m_pMyVehicle != nil){
		CWeapon *activeWep = lp->GetWeapon();
		if(activeWep != nil && activeWep->m_eWeaponType == WEAPONTYPE_UZI){
			const uint32_t curAmmo = static_cast<uint32_t>(std::max<int32>(0, activeWep->m_nAmmoTotal));
			const uint32_t curTimer = activeWep->m_nTimer;
			const int btnDir = OculusVR::GetQuestVehicleButtonFireDirection(lp->m_pMyVehicle);
			bool driveByAnimActive = false;
			int animDir = btnDir;
			if(RpClump *clump = SafeGetClump(lp); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
				if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_DRIVEBY_LEFT) != nil){
					driveByAnimActive = true;
					if(animDir < 0) animDir = 1;
				}else if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CAR_DRIVEBY_RIGHT) != nil){
					driveByAnimActive = true;
					if(animDir < 0) animDir = 2;
				}
			}
			const bool shotDetected = (gLastButtonDriveByAmmo != 0xFFFFFFFFu && curAmmo < gLastButtonDriveByAmmo) ||
			                          (btnDir >= 0 && curTimer > gLastButtonDriveByTimer && (nowMs - gLastButtonDriveBySentMs) >= 60u);
			const bool trackedShotJustSent = (nowMs - gLastLocalHitscanFireMs) <= 50u;
			if((btnDir >= 0 || driveByAnimActive) && shotDetected && !trackedShotJustSent){
				gLastButtonDriveBySentMs = nowMs;
				CVehicle *v = lp->m_pMyVehicle;
				const CVector vp = v->GetPosition();
				const CVector vr = v->GetRight();
				const CVector vf = v->GetForward();
				const CVector vu = v->GetUp();
				const DriveByShotGeometry geom = ComputeDriveByMuzzleAndDir(
					{ vp.x, vp.y, vp.z }, { vr.x, vr.y, vr.z },
					{ vf.x, vf.y, vf.z }, { vu.x, vu.y, vu.z },
					0u, animDir >= 0 ? animDir : 0);
				OnLocalWeaponFired(1, WEAPONTYPE_UZI,
					geom.muzzlePos.x, geom.muzzlePos.y, geom.muzzlePos.z,
					geom.aimDir.x, geom.aimDir.y, geom.aimDir.z);
			}
			gLastButtonDriveByAmmo = curAmmo;
			gLastButtonDriveByTimer = curTimer;
		}else{
			gLastButtonDriveByAmmo = 0xFFFFFFFFu;
		}
	}else{
		gLastButtonDriveByAmmo = 0xFFFFFFFFu;
	}

	SyncWantedAndWaveState(nowMs);
	SyncPoliceHeliVisualAndListenHost(nowMs, std::clamp(CTimer::GetTimeStepInSeconds(), 0.001f, 0.1f));
	SyncPingsAndVoice(nowMs);
	gPickups.UpdateRespawns(nowMs);
}

void Shutdown()
{
	if(gInWorldTransition)
		return;
	Disconnect();
	gLanScanner.Stop();
	gBrokerClient.Stop();
	platform::setLanMulticastLock(false);
	DeleteTempSinglePlayerSave();
}

void OnLocalWeaponFired(int hand, int weaponType,
                        float ox, float oy, float oz,
                        float dx, float dy, float dz)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;

	const Vec3 origin{ ox, oy, oz };
	const Vec3 dir = VrRemoteBodyIK::NormV({ dx, dy, dz });
	const bool isMeleeWeapon = (weaponType <= WEAPONTYPE_BASEBALLBAT);
	uint8_t bestTarget = kInvalidPlayerId;
	float bestAlong = isMeleeWeapon ? 2.8f : 100.0f;

	for(const auto &kv : gRemoteProxies){
		const NetVrRigSnapshot &rig = kv.second.lastSampled;
		if((rig.postureFlags & VR_POSTURE_ALIVE) == 0)
			continue;
		const Vec3 targetHead = rig.WorldHeadCenter();
		const Vec3 targetTorso{
			rig.rootPos.x,
			rig.rootPos.y,
			rig.rootPos.z + 0.14f - rig.crouchFraction * 0.22f
		};
		const Vec3 targetLegs{
			rig.rootPos.x,
			rig.rootPos.y,
			rig.rootPos.z - 0.38f
		};
		auto testSphere = [&](const Vec3 &center, float radius, float &outAlong) -> bool {
			const Vec3 toTarget = VrRemoteBodyIK::SubV(center, origin);
			const float along = VrRemoteBodyIK::DotV(toTarget, dir);
			if(along <= 0.1f || along >= bestAlong)
				return false;
			const Vec3 closest = VrRemoteBodyIK::AddV(origin, VrRemoteBodyIK::ScaleV(dir, along));
			const float perpSq = VrRemoteBodyIK::LenSqV(VrRemoteBodyIK::SubV(center, closest));
			if(perpSq > radius * radius)
				return false;
			if(!CWorld::GetIsLineOfSightClear(
				CVector(origin.x, origin.y, origin.z),
				CVector(center.x, center.y, center.z),
				/*buildings=*/true, /*vehicles=*/!rig.inVehicle, /*peds=*/false,
				/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false))
				return false;
			outAlong = along;
			return true;
		};
		const float torsoRad = rig.inVehicle ? 0.65f : 0.52f;
		float hitAlong = 0.0f;
		if(testSphere(targetHead, 0.30f, hitAlong) ||
		   testSphere(targetTorso, torsoRad, hitAlong) ||
		   (!rig.inVehicle && testSphere(targetLegs, 0.44f, hitAlong))){
			bestAlong = hitAlong;
			bestTarget = kv.first;
		}
	}

	// Allow VR players to shoot down either synced Police Helicopter slot (hitscan + RPG).
	for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
		if(!gClient->HasPoliceHeliState(slot))
			continue;
		const NetPoliceHeliState &hs = gClient->CurrentPoliceHeliState(slot);
		if(!hs.IsActive() || hs.phase == HELI_PHASE_CRASHING || hs.phase == HELI_PHASE_TAIL_OFF)
			continue;
		const Vec3 toHeli = VrRemoteBodyIK::SubV(hs.position, origin);
		const float along = VrRemoteBodyIK::DotV(toHeli, dir);
		if(along > 1.0f && along < 140.0f){
			const Vec3 closest = VrRemoteBodyIK::AddV(origin, VrRemoteBodyIK::ScaleV(dir, along));
			const float perpSq = VrRemoteBodyIK::LenSqV(VrRemoteBodyIK::SubV(hs.position, closest));
			constexpr float kHeliHitRadius = 5.0f;
			if(perpSq <= kHeliHitRadius * kHeliHitRadius){
				uint16_t heliDmg = 35u;
				if(weaponType == WEAPONTYPE_SNIPERRIFLE) heliDmg = 140u;
				else if(weaponType == WEAPONTYPE_M16 || weaponType == WEAPONTYPE_AK47) heliDmg = 55u;
				else if(weaponType == WEAPONTYPE_SHOTGUN) heliDmg = 85u;
				else if(weaponType == WEAPONTYPE_ROCKETLAUNCHER) heliDmg = 500u;
				gClient->SendPoliceHeliDamage(hs.heliId, heliDmg, static_cast<uint8_t>(std::clamp(weaponType, 0, 255)));
				CParticle::AddParticle(PARTICLE_SPARK, CVector(closest.x, closest.y, closest.z), CVector(0.0f, 0.0f, 0.15f));
				break;
			}
		}
	}

	// Throttle continuous flamethrower WeaponFireEvent packets cleanly (~15 Hz) so the flame stream
	// stays fluid and server-rewind cone damage runs steadily without flooding Channel::Events.
	const uint32_t nowShotMs = SessionClockMs();
	if(weaponType == WEAPONTYPE_FLAMETHROWER){
		if(gLastLocalFlamethrowerFireMs != 0u && nowShotMs - gLastLocalFlamethrowerFireMs < 66u)
			return;
		gLastLocalFlamethrowerFireMs = nowShotMs;
	}
	const uint32_t estSrvMs = gClient->EstimatedServerTimeMs(nowShotMs);
	const uint32_t shotRewindServerMs =
		(estSrvMs > AmbientPedSnapshotBuffer::kDefaultInterpDelayMs)
			? (estSrvMs - AmbientPedSnapshotBuffer::kDefaultInterpDelayMs)
			: estSrvMs;
	if(weaponType >= WEAPONTYPE_COLT45 && weaponType <= WEAPONTYPE_SNIPERRIFLE)
		gLastLocalHitscanFireMs = nowShotMs;

	const float probeDist = (weaponType == WEAPONTYPE_FLAMETHROWER) ? 7.2f : 80.0f;
	Vec3 impactPos{ origin.x + dir.x * probeDist, origin.y + dir.y * probeDist, origin.z + dir.z * probeDist };
	bool hasImpact = false;
	uint8_t hitKind = WEAPON_HIT_WORLD;
	uint16_t hitEntityId = kInvalidEntityId;
	if(bestTarget != kInvalidPlayerId){
		impactPos = VrRemoteBodyIK::AddV(origin, VrRemoteBodyIK::ScaleV(dir, bestAlong));
		hasImpact = true;
		hitKind = WEAPON_HIT_PLAYER;
	}else{
		CColPoint hit{};
		CEntity *hitEnt = nil;
		CPlayerPed *localPlayer = FindPlayerPed();
		CVehicle *ownVeh = (localPlayer != nil && localPlayer->InVehicle()) ? localPlayer->m_pMyVehicle : nil;
		if(ownVeh == nil)
			GetLocalPassengerVehicleAndSeat(&ownVeh, nullptr);
		CEntity *savedIgnore = CWorld::pIgnoreEntity;
		// Ignore the shooter's own vehicle (driver OR passenger drive-by) so the local ray probe
		// never collides with our own door frame / pillar instead of the target outside the window.
		CWorld::pIgnoreEntity = (ownVeh != nil) ? static_cast<CEntity *>(ownVeh) : static_cast<CEntity *>(localPlayer);
		if(CWorld::ProcessLineOfSight(
			CVector(origin.x, origin.y, origin.z),
			CVector(impactPos.x, impactPos.y, impactPos.z),
			hit, hitEnt,
			/*buildings=*/true, /*vehicles=*/true, /*peds=*/true,
			/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false, /*ignoreSome=*/false)){
			if(hitEnt == localPlayer){
				// Re-probe slightly past own body if ownVeh was ignored.
				CWorld::pIgnoreEntity = localPlayer;
				if(CWorld::ProcessLineOfSight(
					CVector(hit.point.x + dir.x * 0.25f, hit.point.y + dir.y * 0.25f, hit.point.z + dir.z * 0.25f),
					CVector(impactPos.x, impactPos.y, impactPos.z),
					hit, hitEnt,
					true, true, true, true, true, false, false)){
					if(hitEnt != ownVeh){
						impactPos = { hit.point.x, hit.point.y, hit.point.z };
						hasImpact = true;
					}
				}
			}else{
				impactPos = { hit.point.x, hit.point.y, hit.point.z };
				hasImpact = true;
			}
			if(hasImpact && hitEnt != nil && hitEnt->IsPed()){
				hitKind = WEAPON_HIT_PED;
				const int32 hitRef = CPools::GetPedRef(static_cast<CPed *>(hitEnt));
				for(const auto &wkv : gWorldEntities){
					if(wkv.second.kind == NetEntityKind::AmbientPed && wkv.second.poolRef == hitRef){
						hitEntityId = wkv.first;
						break;
					}
				}
			}else if(hasImpact && hitEnt != nil && hitEnt->IsVehicle()){
				hitKind = WEAPON_HIT_VEHICLE;
				const int32 hitRef = CPools::GetVehicleRef(static_cast<CVehicle *>(hitEnt));
				if(auto vIt = gVehRefToNetId.find(hitRef); vIt != gVehRefToNetId.end())
					hitEntityId = vIt->second;
			}
		}
		CWorld::pIgnoreEntity = savedIgnore;
	}
	gClient->SendWeaponFire(
		static_cast<uint8_t>(std::clamp(weaponType, 0, 255)),
		static_cast<uint8_t>(hand == 0 ? 0 : 1),
		origin, dir, impactPos, hasImpact,
		shotRewindServerMs, 0u, hitKind, hitEntityId);

	// Note: Grenades, Molotovs, and RPG rockets are tracked with exact VR throw/launch velocity,
	// bounce state sync, and exact detonation point by PollLocalProjectilesAndFires().
	// Handle immediate point-blank RPG wall detonation (when vrRocketBlocked calls RemoveNotAdd
	// without allocating a CProjectileInfo flight slot).
	if(weaponType == WEAPONTYPE_ROCKETLAUNCHER && hasImpact){
		const float dx = impactPos.x - origin.x;
		const float dy = impactPos.y - origin.y;
		const float dz = impactPos.z - origin.z;
		if(dx * dx + dy * dy + dz * dz < 1.35f * 1.35f){
			NetProjectileEvent det{};
			det.op = NetProjectileOp::Detonate;
			det.type = NetProjectileType::Rocket;
			det.projectileId = 0u;
			det.clientSeq = 0u;
			det.fuseRemainingMs = 0u;
			det.position = impactPos;
			det.velocity = { 0.0f, 0.0f, 0.0f };
			gClient->SendProjectileEvent(det);
		}
	}

	// Alert up to 6 nearby synced ambient peds on loud firearm discharge so they visibly panic and flee.
	if(weaponType >= WEAPONTYPE_COLT45 && weaponType != WEAPONTYPE_DETONATOR){
		if(CPedPool *pPool = CPools::GetPedPool()){
			const uint32_t nowMs = SessionClockMs();
			int alerted = 0;
			constexpr float kPanicRadiusSq = 18.0f * 18.0f;
			for(auto &kv : gWorldEntities){
				if(alerted >= 6)
					break;
				auto &proxy = kv.second;
				if(proxy.kind != NetEntityKind::AmbientPed || proxy.destroyed || proxy.poolRef < 0)
					continue;
				if(nowMs - proxy.lastInteractionSentMs < 1500u)
					continue;
				CPed *ped = pPool->GetAt(proxy.poolRef);
				if(ped == nil || ped->DyingOrDead())
					continue;
				const CVector pp = ped->GetPosition();
				const float dx = pp.x - origin.x;
				const float dy = pp.y - origin.y;
				if(dx * dx + dy * dy <= kPanicRadiusSq){
					const float dlen = std::max(0.01f, std::hypot(dx, dy));
					gClient->SendEntityInteraction(
						proxy.entityId, EntityInteractionKind::GunshotPanic,
						origin, { dx / dlen, dy / dlen, 0.0f }, 1.0f);
					proxy.lastInteractionSentMs = nowMs;
					++alerted;
				}
			}
		}
	}

	if(bestTarget != kInvalidPlayerId){
		gLastDirectPvpClaimMs[bestTarget] = nowShotMs;
		DamageClaim claim{};
		claim.targetPlayerId = bestTarget;
		claim.clientShotServerTimeMs = shotRewindServerMs;
		claim.rayOrigin = origin;
		claim.rayDir = dir;
		claim.maxRangeMeters = isMeleeWeapon ? 3.2f : 100.0f;
		claim.weaponType = static_cast<uint8_t>(std::clamp(weaponType, 0, 255));
		claim.baseDamage = PvpWeaponBaseDamage(claim.weaponType, false);
		gClient->SendDamageClaim(claim);
	}
}

void GetInspectorTargets(std::vector<InspectorLabelTarget> &out)
{
	out.clear();
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	const uint8_t localPid = gClient->LocalPlayerId();
	CPedPool *pPool = CPools::GetPedPool();
	CVehiclePool *vPool = CPools::GetVehiclePool();

	const auto &srvManifest = gClient->ServerManifest();
	const uint32_t nowMs = SessionClockMs();
	Vec3 viewerPos{};
	if(CPlayerPed *lp = FindPlayerPed()){
		CVector p = lp->GetPosition();
		if(lp->bInVehicle && lp->m_pMyVehicle != nil && lp->m_pMyVehicle->IsTrain())
			p += lp->GetForward() * 1.5f;
		viewerPos = { p.x, p.y, p.z };
		if(gShowPlayerNameplates){
			const bool talking = (gLocalMicSpeakingUntilMs != 0u && nowMs <= gLocalMicSpeakingUntilMs);
			char buf[112];
			std::snprintf(buf, sizeof(buf), "%s%sP%u %s [LOCAL] HP:%.0f",
				gLocalSpawnShieldApplied ? "[SHIELD] " : "",
				talking ? "[MIC] " : "",
				unsigned(localPid), gLocalPlayerName.c_str(), lp->m_fHealth);
			out.push_back({ { p.x, p.y, p.z + 1.25f }, buf, 0u, true });
		}
	}

	if(gShowPlayerNameplates){
		std::unordered_map<uint8_t, std::pair<bool, VoiceChannelMode>> speakingSnapshot;
		for(uint8_t pid = 0; pid < kMaxVoiceSpeakerSlots; ++pid){
			const auto &slot = gVoiceSlots[pid];
			const uint32_t lastMs = slot.lastVoiceActiveMs.load(std::memory_order_relaxed);
			if(!slot.muted.load(std::memory_order_relaxed) && lastMs != 0u && nowMs <= lastMs + 380u)
				speakingSnapshot[pid] = { true, static_cast<VoiceChannelMode>(slot.mode.load(std::memory_order_relaxed)) };
		}
		for(const auto &kv : gRemoteProxies){
			if(pPool == nil || kv.second.pedPoolRef < 0) continue;
			CPed *ped = pPool->GetAt(kv.second.pedPoolRef);
			if(ped == nil) continue;
			const CVector p = kv.second.onTrain
				? CVector(kv.second.trainInteriorPos.x, kv.second.trainInteriorPos.y, kv.second.trainInteriorPos.z)
				: ped->GetPosition();
			RadarTargetState rt{};
			rt.playerId = kv.first;
			rt.teamId = kv.second.teamId;
			rt.position = { p.x, p.y, p.z };
			rt.alive = (kv.second.lastSampled.postureFlags & VR_POSTURE_ALIVE) != 0;
			rt.sprinting = (kv.second.lastSampled.postureFlags & VR_POSTURE_SPRINTING) != 0;
			rt.lastLoudFireMs = kv.second.lastLoudFireMs;
			rt.hasFiredLoud = kv.second.hasFiredLoud;
			if(!IsEnemyNameplateVisible(srvManifest.mode, gClient->LocalTeamId(), viewerPos, rt, nowMs))
				continue;
			const char *pName = "Remote";
			for(const auto &row : gClient->LastScoreboard()){
				if(row.playerId == kv.first && !row.name.empty()){
					pName = row.name.c_str();
					break;
				}
			}
			const char *roleTag = "";
			if(srvManifest.mode == GameModeId::CopsAndCrooks){
				const auto &os = gClient->CurrentObjectiveState();
				if(kv.first == os.bossPlayerId) roleTag = "[BOSS] ";
				else if(kv.first == os.captainPlayerId && os.captainAlive) roleTag = "[CPT] ";
				else roleTag = ((kv.second.teamId % 2u) == 0u) ? "[CRK] " : "[COP] ";
			}else if(IsPvpCombatMode(srvManifest.mode) && IsTeamGameMode(srvManifest.mode)){
				roleTag = ((kv.second.teamId % 2u) == 0u) ? "[RED] " : "[BLU] ";
			}else if(srvManifest.mode == GameModeId::FenTy4_StashTheCash && kv.first < 32u &&
			         gClient->CurrentObjectiveState().playerCarriedCash[kv.first] > 0u){
				roleTag = "[$] ";
			}
			const char *shieldTag = kv.second.syncedSpawnProtected ? "[SHIELD] " : "";
			const char *voiceTag = "";
			if(auto spIt = speakingSnapshot.find(kv.first); spIt != speakingSnapshot.end() && spIt->second.first){
				voiceTag = (spIt->second.second == VoiceChannelMode::TeamRadio) ? "[RADIO] " : "[TALKING] ";
			}else if(auto pfIt = gPeerVoicePrefs.find(kv.first); pfIt != gPeerVoicePrefs.end() && pfIt->second.muted){
				voiceTag = "[MUTED] ";
			}
			const float distM = std::hypot(p.x - viewerPos.x, p.y - viewerPos.y);
			char buf[128];
			std::snprintf(buf, sizeof(buf), "%s%s%sP%u %s (%.0fm) HP:%.0f",
				voiceTag, shieldTag, roleTag, unsigned(kv.first), pName, distM, ped->m_fHealth);
			out.push_back({ { p.x, p.y, p.z + 1.25f }, buf, 0u, false });
		}
	}

	// Floating label for active 3D tactical ping!
	if(gPingRadarBlip != 0 && nowMs < gPingBlipExpireMs){
		const float pDist = std::hypot(gActivePingPos.x - viewerPos.x, gActivePingPos.y - viewerPos.y);
		char pbuf[64];
		std::snprintf(pbuf, sizeof(pbuf), "PING [P%u] (%.0fm)", unsigned(gActivePingSender), pDist);
		out.push_back({ { gActivePingPos.x, gActivePingPos.y, gActivePingPos.z + 2.6f }, pbuf, 0u, true });
	}

	// Floating labels for all 5 active Domination zones (A..E) & arena pickups so players know what each beacon is.
	if(srvManifest.mode == GameModeId::FenTy7_Domination){
		static constexpr char kZoneLetters[ObjectiveStateSnapshot::kDomZoneCount] = { 'A', 'B', 'C', 'D', 'E' };
		const auto &os = gClient->CurrentObjectiveState();
		for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
			const bool contested = (os.domContestedMask & static_cast<uint8_t>(1u << z)) != 0u;
			const char *ownerStr = contested
				? "CONTESTED"
				: ((os.domOwnerTeam[z] == 0u) ? "RED" : ((os.domOwnerTeam[z] == 1u) ? "BLU" : "NEUTRAL"));
			char zbuf[64];
			std::snprintf(zbuf, sizeof(zbuf), "ZONE %c [%s %d%%]",
				kZoneLetters[z], ownerStr, std::abs(static_cast<int>(os.domProgress[z])));
			out.push_back({ { os.domZonePos[z].x, os.domZonePos[z].y, os.domZonePos[z].z + 2.2f }, zbuf, 0u, false });
		}
	}
	if((IsPvpCombatMode(srvManifest.mode) && srvManifest.mode != GameModeId::GtaRace) ||
	   srvManifest.mode == GameModeId::WaveSurvival){
		for(const auto &slot : gPickups.Slots()){
			if(!slot.available) continue;
			const float dx = slot.position.x - viewerPos.x;
			const float dy = slot.position.y - viewerPos.y;
			if(dx * dx + dy * dy <= 70.0f * 70.0f){
				char pbuf[48];
				std::snprintf(pbuf, sizeof(pbuf), "[%s]", ArenaPickupLabel(slot.kind));
				out.push_back({ { slot.position.x, slot.position.y, slot.position.z + 1.6f }, pbuf, 0u, true });
			}
		}
	}

	for(const auto &kv : gClient->KnownEntities()){
		const ManagedNetEntity &ent = kv.second;
		Vec3 pos = ent.position;
		auto wIt = gWorldEntities.find(ent.entityId);
		if(wIt != gWorldEntities.end() && wIt->second.poolRef >= 0){
			if(ent.kind == NetEntityKind::Vehicle && vPool != nil){
				if(CVehicle *v = vPool->GetAt(wIt->second.poolRef)){
					const CVector vp = v->GetPosition();
					pos = { vp.x, vp.y, vp.z + 1.55f };
				}
			}else if(ent.kind == NetEntityKind::AmbientPed && pPool != nil){
				if(CPed *p = pPool->GetAt(wIt->second.poolRef)){
					const CVector pp = p->GetPosition();
					pos = { pp.x, pp.y, pp.z + 1.15f };
				}
			}
		}else if(auto hnIt = gHostedNetToTempId.find(ent.entityId); hnIt != gHostedNetToTempId.end()){
			auto htIt = gHostedByTempId.find(hnIt->second);
			if(htIt != gHostedByTempId.end() && htIt->second.poolRef >= 0){
				if(ent.kind == NetEntityKind::Vehicle && vPool != nil){
					if(CVehicle *v = vPool->GetAt(htIt->second.poolRef)){
						const CVector vp = v->GetPosition();
						pos = { vp.x, vp.y, vp.z + 1.55f };
					}
				}else if(ent.kind == NetEntityKind::AmbientPed && pPool != nil){
					if(CPed *p = pPool->GetAt(htIt->second.poolRef)){
						const CVector pp = p->GetPosition();
						pos = { pp.x, pp.y, pp.z + 1.15f };
					}
				}
			}
		}
		const bool mine = (ent.ownerPlayerId == localPid);
		const bool isCop = (ent.kind == NetEntityKind::AmbientPed &&
			ent.pedType == static_cast<uint8_t>(AmbientPedKind::Cop));
		char buf[96];
		if(ent.kind == NetEntityKind::Vehicle){
			std::snprintf(buf, sizeof(buf), "VEH #%u M:%u OWN:P%u%s",
				unsigned(ent.entityId), unsigned(ent.modelId),
				unsigned(ent.ownerPlayerId), ent.isSessionVehicle ? " [SES]" : "");
			out.push_back({ pos, buf, 1u, mine });
		}else if(ent.kind == NetEntityKind::AmbientPed){
			std::snprintf(buf, sizeof(buf), "%s #%u M:%u OWN:P%u",
				isCop ? "COP" : "PED", unsigned(ent.entityId),
				unsigned(ent.modelId), unsigned(ent.ownerPlayerId));
			out.push_back({ pos, buf, static_cast<uint8_t>(isCop ? 3u : 2u), mine });
		}
	}
}

// ============================================================================
// Phase A / V3-11: Unified 5-Tab Multiplayer Hub & Story Co-op Save Picker API
// ============================================================================

void CycleSelectedCoopDifficulty(int direction)
{
	const int n = static_cast<int>(kCoopDifficultyPresetCount);
	const int cur = static_cast<int>(gSelectedCoopDifficulty);
	gSelectedCoopDifficulty = static_cast<CoopDifficultyPreset>((cur + n + (direction % n)) % n);
	const auto defScale = ComputeCoopDifficultyScaling(gSelectedCoopDifficulty, 2u);
	gSelectedCoopSharedLives = defScale.defaultSharedLives;
}

void CycleSelectedCoopSharedLives(int direction)
{
	const int cur = static_cast<int>(gSelectedCoopSharedLives);
	gSelectedCoopSharedLives = static_cast<uint8_t>((cur + 11 + (direction % 11)) % 11);
}

void CycleSelectedMaxPlayers(int direction)
{
	const uint8_t cap = MaxPlayersForMode(gSelectedMode, LocalHostTier());
	const int minP = 2;
	const int span = std::max(1, static_cast<int>(cap) - minP + 1);
	const int cur = std::clamp<int>(static_cast<int>(gSelectedMaxPlayers), minP, static_cast<int>(cap)) - minP;
	gSelectedMaxPlayers = static_cast<uint8_t>(minP + ((cur + span + (direction % span)) % span));
}

void RefreshCoopSaveChoices()
{
	EnsureMpConfigLoaded();
	const std::string prevPath = (gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size())
		? gCoopSaveChoices[gSelectedCoopSaveChoiceIdx].savePath
		: gSavedCoopSavePathPref;
	gCoopSaveChoices.clear();
	gCoopSaveChoices.push_back({ coopsave::CoopStartSource::NewCampaign, 0, "", "NEW CO-OP CAMPAIGN", 0u });

	const std::string prefix = GetActiveSavePrefixString();
	const bool upstate = QuestUpstate::Active();
	const auto coopSlots = coopsave::ScanCoopSlots(prefix, upstate);
	for(const auto &s : coopSlots){
		if(s.health != coopsave::SlotHealth::Valid)
			continue;
		CoopSavePickerChoice ch{};
		ch.source = s.source;
		ch.slotIndex = s.slotIndex;
		ch.savePath = s.savePath;
		ch.campaignId = s.meta.campaignId;
		if(s.source == coopsave::CoopStartSource::CoopAutosave)
			ch.label = "AUTO: " + s.displayLabel;
		else if(s.source == coopsave::CoopStartSource::CoopMirrorSlot)
			ch.label = "[SYNC] " + s.displayLabel;
		else
			ch.label = "COOP " + std::to_string(s.slotIndex) + ": " + s.displayLabel;
		gCoopSaveChoices.push_back(std::move(ch));
	}
	const auto spSlots = coopsave::ScanSinglePlayerImportableSlots(prefix, upstate);
	for(const auto &s : spSlots){
		CoopSavePickerChoice ch{};
		ch.source = coopsave::CoopStartSource::ImportSinglePlayerSlot;
		ch.slotIndex = s.slotIndex;
		ch.savePath = s.savePath;
		ch.label = (s.slotIndex == 0 ? "IMPORT SP AUTO: " : ("IMPORT SP " + std::to_string(s.slotIndex) + ": ")) + s.displayLabel;
		gCoopSaveChoices.push_back(std::move(ch));
	}
	if(!prevPath.empty()){
		for(size_t i = 0; i < gCoopSaveChoices.size(); ++i){
			if(gCoopSaveChoices[i].savePath == prevPath){
				gSelectedCoopSaveChoiceIdx = i;
				break;
			}
		}
	}
	if(gSelectedCoopSaveChoiceIdx >= gCoopSaveChoices.size())
		gSelectedCoopSaveChoiceIdx = 0;
}

void CycleSelectedCoopSave(int direction)
{
	if(gCoopSaveChoices.empty())
		RefreshCoopSaveChoices();
	if(gCoopSaveChoices.empty())
		return;
	const int n = static_cast<int>(gCoopSaveChoices.size());
	const int cur = static_cast<int>(gSelectedCoopSaveChoiceIdx);
	gSelectedCoopSaveChoiceIdx = static_cast<size_t>((cur + n + (direction % n)) % n);
	gSavedCoopSavePathPref = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx].savePath;
}

bool ImportSelectedSpSaveToCoop(std::string *outNotice)
{
	if(gSelectedCoopSaveChoiceIdx >= gCoopSaveChoices.size())
		return false;
	const auto &ch = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx];
	if(ch.source != coopsave::CoopStartSource::ImportSinglePlayerSlot)
		return false;
	const std::string prefix = GetActiveSavePrefixString();
	const bool upstate = QuestUpstate::Active();
	// Find first empty manual Co-op slot (1..8), else slot 1.
	int targetSlot = 1;
	const auto existing = coopsave::ScanCoopSlots(prefix, upstate);
	for(const auto &s : existing){
		if(s.source == coopsave::CoopStartSource::CoopManualSlot && s.health == coopsave::SlotHealth::Empty){
			targetSlot = s.slotIndex;
			break;
		}
	}
	std::string newPath;
	uint64_t newCampId = 0;
	const bool ok = coopsave::CloneSinglePlayerSlotToCoop(
		ch.savePath, prefix, targetSlot, upstate,
		gLocalPlayerName.empty() ? "HostVR" : gLocalPlayerName,
		static_cast<uint8_t>(gSelectedCoopDifficulty),
		gSelectedCoopSharedLives,
		&newPath, &newCampId);
	if(ok){
		RefreshCoopSaveChoices();
		for(size_t i = 0; i < gCoopSaveChoices.size(); ++i){
			if(gCoopSaveChoices[i].savePath == newPath){
				gSelectedCoopSaveChoiceIdx = i;
				break;
			}
		}
		if(gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size())
			gSavedCoopSavePathPref = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx].savePath;
		SaveMpConfigNow();
		if(outNotice) *outNotice = "CLONED SP SAVE TO CO-OP SLOT " + std::to_string(targetSlot);
	}else if(outNotice){
		*outNotice = "FAILED TO CLONE SP SAVE";
	}
	return ok;
}

bool DeleteSelectedCoopSave(std::string *outNotice)
{
	if(gSelectedCoopSaveChoiceIdx >= gCoopSaveChoices.size())
		return false;
	const auto &ch = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx];
	if(ch.source != coopsave::CoopStartSource::CoopAutosave &&
	   ch.source != coopsave::CoopStartSource::CoopManualSlot &&
	   ch.source != coopsave::CoopStartSource::CoopMirrorSlot)
		return false;
	const bool ok = coopsave::DeleteCoopSlot(ch.savePath);
	RefreshCoopSaveChoices();
	gSelectedCoopSaveChoiceIdx = 0;
	gSavedCoopSavePathPref.clear();
	SaveMpConfigNow();
	if(outNotice) *outNotice = ok ? "CO-OP SAVE DELETED" : "COULD NOT DELETE SAVE";
	return ok;
}

bool RequestTransferScriptLead(uint8_t newLeadPlayerId)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	if(gHostCoordinator && gHostCoordinator->Manifest().mode == GameModeId::StoryCoop)
		return gHostCoordinator->TransferScriptLead(newLeadPlayerId);
	return gClient->SendCoopLeadTransferRequest(newLeadPlayerId);
}

bool RequestSaveCoopCampaignNow(std::string *outNotice)
{
	return TriggerCoopSaveAndMirrorSync({}, /*isAutosave=*/false, outNotice);
}

bool IsStoryCoopActive()
{
	return gClient && gClient->GetState() == NetClientSession::State::Connected &&
	       gClient->ServerManifest().mode == GameModeId::StoryCoop;
}

bool IsLocalScriptLead()
{
	return gClient && gClient->IsLocalScriptLead();
}

bool GetActiveCoopScriptedCamera(float outPos[3], float outFwd[3], float outUp[3], float &outFovDeg)
{
	if(!gLocalApplyingScriptedCam || !gClient ||
	   gClient->GetState() != NetClientSession::State::Connected ||
	   gClient->ServerManifest().mode != GameModeId::StoryCoop ||
	   gClient->IsLocalScriptLead())
		return false;
	const CoopScriptedCameraState &sc = gClient->CurrentStoryCoopScriptedCamera();
	if(!sc.active)
		return false;
	if(outPos){
		outPos[0] = sc.pos.x;
		outPos[1] = sc.pos.y;
		outPos[2] = sc.pos.z;
	}
	if(outFwd){
		outFwd[0] = sc.forward.x;
		outFwd[1] = sc.forward.y;
		outFwd[2] = sc.forward.z;
	}
	if(outUp){
		outUp[0] = sc.up.x;
		outUp[1] = sc.up.y;
		outUp[2] = sc.up.z;
	}
	outFovDeg = std::clamp(sc.fovDeg, 20.0f, 120.0f);
	return true;
}

MpMenuSnapshotInput BuildMultiplayerMenuSnapshot(bool inMainMenu, bool includeSoloArcade)
{
	if(gCoopSaveChoices.empty())
		RefreshCoopSaveChoices();

	const UiSnapshot u = GetUiSnapshot();
	MpMenuSnapshotInput out{};
	out.inMainMenu = inMainMenu;
	out.offline = (u.role == SessionRole::Offline);
	out.isHost = (u.role == SessionRole::HostListenServer);
	out.isScriptLead = IsLocalScriptLead();
	out.connected = u.connected;
	out.includeSoloArcadeTab = includeSoloArcade;
	out.localEngineVariant = QuestUpstate::Active() ? EngineVariant::Upstate : EngineVariant::Classic;
	out.localWeaponVariant = WeaponTableVariant::StockGta3;
	out.localHostTier = LocalHostTier();
	out.statusText = u.statusText;
	out.roomCode = u.roomCode;
	{
		static std::string cachedIp;
		static uint32_t cachedAtMs = 0u;
		const uint32_t nowMs = SessionClockMs();
		if(cachedIp.empty() || nowMs - cachedAtMs >= 5000u){
			cachedAtMs = nowMs;
			cachedIp = GetPrimaryLocalLanIpv4();
		}
		out.localLanIp = cachedIp;
	}
	out.directHostIp = u.directHostIp;
	out.directPort = u.directPort;
	out.brokerIp = gBrokerIp;
	out.brokerPort = gBrokerPort;
	out.playerName = gLocalPlayerName;
	out.targetJoinRoomCode = u.targetJoinRoomCode;
	out.lobbyPassword = u.lobbyPassword;
	out.joinPassword = u.joinPassword;
	out.selectedMode = u.selectedMode;
	out.selectedArena = u.selectedArena;
	out.selectedTraffic = u.selectedTraffic;
	out.selectedWanted = u.selectedWanted;
	out.selectedMaxWantedStars = u.selectedMaxWantedStars;
	out.selectedMaxPlayers = gSelectedMaxPlayers;
	out.selectedCoopDifficulty = gSelectedCoopDifficulty;
	out.selectedCoopSharedLives = gSelectedCoopSharedLives;
	out.selectedCheatsAllowed = u.selectedCheatsAllowed;
	out.selectedUnlockAllIslands = u.selectedUnlockAllIslands;
	out.selectedInviteOnly = u.selectedInviteOnly;
	out.selectedStealthRuleset = u.selectedStealthRuleset;
	out.selectedFriendlyFire = u.selectedFriendlyFire;
	out.selectedMinPlayers = u.selectedMinPlayers;
	out.selectedTargetRounds = u.selectedTargetRounds;
	out.selectedKillLimit = u.selectedKillLimit;
	out.selectedTimeLimitMin = u.selectedTimeLimitMin;
	out.selectedObjectiveTarget = u.selectedObjectiveTarget;
	out.selectedRaceVehicleClass = u.selectedRaceVehicleClass;
	out.selectedRequireStrictEvenTeams = u.selectedRequireStrictEvenTeams;
	out.selectedVoice = u.selectedVoice;
	out.selectedVoiceInputMode = u.selectedVoiceInputMode;
	out.masterVoiceVolumePct = u.masterVoiceVolumePct;
	out.localMicTransmitting = u.localMicTransmitting;
	out.localMicCaptureReady = u.localMicCaptureReady;
	out.showPlayerNameplates = u.showPlayerNameplates;
	out.showMpHudStrip = gShowMpHudStrip;
	out.localPlayerId = u.localPlayerId;
	out.scriptLeadPlayerId = gClient ? gClient->ScriptLeadPlayerId() : kInvalidPlayerId;
	out.activePlayers = u.activePlayers;
	out.maxPlayers = u.maxPlayers;
	out.effectiveWantedStars = u.effectiveWantedStars;
	out.localTeamId = u.localTeamId;
	out.selectedQuickCommsIdx = gSelectedQuickCommsIdx;
	out.syncedEntityCount = u.syncedEntityCount;
	out.localAvatarName = u.localAvatarName;
	out.avatarLockedByMode = u.avatarLockedByMode;
	out.matchSummary = u.matchSummary;
	out.objectiveSummary = u.objectiveSummary;
	if(gClient && IsStoryCoopActive()){
		const auto &ms = gClient->CurrentStoryCoopMissionState();
		out.coopMissionSummary = (ms.phase == CoopMissionPhase::MissionActive)
			? (ms.missionTitle.empty() ? "MISSION ACTIVE" : ms.missionTitle)
			: "FREE ROAM (BETWEEN MISSIONS)";
	}
	out.waveState = u.waveState;
	out.matchState = u.matchState;
	if(gClient){
		out.mapVoteState = gClient->CurrentMapVoteState();
		out.localVotedMapOption = gLocalVotedMapOption;
	}
	out.coopActivityState = u.coopActivityState;
	if(gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size()){
		const auto &ch = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx];
		out.selectedCoopSaveLabel = ch.label;
		out.selectedCoopSaveIsExisting =
			(ch.source == coopsave::CoopStartSource::CoopAutosave ||
			 ch.source == coopsave::CoopStartSource::CoopManualSlot ||
			 ch.source == coopsave::CoopStartSource::CoopMirrorSlot);
		out.selectedCoopSaveIsImportSp =
			(ch.source == coopsave::CoopStartSource::ImportSinglePlayerSlot);
	}
	out.lanServers = u.lanServers;
	out.publicWanServers = gBrokerClient.PublicRooms();
	out.favoriteServers = u.favoriteServers;

	const auto &downedMap = gClient ? gClient->CurrentStoryCoopDownedStates()
	                                : std::unordered_map<uint8_t, CoopPlayerDownedState>{};
	for(const auto &r : u.scoreboard){
		MpMenuRosterEntry re{};
		re.playerId = r.playerId;
		re.teamId = r.teamId;
		re.name = r.name;
		re.kills = r.kills;
		re.deaths = r.deaths;
		re.score = r.score;
		re.alive = r.alive;
		re.isLead = (gClient && gClient->ScriptLeadPlayerId() == r.playerId);
		if(auto dit = downedMap.find(r.playerId); dit != downedMap.end())
			re.lifeState = dit->second.lifeState;
		for(const auto &pv : u.peerVoiceStates){
			if(pv.playerId == r.playerId){
				re.speaking = pv.speaking;
				re.muted = pv.muted;
				re.voiceVolumePct = pv.volumePct;
				break;
			}
		}
		out.roster.push_back(std::move(re));
	}

	out.soloArcadeMode = u.soloArcadeMode;
	out.soloArcadeMissionBlocked = u.soloArcadeMissionBlocked;
	out.soloWaveArena = u.soloWaveArena;
	out.soloRaceArena = u.soloRaceArena;
	out.soloRaceVehicleClass = u.soloRaceVehicleClass;
	out.soloRaceLaps = u.soloRaceLaps;
	out.soloArcadeSummary = u.soloArcadeSummary;
	out.soloArcadeNotice = u.soloArcadeNotice;
	out.spAllIslandsUnlocked = u.spAllIslandsUnlocked;
	out.spHighStarEvasionDecay = u.spHighStarEvasionDecay;
	out.quickSnapshotAvailable = u.quickSnapshotAvailable;
	out.quickSnapshotLabel = u.quickSnapshotLabel;
	out.canSaveQuickSnapshot = CanSaveQuickSnapshot();
	out.spPingActive = u.spPingActive;
	out.spPingDistanceM = u.spPingDistanceM;
	out.spAutoUnflipCar = u.spAutoUnflipCar;
	return out;
}

bool CycleMultiplayerMenuActionImpl(MpMenuRowAction action, int auxIndex, int direction,
                                    bool /*inMainMenu*/, std::string &outNotice)
{
	if(direction == 0) return false;
	EnsureMpConfigLoaded();
	const bool editableOffline = (gRole == SessionRole::Offline);
	const bool liveHostEditable = (gRole == SessionRole::HostListenServer &&
	                               gHostCoordinator &&
	                               gClient &&
	                               gClient->GetState() == NetClientSession::State::Connected);
	switch(action){
	case MpMenuRowAction::CycleMode:
		if(!editableOffline) return false;
		CycleSelectedMode(direction);
		return true;
	case MpMenuRowAction::CycleArena:
		if(!editableOffline) return false;
		CycleSelectedArena(direction);
		return true;
	case MpMenuRowAction::CycleCoopSaveSource: {
		const bool canEditCoopHost = (gRole == SessionRole::HostListenServer &&
		                              gHostCoordinator &&
		                              gHostCoordinator->Manifest().mode == GameModeId::StoryCoop);
		if(!editableOffline && !canEditCoopHost) return false;
		CycleSelectedCoopSave(direction);
		return true;
	}
	case MpMenuRowAction::CycleCoopDifficulty:
		if(!editableOffline) return false;
		CycleSelectedCoopDifficulty(direction);
		return true;
	case MpMenuRowAction::CycleCoopSharedLives:
		if(!editableOffline) return false;
		CycleSelectedCoopSharedLives(direction);
		return true;
	case MpMenuRowAction::CycleMaxPlayers:
		if(!editableOffline) return false;
		CycleSelectedMaxPlayers(direction);
		return true;
	case MpMenuRowAction::CycleTraffic:
		if(!editableOffline) return false;
		CycleSelectedTraffic(direction);
		return true;
	case MpMenuRowAction::CycleWanted:
		if(!editableOffline) return false;
		CycleSelectedWanted(direction);
		return true;
	case MpMenuRowAction::CycleMaxWanted:
		if(!editableOffline && !liveHostEditable) return false;
		CycleSelectedMaxWantedStars(direction);
		if(liveHostEditable){ HostApplyLiveHotReload(); outNotice = "LIVE MAX WANTED UPDATED"; }
		return true;
	case MpMenuRowAction::CycleUnlockIslands:
		if(!editableOffline) return false;
		CycleSelectedUnlockAllIslands(direction);
		return true;
	case MpMenuRowAction::CycleCheats:
		if(!editableOffline && !liveHostEditable) return false;
		CycleSelectedCheatsAllowed(direction);
		if(liveHostEditable){ HostApplyLiveHotReload(); outNotice = "LIVE CHEATS POLICY UPDATED"; }
		return true;
	case MpMenuRowAction::CycleStealthRuleset:
		if(!editableOffline) return false;
		CycleSelectedStealthRuleset(direction);
		return true;
	case MpMenuRowAction::CycleFriendlyFire:
		if(!editableOffline && !liveHostEditable) return false;
		CycleSelectedFriendlyFire(direction);
		if(liveHostEditable){ HostApplyLiveHotReload(); outNotice = "LIVE FRIENDLY FIRE UPDATED"; }
		return true;
	case MpMenuRowAction::CycleMinPlayers:
		if(!editableOffline) return false;
		CycleSelectedMinPlayers(direction);
		return true;
	case MpMenuRowAction::CycleTargetRounds:
		if(!editableOffline) return false;
		CycleSelectedTargetRounds(direction);
		return true;
	case MpMenuRowAction::CycleKillLimit:
		if(!editableOffline && !liveHostEditable) return false;
		CycleSelectedKillLimit(direction);
		if(liveHostEditable){ HostApplyLiveHotReload(); outNotice = "LIVE KILL LIMIT UPDATED"; }
		return true;
	case MpMenuRowAction::CycleTimeLimit:
		if(!editableOffline && !liveHostEditable) return false;
		CycleSelectedTimeLimitMin(direction);
		if(liveHostEditable){ HostApplyLiveHotReload(); outNotice = "LIVE TIME LIMIT UPDATED"; }
		return true;
	case MpMenuRowAction::CycleObjectiveTarget:
		if(!editableOffline) return false;
		CycleSelectedObjectiveTarget(direction);
		return true;
	case MpMenuRowAction::CycleRaceVehicleClass:
		if(!editableOffline) return false;
		CycleSelectedRaceVehicleClass(direction);
		return true;
	case MpMenuRowAction::CycleStrictEvenTeams:
		if(!editableOffline) return false;
		CycleSelectedStrictEvenTeams(direction);
		return true;
	case MpMenuRowAction::CycleInviteOnly:
		if(!editableOffline && !liveHostEditable) return false;
		CycleSelectedInviteOnly(direction);
		if(liveHostEditable){ HostApplyLiveHotReload(); outNotice = "LIVE INVITE-ONLY UPDATED"; }
		return true;
	case MpMenuRowAction::CycleLobbyPassword:
		if(!editableOffline && !liveHostEditable) return false;
		CycleLobbyPasswordPreset(direction);
		if(liveHostEditable){ HostApplyLiveHotReload(); outNotice = "LIVE LOBBY PASSWORD UPDATED"; }
		return true;
	case MpMenuRowAction::CycleJoinPassword:
		if(!editableOffline) return false;
		CycleJoinPasswordPreset(direction);
		return true;
	case MpMenuRowAction::SwitchTeam: {
		if(!gClient || gClient->GetState() != NetClientSession::State::Connected) return false;
		RequestSelectTeam(static_cast<uint8_t>((gClient->LocalTeamId() + 1u) % 2u));
		return true;
	}
	case MpMenuRowAction::CycleVoice:
		CycleVoiceMode(direction);
		return true;
	case MpMenuRowAction::CycleVoiceInputMode:
		CycleVoiceInputMode(direction);
		return true;
	case MpMenuRowAction::CycleMasterVoiceVolume:
		CycleMasterVoiceVolume(direction);
		return true;
	case MpMenuRowAction::CycleNameplates:
		CycleShowPlayerNameplates(direction);
		return true;
	case MpMenuRowAction::CycleMpHudStrip:
		CycleShowMpHudStrip(direction);
		return true;
	case MpMenuRowAction::CycleAvatarModel:
		CycleLocalAvatarModel(direction);
		return true;
	case MpMenuRowAction::CyclePeerVoiceVolume:
		if(auxIndex >= 0 && auxIndex < 255){
			CyclePeerVoiceVolume(static_cast<uint8_t>(auxIndex), direction);
			return true;
		}
		return false;
	case MpMenuRowAction::CycleCoopActivity:
		CycleCoopActivity(direction);
		return true;
	case MpMenuRowAction::SendQuickComms:
		CycleSelectedQuickComms(direction);
		return true;
	case MpMenuRowAction::CycleDirectIpOctet: {
		if(!editableOffline) return false;
		std::string ip = gDirectHostIp;
		size_t lastDot = ip.rfind('.');
		if(lastDot == std::string::npos || ip == "127.0.0.1"){
			const std::string localIp = GetPrimaryLocalLanIpv4();
			const size_t ld = localIp.rfind('.');
			if(ld != std::string::npos){
				ip = localIp.substr(0, ld + 1) + "1";
				lastDot = ld;
			}
		}
		if(lastDot != std::string::npos){
			int octet = std::atoi(ip.c_str() + lastDot + 1);
			if(octet < 1 || octet > 254) octet = 1;
			octet = ((octet - 1 + direction) % 254 + 254) % 254 + 1;
			SetDirectConnectTarget(ip.substr(0, lastDot + 1) + std::to_string(octet), gDirectPort);
			return true;
		}
		return false;
	}
	case MpMenuRowAction::EditDirectPort: {
		if(!editableOffline) return false;
		int p = static_cast<int>(gDirectPort) + direction;
		if(p < 1024) p = 65535;
		if(p > 65535) p = 1024;
		SetDirectConnectTarget(gDirectHostIp, static_cast<uint16_t>(p));
		return true;
	}
	case MpMenuRowAction::SoloCycleWaveArena:
		if(!editableOffline) return false;
		CycleSoloWaveArena(direction);
		return true;
	case MpMenuRowAction::SoloCycleRaceArena:
		if(!editableOffline) return false;
		CycleSoloRaceArena(direction);
		return true;
	case MpMenuRowAction::SoloCycleRaceVehicle:
		if(!editableOffline) return false;
		CycleSoloRaceVehicleClass(direction);
		return true;
	case MpMenuRowAction::SoloCycleRaceLaps:
		if(!editableOffline) return false;
		CycleSoloRaceLaps(direction);
		return true;
	case MpMenuRowAction::SoloToggleAllIslands:
		if(!editableOffline) return false;
		ToggleSinglePlayerAllIslandsUnlocked();
		return true;
	case MpMenuRowAction::SoloToggleEvasionDecay:
		if(!editableOffline) return false;
		ToggleSinglePlayerHighStarEvasionDecay();
		return true;
	case MpMenuRowAction::SoloToggleAutoUnflip:
		if(!editableOffline) return false;
		ToggleSinglePlayerAutoUnflipCar();
		return true;
	default:
		(void)outNotice;
		return false;
	}
}

bool CycleMultiplayerMenuAction(MpMenuRowAction action, int auxIndex, int direction,
                                bool inMainMenu, std::string &outNotice)
{
	const bool changed = CycleMultiplayerMenuActionImpl(action, auxIndex, direction, inMainMenu, outNotice);
	if(changed &&
	   action != MpMenuRowAction::SwitchTeam &&
	   action != MpMenuRowAction::CyclePeerVoiceVolume &&
	   action != MpMenuRowAction::CycleCoopActivity &&
	   action != MpMenuRowAction::CycleAvatarModel &&
	   action != MpMenuRowAction::SoloCycleWaveArena &&
	   action != MpMenuRowAction::SoloCycleRaceArena &&
	   action != MpMenuRowAction::SoloCycleRaceVehicle &&
	   action != MpMenuRowAction::SoloCycleRaceLaps &&
	   action != MpMenuRowAction::SoloToggleAllIslands &&
	   action != MpMenuRowAction::SoloToggleEvasionDecay &&
	   action != MpMenuRowAction::SoloToggleAutoUnflip){
		SaveMpConfigNow();
	}
	return changed;
}

bool ActivateMultiplayerMenuAction(MpMenuRowAction action, int auxIndex,
                                   bool inMainMenu, bool /*skipConfirm*/, std::string &outNotice)
{
	if(action == MpMenuRowAction::CycleDirectIpOctet)
		return CycleMultiplayerMenuAction(action, auxIndex, 10, inMainMenu, outNotice);
	if(action == MpMenuRowAction::SendQuickComms){
		if(SendQuickCommsCallout(gSelectedQuickCommsIdx)){
			outNotice = std::string("SENT: ") + QuickCommsLabel(gSelectedQuickCommsIdx);
			return true;
		}
		return false;
	}
	if(CycleMultiplayerMenuAction(action, auxIndex, 1, inMainMenu, outNotice))
		return true;

	const UiSnapshot snap = GetUiSnapshot();
	switch(action){
	case MpMenuRowAction::CancelConnect:
		if(CancelPendingConnect()){
			outNotice = "CONNECTION CANCELLED";
			return true;
		}
		return false;
	case MpMenuRowAction::HostOrDisconnect:
		if(snap.role == SessionRole::Offline){
			if(gSelectedMode == GameModeId::StoryCoop &&
			   gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size()){
				const auto &ch = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx];
				if(ch.source == coopsave::CoopStartSource::ImportSinglePlayerSlot){
					// Automatically clone selected SP save into a Co-op slot before launching!
					std::string cloneMsg;
					if(!ImportSelectedSpSaveToCoop(&cloneMsg)){
						outNotice = cloneMsg;
						return false;
					}
				}else if(!ch.savePath.empty() && !VerifyTempSaveFile(ch.savePath)){
					outNotice = "SAVE CORRUPT (MISSING PLAYER DATA)";
					return false;
				}
			}
			RequestHostWithReload(gSelectedMode, gSelectedArena, kDefaultGamePort);
			outNotice = "LAUNCHING HOST SESSION...";
			return true;
		}
		RequestDisconnectToMainMenuOrSpWithReload();
		outNotice = gEnteredMpFromMainMenu ? "RETURNING TO MAIN MENU..." : "RETURNING TO SINGLEPLAYER...";
		return true;
	case MpMenuRowAction::ReloadStoryCoopWorld: {
		if(gRole != SessionRole::HostListenServer || !gHostCoordinator ||
		   gHostCoordinator->Manifest().mode != GameModeId::StoryCoop){
			outNotice = "STORY CO-OP HOST ONLY";
			return false;
		}
		if(gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size() &&
		   gCoopSaveChoices[gSelectedCoopSaveChoiceIdx].source == coopsave::CoopStartSource::ImportSinglePlayerSlot){
			std::string cloneMsg;
			if(!ImportSelectedSpSaveToCoop(&cloneMsg)){
				outNotice = cloneMsg;
				return false;
			}
		}
		std::string savePath;
		uint64_t campId = 0;
		if(gSelectedCoopSaveChoiceIdx < gCoopSaveChoices.size()){
			const auto &ch = gCoopSaveChoices[gSelectedCoopSaveChoiceIdx];
			if(ch.source == coopsave::CoopStartSource::CoopAutosave ||
			   ch.source == coopsave::CoopStartSource::CoopManualSlot ||
			   ch.source == coopsave::CoopStartSource::CoopMirrorSlot){
				savePath = ch.savePath;
				campId = ch.campaignId;
			}
		}
		if(!RequestReloadStoryCoopHostWorld(savePath, campId, false)){
			outNotice = (!savePath.empty() && !VerifyTempSaveFile(savePath))
				? "SAVE CORRUPT (MISSING PLAYER DATA)"
				: "WORLD RELOAD UNAVAILABLE";
			return false;
		}
		outNotice = savePath.empty() ? "STARTING NEW CO-OP GAME..." : "LOADING CO-OP SAVE...";
		return true;
	}
	case MpMenuRowAction::ImportSpSaveToCoop:
		return ImportSelectedSpSaveToCoop(&outNotice);
	case MpMenuRowAction::DeleteSelectedCoopSave:
		return DeleteSelectedCoopSave(&outNotice);
	case MpMenuRowAction::ScanLan:
		TriggerLanScan(true);
		outNotice = "SCANNING LAN (UDP 23315)...";
		return true;
	case MpMenuRowAction::DirectConnect:
		RequestJoinWithReload(snap.directHostIp, snap.directPort);
		outNotice = "JOINING " + snap.directHostIp + "...";
		return true;
	case MpMenuRowAction::JoinRoomCode: {
		const std::string code = !snap.targetJoinRoomCode.empty()
			? snap.targetJoinRoomCode
			: (!snap.lanServers.empty() ? snap.lanServers[0].beacon.roomCode : "");
		if(code.empty()){
			outNotice = "NO MATCHING ROOM CODE";
			return false;
		}
		RequestJoinByRoomCodeWithReload(code);
		outNotice = "JOINING ROOM " + code + "...";
		return true;
	}
	case MpMenuRowAction::JoinLanServer:
		if(auxIndex >= 0 && auxIndex < static_cast<int>(snap.lanServers.size())){
			const auto &srv = snap.lanServers[auxIndex];
			RequestJoinWithReload(srv.hostIp, srv.beacon.gamePort);
			outNotice = "JOINING " + (srv.beacon.serverName.empty() ? srv.hostIp : srv.beacon.serverName) + "...";
			return true;
		}
		return false;
	case MpMenuRowAction::RefreshWanDirectory:
		TriggerWanDirectoryRefresh();
		outNotice = gBrokerIp.empty() ? "SET WAN BROKER FIRST" : ("REFRESHING WAN (" + gBrokerIp + ")...");
		return !gBrokerIp.empty();
	case MpMenuRowAction::JoinPublicWanServer: {
		const auto &wanList = gBrokerClient.PublicRooms();
		if(auxIndex >= 0 && auxIndex < static_cast<int>(wanList.size())){
			const auto &ws = wanList[auxIndex];
			RequestJoinByRoomCodeWithReload(ws.roomCode);
			outNotice = "JOINING WAN " + (ws.serverName.empty() ? ws.roomCode : ws.serverName) + "...";
			return true;
		}
		return false;
	}
	case MpMenuRowAction::CastMapVote:
		if(auxIndex >= 0 && auxIndex < static_cast<int>(MapVoteState::kMaxOptions) &&
		   CastPostMatchMapVote(static_cast<uint8_t>(auxIndex))){
			outNotice = "VOTED FOR OPTION " + std::to_string(auxIndex + 1);
			return true;
		}
		return false;
	case MpMenuRowAction::SaveFavorite:
		if(SaveCurrentTargetAsFavorite()){
			outNotice = "SAVED FAVORITE " + snap.directHostIp;
			return true;
		}
		return false;
	case MpMenuRowAction::JoinFavorite:
		if(auxIndex >= 0 && auxIndex < static_cast<int>(snap.favoriteServers.size())){
			const auto &fav = snap.favoriteServers[auxIndex];
			SetJoinPassword(fav.password);
			gPendingExpectedServerKeyFingerprint = fav.serverKeyFingerprint;
			if(!fav.brokerIp.empty())
				SetBrokerEndpoint(fav.brokerIp, fav.brokerPort);
			if(!fav.hostIp.empty())
				RequestJoinWithReload(fav.hostIp, fav.port);
			else
				RequestJoinByRoomCodeWithReload(fav.roomCode);
			outNotice = "JOINING " + fav.name + "...";
			return true;
		}
		return false;
	case MpMenuRowAction::DeleteFavorite:
		if(auxIndex >= 0 && RemoveFavoriteServer(static_cast<size_t>(auxIndex))){
			outNotice = "REMOVED FAVORITE";
			return true;
		}
		return false;
	case MpMenuRowAction::EditPlayerName:
	case MpMenuRowAction::EditRoomCode:
	case MpMenuRowAction::EditBrokerIp:
		outNotice = "USE PAUSE/MAIN MP KEYBOARD TO TYPE";
		return false;
	case MpMenuRowAction::TransferLeadToPeer:
		if(auxIndex >= 0 && auxIndex < 255 && RequestTransferScriptLead(static_cast<uint8_t>(auxIndex))){
			outNotice = "TRANSFERRED SCRIPT LEAD TO P" + std::to_string(auxIndex);
			return true;
		}
		return false;
	case MpMenuRowAction::SaveCoopCampaignNow:
		return RequestSaveCoopCampaignNow(&outNotice);
	case MpMenuRowAction::SendPing:
		if(snap.connected && SendTacticalPingAtAimOrPos()){
			outNotice = "3D TACTICAL PING SENT";
			return true;
		}
		return false;
	case MpMenuRowAction::ResetRaceCar:
		if(ResetLocalRaceVehicle()){
			outNotice = "RACE VEHICLE RESET";
			return true;
		}
		return false;
	case MpMenuRowAction::HostForceStart:
		if(HostForceStartMatch()){
			outNotice = "FORCE STARTED MATCH";
			return true;
		}
		return false;
	case MpMenuRowAction::HostRestartMatch:
		if(HostRestartMatch()){
			outNotice = "MATCH RESTARTED";
			return true;
		}
		return false;
	case MpMenuRowAction::HostAutoBalance:
		if(HostAutoBalanceTeams()){
			outNotice = "TEAMS AUTO-BALANCED";
			return true;
		}
		return false;
	case MpMenuRowAction::HostKickPeer:
		if(auxIndex >= 0 && auxIndex < 255 && HostKickPlayer(static_cast<uint8_t>(auxIndex))){
			outNotice = "KICKED P" + std::to_string(auxIndex);
			return true;
		}
		return false;
	case MpMenuRowAction::HostBanPeer:
		if(auxIndex >= 0 && auxIndex < 255 && HostBanPlayer(static_cast<uint8_t>(auxIndex))){
			outNotice = "BANNED P" + std::to_string(auxIndex);
			return true;
		}
		return false;
	case MpMenuRowAction::SoloStopArcade:
		if(StopSoloArcade()){ outNotice = "SOLO ARCADE STOPPED"; return true; }
		return false;
	case MpMenuRowAction::SoloStartWave:
		outNotice = StartSoloWaveSurvival(snap.soloWaveArena) ? "SOLO WAVE SURVIVAL STARTED" : "FINISH STORY MISSION FIRST";
		return true;
	case MpMenuRowAction::SoloStartRampage:
		outNotice = StartSoloSideActivity(CoopActivityKind::Rampage) ? "SOLO RAMPAGE STARTED" : "FINISH STORY MISSION FIRST";
		return true;
	case MpMenuRowAction::SoloStartVigilante:
		outNotice = StartSoloSideActivity(CoopActivityKind::Vigilante) ? "SOLO VIGILANTE STARTED" : "FINISH STORY MISSION FIRST";
		return true;
	case MpMenuRowAction::SoloStartParamedic:
		outNotice = StartSoloSideActivity(CoopActivityKind::Paramedic) ? "SOLO PARAMEDIC STARTED" : "FINISH STORY MISSION FIRST";
		return true;
	case MpMenuRowAction::SoloStartFirefighter:
		outNotice = StartSoloSideActivity(CoopActivityKind::Firefighter) ? "SOLO FIREFIGHTER STARTED" : "FINISH STORY MISSION FIRST";
		return true;
	case MpMenuRowAction::SoloStartTaxi:
		outNotice = StartSoloSideActivity(CoopActivityKind::Taxi) ? "SOLO TAXI STARTED" : "FINISH STORY MISSION FIRST";
		return true;
	case MpMenuRowAction::SoloStartRace:
		outNotice = StartSoloStreetRace(snap.soloRaceArena, snap.soloRaceVehicleClass, snap.soloRaceLaps)
			? "SOLO STREET RACE STARTED" : "FINISH STORY MISSION FIRST";
		return true;
	case MpMenuRowAction::SoloResetRaceCar:
		if(ResetSoloRaceVehicle()){ outNotice = "RACE VEHICLE RESET"; return true; }
		return false;
	case MpMenuRowAction::SoloSaveQuickSnapshot:
		outNotice = SaveQuickSnapshot() ? "QUICK SNAPSHOT SAVED" : "SNAPSHOT UNAVAILABLE RIGHT NOW";
		return true;
	case MpMenuRowAction::SoloRestoreQuickSnapshot:
		outNotice = RequestRestoreQuickSnapshot() ? "RESTORING QUICK SNAPSHOT..." : "NO QUICK SNAPSHOT SAVED";
		return true;
	case MpMenuRowAction::SoloPlacePing:
		if(SendTacticalPingAtAimOrPos()){ outNotice = "3D TACTICAL PING PLACED"; return true; }
		return false;
	case MpMenuRowAction::SoloClearPing:
		if(ClearLocalTacticalPing()){ outNotice = "3D PING CLEARED"; return true; }
		return false;
	case MpMenuRowAction::SoloUnflipCar:
		outNotice = UnflipOrResetLocalVehicle() ? "VEHICLE UNFLIPPED" : "NO NEARBY CAR TO UNFLIP";
		return true;
	default:
		return false;
	}
}

} // namespace NetGameSession
