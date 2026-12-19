#include "common.h"
#include "NetGameSession.h"
#include "NetCoordinator.h"
#include "NetDiscovery.h"
#include "NetMatchRules.h"
#include "NetObjectiveModes.h"
#include "NetQuantize.h"
#include "NetRoomBroker.h"
#include "NetSpawnResolver.h"
#include "NetTransport.h"
#include "NetVoiceChat.h"
#include "NetVoiceSpatializer.h"
#include "NetVrPassenger.h"
#include "NetVrRigCodec.h"
#include "NetWaveSurvival.h"
#include "VrScriptingRuntime.h"
#include "QuestAmbientCamera.h"
#include "QuestPagerInbox.h"
#include "QuestTrafficVisibility.h"
#include "QuestUpstate.h"
#include "ModelSets.h"
#include "OculusVR.h"
#include "VrBodyIK.h"
#include "VrRemoteBodyIK.h"
#include "AnimBlendAssociation.h"
#include "AudioManager.h"
#include "Automobile.h"
#include "Camera.h"
#include "CarCtrl.h"
#include "CivilianPed.h"
#include "Clock.h"
#include "ColPoint.h"
#include "Collision.h"
#include "Game.h"
#include "ModelIndices.h"
#include "Pad.h"
#include "PathFind.h"
#include "Ped.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "Pools.h"
#include "Population.h"
#include "Radar.h"
#include "Streaming.h"
#include "Timer.h"
#include "Vehicle.h"
#include "Wanted.h"
#include "WaterLevel.h"
#include "World.h"
#include "Zones.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <unordered_map>
#include <unordered_set>

extern int GetVrCheatCount(void);
extern bool GetVrCheatToggleState(int index, bool *enabled);
extern bool ActivateVrCheat(int index);

namespace NetGameSession {

namespace {

using namespace lcvr::net;

struct RemoteAvatarProxy {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	CPed *ped = nullptr;
	int32 radarBlip = 0;
	bool radarBlipVisible = false;
	uint32_t lastSeenMs = 0;
	uint32_t lastLoudFireMs = 0;
	bool hasFiredLoud = false;
	NetVrRigSnapshot lastSampled{};
};

struct SyncedWorldEntityProxy {
	uint16_t entityId = kInvalidEntityId;
	NetEntityKind kind = NetEntityKind::Vehicle;
	int32 poolRef = -1; // CPools::GetVehicleRef or CPools::GetPedRef
};

constexpr GameModeId kSelectableModes[] = {
	GameModeId::FreeRoamNoTraffic,
	GameModeId::FreeRoamCoop,
	GameModeId::WaveSurvival,
	GameModeId::FenTy0_Deathmatch,
	GameModeId::FenTy1_DeathmatchStealth,
	GameModeId::FenTy2_TeamDeathmatch,
	GameModeId::FenTy3_TeamDeathmatchStealth,
	GameModeId::FenTy4_StashTheCash,
	GameModeId::FenTy5_CaptureTheFlag,
	GameModeId::FenTy6_RatRace,
	GameModeId::FenTy7_Domination,
	GameModeId::GtaRace,
	GameModeId::CopsAndCrooks
};

constexpr ArenaMapId kSelectableArenas[] = {
	ArenaMapId::LibertyCity,
	ArenaMapId::Portland,
	ArenaMapId::RedLight,
	ArenaMapId::Chinatown,
	ArenaMapId::TheTower,
	ArenaMapId::TheSewer,
	ArenaMapId::IndustrialPark,
	ArenaMapId::TheDocks,
	ArenaMapId::Staunton
};

SessionRole gRole = SessionRole::Offline;
GameModeId gSelectedMode = GameModeId::FenTy0_Deathmatch;
ArenaMapId gSelectedArena = ArenaMapId::RedLight;
TrafficDensityMode gSelectedTraffic = TrafficDensityMode::Off;
WantedPolicy gSelectedWanted = WantedPolicy::Disabled;
uint8_t gSelectedMaxWantedStars = 6;
bool gSelectedCheatsAllowed = false;
VoiceChannelMode gSelectedVoice = VoiceChannelMode::Off;
std::string gDirectHostIp = "127.0.0.1";
uint16_t gDirectPort = kDefaultGamePort;
std::string gBrokerIp;
uint16_t gBrokerPort = kDefaultBrokerPort;
std::string gTargetJoinRoomCode;
std::string gPendingBrokerLookupCode;
std::array<uint8_t, 16> gHostBrokerToken{};
uint32_t gLastBrokerRegisterMs = 0;
std::string gStatusText = "OFFLINE";
bool gBoundaryWarning = false;

std::unique_ptr<NetCoordinator> gHostCoordinator;
std::unique_ptr<NetClientSession> gClient;
LanDiscoveryResponder gLanResponder;
LanDiscoveryScanner gLanScanner;
NetRoomBrokerClient gBrokerClient;
ArenaPickupManager gPickups;

std::unordered_map<uint8_t, RemoteAvatarProxy> gRemoteProxies;
std::unordered_map<uint16_t, SyncedWorldEntityProxy> gWorldEntities;
std::unordered_map<int32, uint16_t> gVehRefToNetId;
std::unordered_map<uint8_t, SpeakerSpatialStream> gVoiceStreams;
int32 gObjectiveRadarBlip = 0;
Vec3 gLastObjectiveBlipPos{};
bool gHasObjectiveBlipPos = false;
int32 gPingRadarBlip = 0;
uint32_t gPingBlipExpireMs = 0;
uint16_t gLastNotifiedObjectiveRound = 0;
bool gLastNotifiedObjectiveEnded = false;
std::chrono::steady_clock::time_point gSessionStart;
uint32_t gLastRigSendMs = 0;
uint32_t gLastAmbientSendMs = 0;
uint16_t gLocalRigSeq = 0;
size_t gProcessedDamageEvents = 0;
uint8_t gLastReportedWantedStars = 0;
uint16_t gLastNotifiedWave = 0;
bool gLastNotifiedIntermission = false;
bool gInitialArenaSpawnDone = false;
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

uint32_t SessionClockMs()
{
	if(gRole == SessionRole::Offline)
		return CTimer::GetTimeInMilliseconds();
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

SessionManifest BuildLocalManifest(GameModeId mode, ArenaMapId arena)
{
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
	m.wanted = gSelectedWanted;
	m.maxWantedStars = std::clamp<uint8_t>(gSelectedMaxWantedStars, 1u, 6u);
	m.allowCheats = gSelectedCheatsAllowed;
	m.locomotion = IsPvpCombatMode(mode)
		? LocomotionPolicy::PvpCooldownDash
		: LocomotionPolicy::UnrestrictedDash;
	m.hostTier = LocalHostTier();
	m.mode = mode;
	m.arena = arena;
	m.maxPlayers = MaxPlayersForTier(m.hostTier);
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

	snap.rootPos = { pos.x, pos.y, pos.z };
	snap.velocity = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
	snap.bodyYawRad = yaw;
	snap.crouchFraction = player->bIsDucking ? 1.0f : 0.0f;
	snap.postureFlags = VR_POSTURE_ALIVE;
	if(!player->bIsInTheAir) snap.postureFlags |= VR_POSTURE_GROUNDED;
	if(player->m_nMoveState == PEDMOVE_SPRINT) snap.postureFlags |= VR_POSTURE_SPRINTING;
	if(OculusVR::IsTrackedWeaponLaserEnabled()) snap.postureFlags |= VR_POSTURE_LASER_ON;
	if(OculusVR::IsTrackedScopeActive()) snap.postureFlags |= VR_POSTURE_SCOPE_AIM;

	const Quat invBodyQ = InverseYawQuat(yaw);
	const CMatrix &camMat = TheCamera.GetMatrix();
	const Vec3 headLocal = WorldToBodyLocal(camMat.GetPosition(), pos, yaw);
	snap.headLocalOffset = ClampHeadLocalOffset({ headLocal.x, headLocal.y, headLocal.z - 1.62f });
	snap.headRot = VrRemoteBodyIK::MulQuat(invBodyQ, MatrixToQuat(camMat));

	auto fillHand = [&](int handIdx, NetVrHandPose &out) {
		CMatrix handMat;
		float grip = 0.0f, trigger = 0.0f;
		if(OculusVR::GetTrackedVisualHandMatrix(handIdx, &handMat, &grip, &trigger)){
			out.localPos = WorldToBodyLocal(handMat.GetPosition(), pos, yaw);
			out.localRot = VrRemoteBodyIK::MulQuat(invBodyQ, MatrixToQuat(handMat));
			out.grip = grip;
			out.trigger = trigger;
			if(OculusVR::IsTrackedWeaponHeld(handIdx)){
				out.propKind = VrHandPropKind::Weapon;
				const int slot = OculusVR::GetHeldWeaponSlot(handIdx);
				out.weaponType = static_cast<uint8_t>(std::max(0, OculusVR::GetVrWeaponTypeForSlot(slot)));
			}else if(OculusVR::IsImmersiveSteeringHandleGrabbed(handIdx)){
				out.propKind = VrHandPropKind::SteeringWheel;
			}else if(OculusVR::IsImmersiveBikeHandleGrabbed(handIdx)){
				out.propKind = VrHandPropKind::BikeHandlebar;
			}else{
				out.propKind = VrHandPropKind::Unarmed;
			}
		}
	};
	fillHand(0, snap.leftHand);
	fillHand(1, snap.rightHand);

	if(gClient && gClient->LocalVehicleId() != kInvalidEntityId && gClient->LocalVehicleSeat() < 4){
		snap.inVehicle = true;
		snap.vehicleNetId = gClient->LocalVehicleId();
		snap.vehicleSeat = gClient->LocalVehicleSeat();
	}else if(player->InVehicle() && player->m_pMyVehicle != nil){
		snap.inVehicle = true;
		snap.vehicleSeat = 0;
	}
	return snap;
}

void DestroyProxy(RemoteAvatarProxy &proxy)
{
	if(proxy.radarBlip != 0){
		CRadar::ClearBlip(proxy.radarBlip);
		proxy.radarBlip = 0;
		proxy.radarBlipVisible = false;
	}
	if(proxy.ped != nil){
		VrBodyIK::UnregisterRemoteRig(proxy.ped);
		CWorld::Remove(proxy.ped);
		delete proxy.ped;
		proxy.ped = nil;
	}
}

void DestroyAllWorldEntities()
{
	CVehiclePool *vPool = CPools::GetVehiclePool();
	CPedPool *pPool = CPools::GetPedPool();
	for(const auto &kv : gWorldEntities){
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
}

void DestroyAllProxies()
{
	for(auto &kv : gRemoteProxies)
		DestroyProxy(kv.second);
	gRemoteProxies.clear();
	DestroyAllWorldEntities();
	gVoiceStreams.clear();
	if(gObjectiveRadarBlip != 0){
		CRadar::ClearBlip(gObjectiveRadarBlip);
		gObjectiveRadarBlip = 0;
		gHasObjectiveBlipPos = false;
	}
	if(gPingRadarBlip != 0){
		CRadar::ClearBlip(gPingRadarBlip);
		gPingRadarBlip = 0;
		gPingBlipExpireMs = 0;
	}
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

CPed *SpawnRemoteProxyPed(const Vec3 &pos, int32 modelIndex = MI_MALE01)
{
	if(!CStreaming::HasModelLoaded(modelIndex)){
		CStreaming::RequestModel(modelIndex, STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
	}
	if(!CStreaming::HasModelLoaded(modelIndex))
		return nil;

	CCivilianPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, modelIndex);
	if(ped == nil)
		return nil;
	ped->SetPosition(ClampToSafeWorldSectorBounds(pos));
	ped->SetObjective(OBJECTIVE_NONE);
	ped->SetIdle();
	ped->CharCreatedBy = MISSION_CHAR;
	ped->bUsesCollision = true;
	CWorld::Add(ped);
	return ped;
}

bool IsLawEnforcementVehicleModel(int32 model);

CVehicle *SpawnSyncedVehicle(uint16_t modelId, const Vec3 &pos)
{
	if(!CStreaming::HasModelLoaded(modelId)){
		CStreaming::RequestModel(modelId, STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
	}
	if(!CStreaming::HasModelLoaded(modelId))
		return nil;
	CAutomobile *car = new CAutomobile(modelId, MISSION_VEHICLE);
	if(car == nil)
		return nil;
	car->SetPosition(ClampToSafeWorldSectorBounds(pos));
	car->SetStatus(STATUS_ABANDONED);
	car->m_nDoorLock = CARLOCK_UNLOCKED;
	car->m_bSirenOrAlarm = IsLawEnforcementVehicleModel(modelId);
	CWorld::Add(car);
	return car;
}

void ApplyMultiplayerWorldPolicies(bool active, TrafficDensityMode traffic,
                                   HostTier lowestTier, uint8_t playerCount)
{
	QuestSetMultiplayerMissionless(active);
	if(!active){
		QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
		QuestTrafficVisibility::ClearMultiplayerClusterCaps();
		return;
	}
	if(traffic == TrafficDensityMode::Off){
		QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
		QuestTrafficVisibility::ClearMultiplayerClusterCaps();
	}else{
		QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
		const auto q = ComputeClusterSpawnQuota(lowestTier, traffic, std::max<uint8_t>(1, playerCount));
		QuestTrafficVisibility::SetMultiplayerClusterCaps(true, q.perClientVehicles, q.perClientPeds);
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
		if(kv.second.ped == nil) continue;
		const CVector p = kv.second.ped->GetPosition();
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
	player->SetPedState(PED_IDLE);
	player->SetMoveState(PEDMOVE_STILL);
	player->SetMoveAnim();
	if(wasInVehicle){
		CWorld::Remove(player);
		CWorld::Add(player);
		AudioManager.PlayerJustLeftCar();
	}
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
		candidateSeeds.push_back(clamped);
	}
	for(const Vec3 &s : seeds)
		candidateSeeds.push_back(s);

	Re3SpawnQueryState st{};
	st.ignoreEntity = veh;
	const float maxRoadR = std::max(8.0f, bounds.radiusMeters - 6.0f);
	const float maxRoadRSq = maxRoadR * maxRoadR;
	const float baseOffset = std::max(0.75f, veh->GetDistanceFromCentreOfMassToBaseOfModel());
	static constexpr float kRoadOffsets[5][2] = {
		{ 0.0f, 0.0f }, { 4.0f, 0.0f }, { -4.0f, 0.0f }, { 0.0f, 4.0f }, { 0.0f, -4.0f }
	};

	for(const Vec3 &seed : candidateSeeds){
		Re3EnsureSceneLoaded(seed, &st);
		Vec3 carNode{};
		if(!Re3FindClosestCarNode(seed, 115.0f, carNode, &st))
			continue;
		if(!bounds.openWorld){
			const float ndx = carNode.x - bounds.centerX;
			const float ndy = carNode.y - bounds.centerY;
			if(ndx * ndx + ndy * ndy > maxRoadRSq)
				continue;
		}
		Re3EnsureSceneLoaded(carNode, &st);

		for(const auto &off : kRoadOffsets){
			const float rx = carNode.x + off[0];
			const float ry = carNode.y + off[1];
			if(!bounds.openWorld){
				const float rdx = rx - bounds.centerX;
				const float rdy = ry - bounds.centerY;
				if(rdx * rdx + rdy * rdy > maxRoadRSq)
					continue;
			}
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
			CWorld::Add(veh);
			player->SetPosition(dest);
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
		if(kv.second.ped != nil)
			protectedPeds.insert(kv.second.ped);
	}
	for(const auto &kv : gWorldEntities){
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

void SyncWorldEntitiesAndPassengers(uint32_t nowMs)
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;

	CVehiclePool *vPool = CPools::GetVehiclePool();
	CPedPool *pPool = CPools::GetPedPool();
	const auto &known = gClient->KnownEntities();

	// 1. Remove local proxies whose NetEntityId was despawned by the coordinator.
	for(auto it = gWorldEntities.begin(); it != gWorldEntities.end(); ){
		if(known.find(it->first) == known.end()){
			if(it->second.kind == NetEntityKind::Vehicle && vPool && it->second.poolRef >= 0){
				gVehRefToNetId.erase(it->second.poolRef);
				if(CVehicle *v = vPool->GetAt(it->second.poolRef)){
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

	// 2. Materialize & apply snapshots for remote-owned entities, and stream owned entities.
	std::vector<NetAmbientPedSnapshot> ownedCruisePeds;
	std::vector<NetVehicleSnapshot> ownedCruiseCars;
	const bool sendAmbientTick = (nowMs - gLastAmbientSendMs) >= 125u; // 8 Hz cruise sync
	if(sendAmbientTick)
		gLastAmbientSendMs = nowMs;

	for(const auto &kv : known){
		const ManagedNetEntity &ent = kv.second;
		auto pIt = gWorldEntities.find(ent.entityId);

		if(ent.kind == NetEntityKind::Vehicle && vPool){
			CVehicle *veh = nullptr;
			if(pIt != gWorldEntities.end() && pIt->second.poolRef >= 0)
				veh = vPool->GetAt(pIt->second.poolRef);
			if(veh == nil){
				veh = SpawnSyncedVehicle(ent.modelId, ent.position);
				if(veh != nil){
					const int32 ref = CPools::GetVehicleRef(veh);
					gWorldEntities[ent.entityId] = { ent.entityId, NetEntityKind::Vehicle, ref };
					gVehRefToNetId[ref] = ent.entityId;
				}
			}
			if(veh != nil){
				if(ent.ownerPlayerId == gClient->LocalPlayerId()){
					NetVehicleSnapshot vs{};
					vs.entityId = ent.entityId;
					vs.leaseEpoch = ent.leaseEpoch;
					vs.modelId = ent.modelId;
					vs.tickSeq = gLocalRigSeq;
					const CVector p = veh->GetPosition();
					const CVector v = veh->GetMoveSpeed();
					vs.position = { p.x, p.y, p.z };
					vs.orientation = MatrixToQuat(veh->GetMatrix());
					vs.linearVel = { v.x * 50.0f, v.y * 50.0f, v.z * 50.0f };
					vs.health = static_cast<uint16_t>(std::clamp(veh->m_fHealth, 0.0f, 1000.0f));
					if(ent.tier == OwnershipTier::PromotedActive)
						gClient->SendVehicleSnapshot(vs);
					else if(sendAmbientTick)
						ownedCruiseCars.push_back(vs);
				}else{
					NetVehicleSnapshot remoteSnap{};
					if(gClient->GetVehicleSnapshot(ent.entityId, remoteSnap)){
						veh->SetPosition(ClampToSafeWorldSectorBounds(remoteSnap.position));
						VrRemoteBodyIK::Vec3 r{}, f{}, u{};
						VrRemoteBodyIK::QuatToBasis(NormalizeQuat(remoteSnap.orientation), r, f, u);
						veh->GetMatrix().GetRight() = CVector(r.x, r.y, r.z);
						veh->GetMatrix().GetForward() = CVector(f.x, f.y, f.z);
						veh->GetMatrix().GetUp() = CVector(u.x, u.y, u.z);
						veh->SetMoveSpeed(CVector(remoteSnap.linearVel.x / 50.0f,
						                          remoteSnap.linearVel.y / 50.0f,
						                          remoteSnap.linearVel.z / 50.0f));
						veh->m_fHealth = static_cast<float>(remoteSnap.health);
						veh->GetMatrix().UpdateRW();
						veh->UpdateRwFrame();
						veh->RemoveAndAdd();
					}
				}
			}
		}else if(ent.kind == NetEntityKind::AmbientPed && pPool){
			CPed *ped = nullptr;
			if(pIt != gWorldEntities.end() && pIt->second.poolRef >= 0)
				ped = pPool->GetAt(pIt->second.poolRef);
			if(ped == nil){
				Vec3 spawnPos = ent.position;
				if(ent.ownerPlayerId == gClient->LocalPlayerId()){
					Re3SpawnQueryState st{};
					const SpawnWorldCallbacks cb = MakeRe3SpawnCallbacks(st);
					const auto res = ResolveSafeStreetSpawn(
						gClient->ServerManifest().arena,
						static_cast<uint8_t>(ent.entityId & 3u),
						&ent.position, 1.02f, cb);
					spawnPos = res.pedCenterPos;
				}
				ped = SpawnRemoteProxyPed(spawnPos, ent.modelId ? ent.modelId : MI_MALE01);
				if(ped != nil){
					gWorldEntities[ent.entityId] = { ent.entityId, NetEntityKind::AmbientPed, CPools::GetPedRef(ped) };
				}
			}
			if(ped != nil){
				if(ent.ownerPlayerId == gClient->LocalPlayerId()){
					if(ped->DyingOrDead()){
						gClient->ReportWaveEnemyKilled(ent.entityId);
					}else if(sendAmbientTick){
						NetAmbientPedSnapshot ps{};
						ps.entityId = ent.entityId;
						ps.leaseEpoch = ent.leaseEpoch;
						ps.modelId = ent.modelId;
						const CVector p = ped->GetPosition();
						const CVector v = ped->GetMoveSpeed();
						ps.position = { p.x, p.y, p.z };
						ps.velocity = { v.x * 50.0f, v.y * 50.0f, v.z * 50.0f };
						ps.headingRad = ped->m_fRotationCur;
						ps.health = static_cast<uint8_t>(std::clamp(ped->m_fHealth, 0.0f, 255.0f));
						ownedCruisePeds.push_back(ps);
					}
				}else{
					NetAmbientPedSnapshot rps{};
					if(gClient->GetAmbientPedSnapshot(ent.entityId, rps)){
						ped->SetPosition(ClampToSafeWorldSectorBounds(rps.position));
						ped->SetHeading(rps.headingRad);
						ped->m_fHealth = static_cast<float>(rps.health);
						ped->GetMatrix().UpdateRW();
						ped->UpdateRwFrame();
						ped->RemoveAndAdd();
					}
				}
			}
		}
	}

	if(sendAmbientTick && (!ownedCruisePeds.empty() || !ownedCruiseCars.empty()))
		gClient->SendAmbientBatch(ownedCruisePeds, ownedCruiseCars);

	// 3. Keep local VR passenger anchored smoothly to passenger seat (seat 1..3).
	CPlayerPed *localPed = FindPlayerPed();
	if(localPed != nil && IsLocalPlayerPassenger() && vPool){
		auto it = gWorldEntities.find(gClient->LocalVehicleId());
		if(it != gWorldEntities.end() && it->second.poolRef >= 0){
			if(CVehicle *veh = vPool->GetAt(it->second.poolRef)){
				const CVector vp = veh->GetPosition();
				const CVector vr = veh->GetRight();
				const CVector vf = veh->GetForward();
				const CVector vu = veh->GetUp();
				const auto seatPose = ComputePassengerSeatWorldPose(
					{ vp.x, vp.y, vp.z }, { vr.x, vr.y, vr.z },
					{ vf.x, vf.y, vf.z }, { vu.x, vu.y, vu.z },
					gClient->LocalVehicleSeat());
				localPed->SetPosition(CVector(seatPose.worldPos.x, seatPose.worldPos.y, seatPose.worldPos.z));
				localPed->SetMoveSpeed(veh->GetMoveSpeed());
			}
		}
	}

	// 4. Handle PvP comfort carjack ejection (zero forced VR horizon roll/pitch).
	SeatTransitionEvent ejectEv{};
	while(gClient->PopPendingEjectEvent(ejectEv)){
		if(localPed != nil && vPool){
			auto it = gWorldEntities.find(ejectEv.vehicleId);
			if(it != gWorldEntities.end() && it->second.poolRef >= 0){
				if(CVehicle *veh = vPool->GetAt(it->second.poolRef)){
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

void SyncWantedAndWaveState()
{
	if(!gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;
	const SessionManifest &m = gClient->ServerManifest();
	CPlayerPed *localPed = FindPlayerPed();

	if(m.wanted == WantedPolicy::Disabled){
		if(CWanted::MaximumWantedLevel != 0)
			CWanted::SetMaximumWantedLevel(0);
		if(localPed != nil && localPed->m_pWanted != nil && localPed->m_pWanted->GetWantedLevel() > 0){
			localPed->m_pWanted->SetWantedLevel(0);
		}
	}else{
		const uint8_t capStars = std::clamp<uint8_t>(m.maxWantedStars, 1u, 6u);
		if(CWanted::MaximumWantedLevel != static_cast<int32>(capStars))
			CWanted::SetMaximumWantedLevel(static_cast<int32>(capStars));
		if(localPed != nil && localPed->m_pWanted != nil){
			if(localPed->m_pWanted->GetWantedLevel() > static_cast<int32>(capStars))
				localPed->m_pWanted->SetWantedLevel(static_cast<int32>(capStars));
			const uint8_t localStars = static_cast<uint8_t>(
				std::clamp<int>(localPed->m_pWanted->GetWantedLevel(), 0, static_cast<int>(capStars)));
			if(localStars != gLastReportedWantedStars){
				gLastReportedWantedStars = localStars;
				gClient->ReportLocalWantedLevel(localStars);
			}
			const uint8_t eff = std::min<uint8_t>(capStars, gClient->EffectiveWantedStars());
			if(m.wanted == WantedPolicy::SharedCoop && eff != localStars){
				gLastReportedWantedStars = eff;
				localPed->m_pWanted->SetWantedLevel(eff);
			}
		}
	}

	if(m.mode == GameModeId::WaveSurvival){
		const WaveState &ws = gClient->CurrentWaveState();
		if(ws.waveNumber > 0 && ws.waveNumber != gLastNotifiedWave){
			gLastNotifiedWave = ws.waveNumber;
			gLastNotifiedIntermission = false;
			char msg[96];
			std::snprintf(msg, sizeof(msg), "WAVE %u STARTED - %s (%u ENEMIES)",
			              static_cast<unsigned>(ws.waveNumber),
			              WaveFactionName(ws.faction),
			              static_cast<unsigned>(ws.totalEnemies));
			PushNetPager(msg);
		}else if(ws.intermission && !gLastNotifiedIntermission){
			gLastNotifiedIntermission = true;
			if(ws.resupplyGranted && localPed != nil){
				localPed->m_fHealth = 100.0f;
				localPed->m_fArmour = 100.0f;
			}
			PushNetPager("WAVE CLEARED - HEALTH & ARMOUR RESUPPLIED");
			VrScripting::NotifyMultiplayerEvent("wave_cleared", static_cast<int>(ws.waveNumber), 0);
		}
	}

	if(IsObjectiveGameMode(m.mode)){
		const auto &os = gClient->CurrentObjectiveState();
		const Vec3 target = PrimaryNavigationTargetForPlayer(os, gClient->LocalPlayerId(), gClient->LocalTeamId());
		const float dx = target.x - gLastObjectiveBlipPos.x;
		const float dy = target.y - gLastObjectiveBlipPos.y;
		if(!gHasObjectiveBlipPos || dx * dx + dy * dy > 4.0f){
			if(gObjectiveRadarBlip != 0)
				CRadar::ClearBlip(gObjectiveRadarBlip);
			gObjectiveRadarBlip = CRadar::SetCoordBlip(
				BLIP_COORD, CVector(target.x, target.y, target.z), 2, BLIP_DISPLAY_BLIP_ONLY);
			gLastObjectiveBlipPos = target;
			gHasObjectiveBlipPos = true;
		}
		if(os.roundEnded && !gLastNotifiedObjectiveEnded){
			gLastNotifiedObjectiveEnded = true;
			char msg[96];
			std::snprintf(msg, sizeof(msg), "ROUND %u COMPLETE - WINNER %u",
			              static_cast<unsigned>(os.roundNumber),
			              static_cast<unsigned>(os.winnerIdOrTeam));
			PushNetPager(msg);
			VrScripting::NotifyMultiplayerEvent("objective_round_end", static_cast<int>(os.roundNumber), static_cast<int>(os.winnerIdOrTeam));
		}else if(!os.roundEnded && os.roundNumber != gLastNotifiedObjectiveRound){
			gLastNotifiedObjectiveRound = os.roundNumber;
			gLastNotifiedObjectiveEnded = false;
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
	}

	Ping3dNotification pn{};
	while(gClient->PopPingEvent(pn)){
		if(gPingRadarBlip != 0)
			CRadar::ClearBlip(gPingRadarBlip);
		gPingRadarBlip = CRadar::SetCoordBlip(
			BLIP_COORD, CVector(pn.worldPos.x, pn.worldPos.y, pn.worldPos.z), 4, BLIP_DISPLAY_BLIP_ONLY);
		gPingBlipExpireMs = nowMs + 8000u;
		char msg[80];
		std::snprintf(msg, sizeof(msg), "TACTICAL PING FROM P%u", static_cast<unsigned>(pn.senderPlayerId));
		PushNetPager(msg);
		VrScripting::NotifyMultiplayerEvent("ping_3d", static_cast<int>(pn.senderPlayerId), static_cast<int>(pn.pingKind));
	}

	VoiceWirePacket vp{};
	while(gClient->PopVoicePacket(vp)){
		if(gSelectedVoice == VoiceChannelMode::Off)
			continue;
		gVoiceStreams[vp.speakerPlayerId].PushPacket(vp);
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

bool IsLocalPlayerPassenger()
{
	return IsActive() && gClient &&
	       gClient->LocalVehicleId() != kInvalidEntityId &&
	       gClient->LocalVehicleSeat() >= 1 &&
	       gClient->LocalVehicleSeat() <= 3;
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

void CycleSelectedMode(int direction)
{
	constexpr int n = static_cast<int>(sizeof(kSelectableModes) / sizeof(kSelectableModes[0]));
	int idx = 0;
	for(int i = 0; i < n; ++i){
		if(kSelectableModes[i] == gSelectedMode){ idx = i; break; }
	}
	idx = (idx + n + direction) % n;
	gSelectedMode = kSelectableModes[idx];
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

void CycleVoiceMode(int direction)
{
	const int cur = static_cast<int>(gSelectedVoice);
	gSelectedVoice = static_cast<VoiceChannelMode>((cur + 3 + direction) % 3);
}

GameModeId SelectedMode() { return gSelectedMode; }
ArenaMapId SelectedArena() { return gSelectedArena; }
TrafficDensityMode SelectedTraffic() { return gSelectedTraffic; }
WantedPolicy SelectedWanted() { return gSelectedWanted; }
uint8_t SelectedMaxWantedStars() { return gSelectedMaxWantedStars; }
bool SelectedCheatsAllowed() { return gSelectedCheatsAllowed; }
VoiceChannelMode SelectedVoiceMode() { return gSelectedVoice; }

void SetDirectConnectTarget(const std::string &hostIp, uint16_t port)
{
	if(!hostIp.empty()) gDirectHostIp = hostIp;
	if(port != 0) gDirectPort = port;
}

void SetBrokerEndpoint(const std::string &brokerIp, uint16_t brokerPort)
{
	gBrokerIp = brokerIp;
	if(brokerPort != 0) gBrokerPort = brokerPort;
}

void SetTargetJoinRoomCode(const std::string &roomCode)
{
	gTargetJoinRoomCode = NormalizeRoomCode(roomCode);
}

bool SendTacticalPingAt(float x, float y, float z, uint8_t pingKind)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	return gClient->SendPing3d({ x, y, z }, pingKind);
}

bool SendTacticalPingAtAimOrPos()
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return false;
	CPlayerPed *p = FindPlayerPed();
	if(p == nil) return false;
	const CVector pos = p->GetPosition();
	const CVector fwd = TheCamera.GetForward();
	const Vec3 pingPos{ pos.x + fwd.x * 12.0f, pos.y + fwd.y * 12.0f, pos.z + 1.2f };
	if(gClient->SendPing3d(pingPos, 0)){
		PushNetPager("TACTICAL 3D PING SENT");
		return true;
	}
	return false;
}

bool OnExteriorDoorGrabTriggered(CVehicle *vehicle, bool grabbedRightSide)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected || vehicle == nil)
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
			OwnershipTier::PromotedActive);
		return grabbedRightSide;
	}

	const uint8_t preferredSeat = PreferredSeatForDoorGrab(
		grabbedRightSide ? VehicleDoorSide::PassengerRight : VehicleDoorSide::DriverLeft);
	gClient->RequestVehicleSeat(netId, preferredSeat);
	// Intercept right-side grabs (shotgun passenger) so single-player driver entry doesn't fight it.
	return grabbedRightSide;
}

void RequestLeavePassengerSeat()
{
	if(!IsLocalPlayerPassenger() || !gClient)
		return;
	const uint16_t vehId = gClient->LocalVehicleId();
	const uint8_t seat = gClient->LocalVehicleSeat();
	gClient->RequestLeaveVehicleSeat(vehId);

	CPlayerPed *localPed = FindPlayerPed();
	CVehiclePool *vPool = CPools::GetVehiclePool();
	if(localPed != nil && vPool){
		auto it = gWorldEntities.find(vehId);
		if(it != gWorldEntities.end() && it->second.poolRef >= 0){
			if(CVehicle *veh = vPool->GetAt(it->second.poolRef)){
				const CVector vp = veh->GetPosition();
				const CVector vr = veh->GetRight();
				const CVector vu = veh->GetUp();
				const auto curb = ComputeCurbEjectPose(
					{ vp.x, vp.y, vp.z }, { vr.x, vr.y, vr.z }, { vu.x, vu.y, vu.z },
					seat, localPed->m_fRotationCur);
				TeleportLocalPlayerToSafeStreet(
					gSelectedArena, gClient->LocalPlayerId(),
					&curb.worldPos, &curb.preservedYawRad);
			}
		}
	}
}

void TriggerLanScan()
{
	if(!gLanScanner.IsRunning())
		gLanScanner.Start();
	if(gLanScanner.IsRunning()){
		gLanScanner.SendQuery(kDefaultDiscoveryPort, "255.255.255.255");
		gLanScanner.SendQuery(kDefaultDiscoveryPort, "127.0.0.1");
	}
}

bool HostSession(GameModeId mode, ArenaMapId arena, uint16_t port)
{
	Disconnect();
	gSelectedMode = mode;
	gSelectedArena = arena;

	CoordinatorConfig cfg{};
	cfg.manifest = BuildLocalManifest(mode, arena);
	cfg.port = port;
	cfg.serverName = std::string("LCVR ") + ArenaDisplayName(arena);

	auto srv = std::make_unique<NetCoordinator>(cfg, CreateEnetUdpTransport());
	if(!srv->Start()){
		gStatusText = "HOST BIND FAILED";
		return false;
	}

	const uint16_t boundPort = srv->BoundPort();
	auto cli = std::make_unique<NetClientSession>(
		cfg.manifest, "HostVR", CreateEnetUdpTransport(), 0);
	if(!cli->Connect("127.0.0.1", boundPort)){
		srv->Stop();
		gStatusText = "LOOPBACK CONNECT FAILED";
		return false;
	}

	gHostCoordinator = std::move(srv);
	gClient = std::move(cli);
	gRole = SessionRole::HostListenServer;
	SaveSinglePlayerWantedCapIfNeeded();
	gDisallowedCheatsResetDone = false;
	gSessionStart = std::chrono::steady_clock::now();
	gLastRigSendMs = 0;
	gLastAmbientSendMs = 0;
	gProcessedDamageEvents = 0;
	gLastReportedWantedStars = 0;
	gLastNotifiedWave = 0;
	gLastNotifiedIntermission = false;
	gLastNotifiedObjectiveRound = 0;
	gLastNotifiedObjectiveEnded = false;
	gLastBrokerRegisterMs = 0;
	FillSecureRandom(gHostBrokerToken.data(), gHostBrokerToken.size(), 0);
	gPickups.LoadArena(arena);
	gLanResponder.Start(kDefaultDiscoveryPort);
	if(!gBrokerIp.empty()){
		if(!gBrokerClient.IsRunning()) gBrokerClient.Start(0);
		gBrokerClient.SendRegister(gBrokerIp, gBrokerPort, gHostCoordinator->BuildDiscoveryBeacon(), gHostBrokerToken);
	}
	ApplyMultiplayerWorldPolicies(true, cfg.manifest.traffic, cfg.manifest.hostTier, 1);
	EnforceMultiplayerCheatPolicy(cfg.manifest.allowCheats);
	if(cfg.manifest.wanted == WantedPolicy::Disabled){
		CWanted::SetMaximumWantedLevel(0);
	}else{
		CWanted::SetMaximumWantedLevel(static_cast<int32>(std::clamp<uint8_t>(cfg.manifest.maxWantedStars, 1u, 6u)));
	}
	if(cfg.manifest.traffic == TrafficDensityMode::Off){
		PruneExistingAmbientWorld(arena, cfg.manifest.traffic, cfg.manifest.wanted, cfg.manifest.hostTier, 1, true);
	}
	TeleportLocalPlayerToSafeStreet(arena, 0, nullptr);
	PruneExistingAmbientWorld(arena, cfg.manifest.traffic, cfg.manifest.wanted, cfg.manifest.hostTier, 1, true);
	RecordPrunedAmbientPolicy(arena, cfg.manifest.traffic, cfg.manifest.wanted, cfg.manifest.hostTier, 1);
	gInitialArenaSpawnDone = true;
	gLastBoundaryTeleportMs = 0;

	gStatusText = "HOSTING " + gHostCoordinator->RoomCode();
	PushNetPager(
		std::string("NET HOST STARTED - ROOM ") + gHostCoordinator->RoomCode() +
		" (" + GameModeDisplayName(mode) + ")");
	return true;
}

bool JoinSession(const std::string &hostIp, uint16_t port)
{
	Disconnect();
	SetDirectConnectTarget(hostIp, port);

	SessionManifest m = BuildLocalManifest(gSelectedMode, gSelectedArena);
	auto cli = std::make_unique<NetClientSession>(
		m, "ClientVR", CreateEnetUdpTransport(), 0);
	if(!cli->Connect(gDirectHostIp, gDirectPort)){
		gStatusText = "CONNECT FAILED";
		return false;
	}

	gClient = std::move(cli);
	gRole = SessionRole::RemoteClient;
	SaveSinglePlayerWantedCapIfNeeded();
	gDisallowedCheatsResetDone = false;
	gSessionStart = std::chrono::steady_clock::now();
	gLastRigSendMs = 0;
	gLastAmbientSendMs = 0;
	gProcessedDamageEvents = 0;
	gLastReportedWantedStars = 0;
	gLastNotifiedWave = 0;
	gLastNotifiedIntermission = false;
	gInitialArenaSpawnDone = false;
	gLastBoundaryTeleportMs = 0;
	gLastPrunedPolicyValid = false;
	gStatusText = "CONNECTING TO " + gDirectHostIp;
	return true;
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

	// Fallback: query configured LC-XXXX Room-Code STUN/Relay broker.
	if(!gBrokerIp.empty()){
		if(!gBrokerClient.IsRunning() && !gBrokerClient.Start(0))
			return false;
		gBrokerClient.ClearLookupResult();
		gPendingBrokerLookupCode = code;
		gStatusText = "LOOKING UP " + code;
		return gBrokerClient.SendLookup(gBrokerIp, gBrokerPort, code, 0);
	}
	gStatusText = "ROOM " + code + " NOT FOUND ON LAN";
	return false;
}

void Disconnect()
{
	DestroyAllProxies();
	gLanResponder.Stop();
	gPendingBrokerLookupCode.clear();
	if(gClient){
		gClient->Disconnect();
		gClient.reset();
	}
	if(gHostCoordinator){
		gHostCoordinator->Stop();
		gHostCoordinator.reset();
	}
	gRole = SessionRole::Offline;
	gBoundaryWarning = false;
	gInitialArenaSpawnDone = false;
	gLastBoundaryTeleportMs = 0;
	gLastPrunedPolicyValid = false;
	gDisallowedCheatsResetDone = false;
	if(gSavedSinglePlayerWantedCapValid){
		CWanted::SetMaximumWantedLevel(gSavedSinglePlayerWantedCap);
		gSavedSinglePlayerWantedCapValid = false;
	}
	gStatusText = "OFFLINE";
	ApplyMultiplayerWorldPolicies(false, TrafficDensityMode::Normal, HostTier::DesktopPcvr, 1);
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
	out.selectedCheatsAllowed = gSelectedCheatsAllowed;
	out.selectedVoice = gSelectedVoice;
	out.objectiveSummary = GetObjectiveSummary();
	out.targetJoinRoomCode = gTargetJoinRoomCode;
	out.arenaBoundaryWarning = gBoundaryWarning;
	out.lanServers = gLanScanner.Servers();

	if(gClient){
		out.effectiveWantedStars = gClient->EffectiveWantedStars();
		out.localVehicleSeat = gClient->LocalVehicleSeat();
		out.syncedEntityCount = gClient->KnownEntities().size();
		out.waveState = gClient->CurrentWaveState();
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
	return out;
}

void Tick()
{
	const uint32_t nowMs = SessionClockMs();
	if(gLanScanner.IsRunning())
		gLanScanner.Poll(nowMs);

	if(gBrokerClient.IsRunning()){
		gBrokerClient.Poll(nowMs);
		if(!gPendingBrokerLookupCode.empty()){
			const auto &res = gBrokerClient.LastLookupResult();
			if(res.received && NormalizeRoomCode(res.roomCode) == gPendingBrokerLookupCode){
				gPendingBrokerLookupCode.clear();
				if(res.found){
					const uint16_t connectPort = res.hostLocalGamePort ? res.hostLocalGamePort : res.hostPublicPort;
					JoinSession(res.hostPublicIp, connectPort);
				}else{
					gStatusText = "ROOM NOT FOUND ON BROKER";
				}
			}
		}
	}

	if(gRole == SessionRole::Offline)
		return;

	if(gHostCoordinator){
		gHostCoordinator->Step(nowMs);
		if(gLanResponder.IsRunning())
			gLanResponder.PollAndRespond(gHostCoordinator->BuildDiscoveryBeacon());
		if(!gBrokerIp.empty() && gBrokerClient.IsRunning() && nowMs - gLastBrokerRegisterMs >= 5000u){
			gLastBrokerRegisterMs = nowMs;
			gBrokerClient.SendRegister(gBrokerIp, gBrokerPort, gHostCoordinator->BuildDiscoveryBeacon(), gHostBrokerToken);
		}
	}

	if(!gClient)
		return;

	gClient->Step(nowMs);

	if(gClient->GetState() == NetClientSession::State::Rejected){
		gStatusText = "REJECTED (CODE " + std::to_string(static_cast<int>(gClient->LastRejectReason())) + ")";
		PushNetPager("NET SESSION REJECTED - CHECK ENGINE/MOD MANIFEST");
		Disconnect();
		return;
	}

	if(gClient->GetState() != NetClientSession::State::Connected)
		return;

	const SessionManifest &srvManifest = gClient->ServerManifest();
	const uint8_t activeCount = gHostCoordinator
		? static_cast<uint8_t>(gHostCoordinator->ConnectedPlayerCount())
		: static_cast<uint8_t>(std::max<size_t>(1, gClient->KnownRemoteRigCount() + 1));
	const HostTier lowestTier = gHostCoordinator ? gHostCoordinator->LowestConnectedTier() : srvManifest.hostTier;
	ApplyMultiplayerWorldPolicies(true, srvManifest.traffic, lowestTier, activeCount);

	gSelectedMode = srvManifest.mode;
	gSelectedArena = srvManifest.arena;
	gSelectedTraffic = srvManifest.traffic;
	gSelectedWanted = srvManifest.wanted;
	gSelectedMaxWantedStars = std::clamp<uint8_t>(srvManifest.maxWantedStars, 1u, 6u);
	gSelectedCheatsAllowed = srvManifest.allowCheats;
	EnforceMultiplayerCheatPolicy(srvManifest.allowCheats);
	gStatusText = (gRole == SessionRole::HostListenServer ? "HOSTING " : "CONNECTED ") + gClient->ServerRoomCode();

	// Ensure joining clients (and host if deferred) start on a safe, open-sky street position.
	CPlayerPed *localPed = FindPlayerPed();
	if(!gInitialArenaSpawnDone && localPed != nil){
		if(srvManifest.traffic == TrafficDensityMode::Off){
			PruneExistingAmbientWorld(srvManifest.arena, srvManifest.traffic, srvManifest.wanted, lowestTier, activeCount, true);
		}
		TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(), nullptr);
		PruneExistingAmbientWorld(srvManifest.arena, srvManifest.traffic, srvManifest.wanted, lowestTier, activeCount, true);
		RecordPrunedAmbientPolicy(srvManifest.arena, srvManifest.traffic, srvManifest.wanted, lowestTier, activeCount);
		gInitialArenaSpawnDone = true;
		gLastBoundaryTeleportMs = nowMs;
	}

	// Re-prune pre-existing ambient world whenever traffic/wanted/arena/tier/player count changes.
	const bool policyChanged = !gLastPrunedPolicyValid ||
		gLastPrunedTraffic != srvManifest.traffic ||
		gLastPrunedWanted != srvManifest.wanted ||
		gLastPrunedArena != srvManifest.arena ||
		gLastPrunedTier != lowestTier ||
		gLastPrunedPlayerCount != activeCount;
	if(gInitialArenaSpawnDone && policyChanged){
		PruneExistingAmbientWorld(srvManifest.arena, srvManifest.traffic, srvManifest.wanted, lowestTier, activeCount, false);
		RecordPrunedAmbientPolicy(srvManifest.arena, srvManifest.traffic, srvManifest.wanted, lowestTier, activeCount);
	}

	// Enforce FEM_MA soft warning & safe street-level arena boundary pullback on local player.
	if(localPed != nil){
		const CVector lp = (localPed->InVehicle() && localPed->m_pMyVehicle != nil)
			? localPed->m_pMyVehicle->GetPosition()
			: localPed->GetPosition();
		const auto boundRes = EvaluateArenaBoundary(srvManifest.arena, { lp.x, lp.y, lp.z });
		gBoundaryWarning = boundRes.warningActive;
		if(!boundRes.inside && (nowMs - gLastBoundaryTeleportMs >= 1000u)){
			gLastBoundaryTeleportMs = nowMs;
			if(!IsLocalPlayerPassenger()){
				const ArenaBounds b = GetArenaBounds(srvManifest.arena);
				const float dx = lp.x - b.centerX;
				const float dy = lp.y - b.centerY;
				const float dist = std::sqrt(dx * dx + dy * dy);
				Vec3 inwardHint{ b.centerX, b.centerY, b.streetZ };
				if(!b.openWorld && dist > 1e-4f){
					const float safeR = b.radiusMeters * 0.88f;
					inwardHint.x = b.centerX + (dx / dist) * safeR;
					inwardHint.y = b.centerY + (dy / dist) * safeR;
					inwardHint.z = lp.z;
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

	// Handle incoming damage & respawn notifications.
	const auto &dmgEvents = gClient->ReceivedDamageEvents();
	while(gProcessedDamageEvents < dmgEvents.size()){
		const DamageOutcome &d = dmgEvents[gProcessedDamageEvents++];
		if(d.targetId == gClient->LocalPlayerId() && localPed != nil){
			if(d.killed){
				localPed->m_fHealth = 100.0f;
				TeleportLocalPlayerToSafeStreet(srvManifest.arena, gClient->LocalPlayerId(), &d.respawnPos);
				PruneExistingAmbientWorld(srvManifest.arena, srvManifest.traffic, srvManifest.wanted, lowestTier, activeCount, true);
				PushNetPager(d.headshot ? "ELIMINATED (HEADSHOT) - RESPAWNED" : "ELIMINATED - RESPAWNED");
			}else{
				localPed->m_fHealth = static_cast<float>(d.remainingHealth);
			}
		}else if(d.shooterId == gClient->LocalPlayerId() && d.killed){
			PushNetPager(d.headshot ? "KILL CONFIRMED (+150 HEADSHOT)" : "KILL CONFIRMED (+100)");
		}
	}

	// Reconcile remote VR player proxies, generalized VrBodyIK, and stealth radar blips.
	const Vec3 viewerPos = localPed != nil
		? Vec3{ localPed->GetPosition().x, localPed->GetPosition().y, localPed->GetPosition().z }
		: Vec3{};
	for(uint8_t pid = 0; pid < srvManifest.maxPlayers; ++pid){
		if(pid == gClient->LocalPlayerId())
			continue;
		NetVrRigSnapshot sampled{};
		if(!gClient->SampleRemoteRig(pid, nowMs, sampled))
			continue;

		auto &proxy = gRemoteProxies[pid];
		proxy.playerId = pid;
		proxy.teamId = IsTeamGameMode(srvManifest.mode) ? static_cast<uint8_t>(pid % 2u) : pid;
		proxy.lastSeenMs = nowMs;
		proxy.lastSampled = sampled;

		if(proxy.ped == nil)
			proxy.ped = SpawnRemoteProxyPed(sampled.rootPos);

		if(proxy.ped != nil){
			proxy.ped->SetPosition(CVector(sampled.rootPos.x, sampled.rootPos.y, sampled.rootPos.z));
			proxy.ped->m_fRotationCur = sampled.bodyYawRad;
			proxy.ped->m_fRotationDest = sampled.bodyYawRad;
			proxy.ped->SetHeading(sampled.bodyYawRad);
			proxy.ped->bIsDucking = sampled.crouchFraction > 0.45f;

			const auto ikInput = VrRemoteBodyIK::BuildRemoteVrRigInput(sampled);
			VrBodyIK::RegisterRemoteRig(proxy.ped, ikInput);

			RadarTargetState rt{};
			rt.playerId = pid;
			rt.teamId = proxy.teamId;
			rt.position = sampled.rootPos;
			rt.alive = (sampled.postureFlags & VR_POSTURE_ALIVE) != 0;
			rt.sprinting = (sampled.postureFlags & VR_POSTURE_SPRINTING) != 0;
			rt.lastLoudFireMs = proxy.lastLoudFireMs;
			rt.hasFiredLoud = proxy.hasFiredLoud;

			const bool showBlip = IsPlayerBlipVisible(
				srvManifest.mode, gClient->LocalTeamId(), viewerPos, rt, nowMs);
			if(showBlip && proxy.radarBlip == 0){
				proxy.radarBlip = CRadar::SetEntityBlip(BLIP_CHAR, CPools::GetPedRef(proxy.ped), 0, BLIP_DISPLAY_BLIP_ONLY);
				proxy.radarBlipVisible = (proxy.radarBlip != 0);
			}else if(!showBlip && proxy.radarBlip != 0){
				CRadar::ClearBlip(proxy.radarBlip);
				proxy.radarBlip = 0;
				proxy.radarBlipVisible = false;
			}
		}
	}

	SyncWorldEntitiesAndPassengers(nowMs);
	SyncWantedAndWaveState();
	SyncPingsAndVoice(nowMs);
	gPickups.UpdateRespawns(nowMs);
}

void Shutdown()
{
	Disconnect();
	gLanScanner.Stop();
	gBrokerClient.Stop();
}

void OnLocalWeaponFired(int /*hand*/, int weaponType,
                        float ox, float oy, float oz,
                        float dx, float dy, float dz)
{
	if(!IsActive() || !gClient || gClient->GetState() != NetClientSession::State::Connected)
		return;

	const Vec3 origin{ ox, oy, oz };
	const Vec3 dir = VrRemoteBodyIK::NormV({ dx, dy, dz });
	uint8_t bestTarget = kInvalidPlayerId;
	float bestAlong = 100.0f;

	for(const auto &kv : gRemoteProxies){
		const Vec3 targetHead = kv.second.lastSampled.WorldHeadCenter();
		const Vec3 toTarget = VrRemoteBodyIK::SubV(targetHead, origin);
		const float along = VrRemoteBodyIK::DotV(toTarget, dir);
		if(along <= 0.2f || along >= bestAlong)
			continue;
		const Vec3 closest = VrRemoteBodyIK::AddV(origin, VrRemoteBodyIK::ScaleV(dir, along));
		const float perpSq = VrRemoteBodyIK::LenSqV(VrRemoteBodyIK::SubV(targetHead, closest));
		if(perpSq <= 1.25f * 1.25f){
			bestAlong = along;
			bestTarget = kv.first;
		}
	}

	if(bestTarget != kInvalidPlayerId){
		DamageClaim claim{};
		claim.targetPlayerId = bestTarget;
		claim.clientShotServerTimeMs = SessionClockMs();
		claim.rayOrigin = origin;
		claim.rayDir = dir;
		claim.maxRangeMeters = 100.0f;
		claim.weaponType = static_cast<uint8_t>(std::clamp(weaponType, 0, 255));
		claim.baseDamage = 35;
		gClient->SendDamageClaim(claim);
	}
}

} // namespace NetGameSession
