#pragma once
#ifndef LIBERTYVR_NET_COORDINATOR_H
#define LIBERTYVR_NET_COORDINATOR_H

#include "NetAoiRelevancy.h"
#include "NetCoopActivities.h"
#include "NetDistributedWorld.h"
#include "NetManifest.h"
#include "NetObjectiveModes.h"
#include "NetOwnership.h"
#include "NetProjectileSync.h"
#include "NetProtocol.h"
#include "NetServerOps.h"
#include "NetStoryCoop.h"
#include "NetTransport.h"
#include "NetVoiceChat.h"
#include "NetVrPassenger.h"
#include "NetVrRigCodec.h"
#include "NetWantedEscalation.h"
#include "NetWaveSurvival.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lcvr::net {

// Generates a 6-character unambiguous room code ("LC-XXXX") from a 64-bit entropy seed.
std::string GenerateRoomCode(uint64_t seed);

// Fills a buffer using OS CSPRNG (with optional deterministic override for reproducible tests).
void FillSecureRandom(uint8_t *out, size_t len, uint64_t deterministicSeed = 0);

struct DamageClaim {
	uint8_t targetPlayerId = kInvalidPlayerId;
	uint32_t clientShotServerTimeMs = 0;
	Vec3 rayOrigin{};
	Vec3 rayDir{ 0.0f, 1.0f, 0.0f };
	float maxRangeMeters = 80.0f;
	uint8_t weaponType = 2; // Pistol default
	uint8_t baseDamage = 35;
};

struct DamageOutcome {
	bool accepted = false;
	bool headshot = false;
	bool killed = false;
	uint8_t shooterId = kInvalidPlayerId;
	uint8_t targetId = kInvalidPlayerId;
	uint8_t damageApplied = 0;
	uint8_t remainingHealth = 0;
	uint8_t remainingArmour = 0;
	Vec3 deathPos{};
	Vec3 respawnPos{};
};

struct PlayerScoreEntry {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	std::string name;
	uint16_t kills = 0;
	uint16_t deaths = 0;
	uint32_t score = 0;
	uint8_t health = 100;
	bool alive = true;
};

struct SeatTransitionEvent {
	uint16_t vehicleId = kInvalidEntityId;
	uint8_t claimantPlayerId = kInvalidPlayerId;
	bool granted = false;
	uint8_t assignedSeat = 7; // 0=driver, 1..3=passenger, 7=on-foot
	uint8_t ejectedPlayerId = kInvalidPlayerId;
	uint16_t newLeaseEpoch = 0;
};

struct Ping3dNotification {
	uint8_t senderPlayerId = kInvalidPlayerId;
	uint8_t senderTeamId = 0;
	uint8_t pingKind = 0;
	Vec3 worldPos{};
	uint32_t serverTimeMs = 0;
};

struct WorldEntityDamageEvent {
	uint16_t entityId = kInvalidEntityId;
	uint16_t remainingHealth = 0;
	uint8_t attackerPlayerId = kInvalidPlayerId;
	uint8_t weaponType = 0;
	bool destroyed = false;
};

enum WeaponFireHitKind : uint8_t {
	WEAPON_HIT_WORLD = 0,
	WEAPON_HIT_PED = 1,
	WEAPON_HIT_VEHICLE = 2,
	WEAPON_HIT_PLAYER = 3
};

struct WeaponFireNotification {
	uint8_t shooterPlayerId = kInvalidPlayerId;
	uint16_t shooterEntityId = kInvalidEntityId; // Non-invalid for server NPC ped shooters (enables 3D DMAudio gunfire SFX)
	uint8_t weaponType = 0;
	uint8_t handIndex = 1; // 0 = left, 1 = right
	uint16_t shotSeq = 0;
	uint32_t clientShotServerTimeMs = 0;
	uint16_t spreadSeed = 0;
	uint8_t hitKind = WEAPON_HIT_WORLD;
	uint16_t hitEntityId = kInvalidEntityId;
	Vec3 muzzlePos{};
	Vec3 aimDir{ 0.0f, 1.0f, 0.0f };
	Vec3 impactPos{};
	bool hasImpact = false;
};

struct EntityInteractionNotification {
	uint16_t entityId = kInvalidEntityId;
	uint8_t instigatorPlayerId = kInvalidPlayerId;
	EntityInteractionKind kind = EntityInteractionKind::MeleeHit;
	Vec3 sourcePos{};
	Vec3 impulseDir{};
	float intensity = 1.0f;
};

struct EntityAssignNetIdEvent {
	uint32_t tempId = 0;
	uint16_t entityId = kInvalidEntityId;
	uint16_t leaseEpoch = 1;
};

struct EntityAdoptEvent {
	uint16_t entityId = kInvalidEntityId;
	uint8_t newOwnerPlayerId = kInvalidPlayerId;
	uint16_t newLeaseEpoch = 1;
	bool pursuitHandover = false;
};

struct VehicleCustodyEvent {
	uint16_t vehicleId = kInvalidEntityId;
	uint8_t custodianPlayerId = kInvalidPlayerId;
	uint16_t leaseEpoch = 1;
};

struct CarPromotedEvent {
	uint16_t vehicleId = kInvalidEntityId;
	uint8_t driverPlayerId = kInvalidPlayerId;
	uint16_t newLeaseEpoch = 1;
};

struct PedSpeechNotification {
	uint8_t speakerPlayerId = kInvalidPlayerId;
	uint16_t entityId = kInvalidEntityId; // kInvalidEntityId => speakerPlayerId's own ped
	uint16_t soundId = 0;
};

struct ResprayNotification {
	uint8_t payerPlayerId = kInvalidPlayerId;
	uint16_t vehicleId = kInvalidEntityId;
	uint8_t colour1 = 0xFFu;
	uint8_t colour2 = 0xFFu;
};

struct VehicleRadioNotification {
	uint8_t driverPlayerId = kInvalidPlayerId;
	uint16_t vehicleId = kInvalidEntityId;
	uint8_t radioStation = 0xFFu;
	uint32_t trackPosMs = 0u;
	uint32_t sentServerTimeMs = 0u;
	uint32_t customTrackHash = 0u;
};

struct VehicleBombNotification {
	uint8_t instigatorPlayerId = kInvalidPlayerId;
	uint16_t vehicleId = kInvalidEntityId;
	uint8_t bombType = 0u;
	bool detonating = false;
};

struct GarageDoorNotification {
	uint8_t instigatorPlayerId = kInvalidPlayerId;
	uint8_t garageIndex = 0u;
	uint8_t garageState = 0u;
	uint8_t doorRatioQ = 0u; // 0..255
};

enum class SharedPickupKind : uint8_t {
	Health = 0,
	Armour = 1,
	PoliceBribe = 2,
	Weapon = 3,
	HiddenPackage = 4,
	DroppedWeapon = 5
};

struct PickupTakenNotification {
	uint8_t collectorPlayerId = kInvalidPlayerId;
	SharedPickupKind kind = SharedPickupKind::PoliceBribe;
	uint8_t pickupId = 0xFFu; // 0..7 = ArenaPickupManager slot ID, 0xFF = world GTA III pickup
	uint16_t modelIndex = 0u; // GTA III model index (e.g. weapon model, MI_COLLECTABLE1, MI_PICKUP_*)
	uint16_t quantity = 0u;   // Ammo for DroppedWeapon or 0
	Vec3 position{};
};

struct PlayerHealthNotification {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t health = 100;
	uint8_t armour = 0;
	bool alive = true;
	bool invulnerable = false;
	bool spawnProtected = false;
	uint8_t shieldRemainingSec = 0;
	uint16_t deathAnimId = 0xFFFFu;
};

struct CoordinatorConfig {
	SessionManifest manifest{};
	std::string serverName = "Liberty City VR Server";
	uint16_t port = kDefaultGamePort;
	uint64_t deterministicCryptoSeed = 0; // 0 = OS CSPRNG
	float playerInterestRadiusMeters = 300.0f;
	uint16_t matchKillLimit = 20;
	uint16_t matchTimeLimitSec = 300;
	std::string lobbyPassword;           // Optional AEAD-protected lobby password (empty = open)
	bool inviteOnly = false;             // Suppresses public LAN discovery broadcasts
	uint32_t idleTimeoutSec = 0u;        // 0 = disabled; else kick inactive players after N sec
	uint16_t maxPacketsPerSec = 240u;    // Per-peer flood cap (0 = disabled)
	std::string adminLogFile;            // Optional JSONL structured ops log path
	std::string identityKeyFile;         // Optional 32-byte server X25519 identity seed for stable TOFU pinning
};

// Shared Data-Free Authoritative Server Core:
// Compiles identically into Quest/Pico listen-servers (2-4p), PCVR listen-servers (8-16p),
// and the standalone headless libertyvr-server executable (16-32p) with zero GTA III files.
class NetCoordinator {
public:
	static constexpr size_t kHistoryTicks = 16; // ~533 ms at 30 Hz (> 250 ms max rewind)

	NetCoordinator(CoordinatorConfig cfg, std::unique_ptr<INetTransport> transport);
	~NetCoordinator();

	bool Start();
	void Stop();
	void Step(uint32_t nowMs);

	uint16_t BoundPort() const;
	const std::string &RoomCode() const { return roomCode_; }
	const std::array<uint8_t, 32> &ServerIdentityPublicKey() const { return serverIdentityPublic_; }
	uint64_t ServerKeyFingerprint() const { return hasServerIdentity_ ? ComputeServerKeyFingerprint(serverIdentityPublic_) : 0u; }
	const SessionManifest &Manifest() const { return cfg_.manifest; }
	size_t ConnectedPlayerCount() const;
	HostTier LowestConnectedTier() const;
	ClusterSpawnQuota CurrentClusterQuota() const;
	LanDiscoveryBeacon BuildDiscoveryBeacon() const;
	TransportStats GetTransportStats() const;

	bool GetPlayerScore(uint8_t playerId, PlayerScoreEntry &out) const;
	std::vector<PlayerScoreEntry> GetScoreboard() const;
	OwnershipLeaseManager &Ownership() { return ownership_; }
	const OwnershipLeaseManager &Ownership() const { return ownership_; }
	const WaveState &CurrentWaveState() const { return waveController_.State(); }
	const ObjectiveStateSnapshot &CurrentObjectiveState() const { return objectiveController_.State(); }
	const CoopActivityState &CurrentCoopActivityState() const { return coopActivity_.State(); }
	const MatchLifecycleState &CurrentMatchState() const { return matchState_; }
	const MapVoteState &CurrentMapVoteState() const { return mapVoteState_; }
	// Phase V3-11: Story Co-op data-free coordinator state & Lead control:
	uint8_t ScriptLeadPlayerId() const { return storyCoop_.ScriptLeadPlayerId(); }
	const CoopMissionStateSnapshot &CurrentStoryCoopMissionState() const { return storyCoop_.MissionState(); }
	const CoopDownedController &StoryCoopDowned() const { return storyCoop_.Downed(); }
	bool TransferScriptLead(uint8_t newLeadPlayerId);
	bool ResetWorldForCoopReload(uint64_t newCampaignId, bool isNewGame);
	void RestartMatch(uint32_t nowMs);
	void AutoBalanceTeams(uint32_t nowMs);
	void ForceStartMatch(uint32_t nowMs);
	// Phase V3-9: WAN NAT hole-punch & Dedicated Server Production Hardening API:
	bool SendNatPunchTo(const std::string &ip, uint16_t port);
	bool SendRawDatagram(const std::string &host, uint16_t port, const uint8_t *data, size_t len);
	bool PopInterceptedRawDatagram(RawDatagram &out);
	bool KickPlayer(uint8_t playerId, const std::string &reason = "");
	bool BanPlayer(uint8_t playerId, const std::string &reason = "");
	void BanIp(const std::string &ip);
	bool UnbanIp(const std::string &ip);
	bool IsIpBanned(const std::string &ip) const;
	std::vector<std::string> BannedIps() const;
	std::vector<ConnectedPeerAdminInfo> GetConnectedPeerInfos(uint32_t nowMs) const;
	void HotReloadSettings(const std::string &serverName,
	                       const std::string &lobbyPassword,
	                       bool inviteOnly,
	                       uint32_t idleTimeoutSec,
	                       uint16_t maxPacketsPerSec,
	                       bool allowCheats,
	                       bool friendlyFire,
	                       uint8_t maxWantedStars,
	                       uint16_t matchKillLimit,
	                       uint16_t matchTimeLimitSec,
	                       uint32_t nowMs);
	const ServerOpsLog &OpsLog() const { return opsLog_; }
	bool IsInviteOnly() const { return cfg_.inviteOnly; }
	bool HasLobbyPassword() const { return !cfg_.lobbyPassword.empty(); }
	uint8_t SharedWantedStars() const { return sharedWantedStars_; }
	bool ReportWaveEnemyEliminated(uint16_t entityId, uint32_t nowMs, uint8_t killerPlayerId = kInvalidPlayerId);

	// Read-only inspector accessors for non-VR dedicated server UI & sync diagnostics (occupies 0 player slots).
	bool GetLatestPlayerRig(uint8_t playerId, NetVrRigSnapshot &out) const;
	bool SamplePlayerRig(uint8_t playerId, uint32_t renderServerTimeMs, NetVrRigSnapshot &out,
	                     uint32_t interpDelayMs = VrRigSnapshotBuffer::kDefaultInterpDelayMs) const;
	uint8_t GetPlayerWantedStars(uint8_t playerId) const;
	HostTier GetPlayerHostTier(uint8_t playerId) const;
	bool GetLatestVehicleSnapshot(uint16_t entityId, NetVehicleSnapshot &out) const;
	bool SampleVehicleSnapshot(uint16_t entityId, uint32_t renderServerTimeMs, NetVehicleSnapshot &out,
	                           uint32_t interpDelayMs = VehicleSnapshotBuffer::kDefaultInterpDelayMs) const;
	bool GetLatestAmbientPedSnapshot(uint16_t entityId, NetAmbientPedSnapshot &out) const;
	bool SampleAmbientPedSnapshot(uint16_t entityId, uint32_t renderServerTimeMs, NetAmbientPedSnapshot &out,
	                              uint32_t interpDelayMs = AmbientPedSnapshotBuffer::kDefaultInterpDelayMs) const;

	// Server-world authoritative bridge API (used by libertyvr-net-studio to synchronize GTA III world peds/cars/police).
	uint16_t ServerSpawnWorldEntity(NetEntityKind kind, uint16_t modelId, const Vec3 &pos,
	                                OwnershipTier tier = OwnershipTier::CruiseOwned,
	                                uint8_t colour1 = 0xFFu, uint8_t colour2 = 0xFFu,
	                                int8_t extra0 = -2, int8_t extra1 = -2);
	bool ServerDespawnWorldEntity(uint16_t entityId);
	bool ServerApplyWorldEntityDamage(uint16_t entityId, uint16_t damageAmount, uint8_t weaponType,
	                                  uint8_t attackerPlayerId, uint32_t nowMs);
	void ServerStreamWorldEntities(uint32_t nowMs,
	                               const std::vector<NetAmbientPedSnapshot> &peds,
	                               const std::vector<NetVehicleSnapshot> &cars);
	bool PopServerEntityDamageEvent(WorldEntityDamageEvent &out);
	bool PopServerWeaponFireEvent(WeaponFireNotification &out);
	bool PopServerEntityInteractionEvent(EntityInteractionNotification &out);
	bool IsEntityTemporarilyPromoted(uint16_t entityId, uint32_t nowMs) const;
	bool IsEntityNearAnyPlayer(const Vec3 &pos, float radiusMeters = 35.0f) const;
	size_t GetPlayerAoiEntityCount(uint8_t playerId) const;

	// Shared world environment (clock, weather, traffic lights) & destructible/world effects.
	void ServerUpdateWorldEnvironment(const NetWorldEnvironmentSnapshot &env, uint32_t nowMs);
	bool HasWorldEnvironment() const { return hasWorldEnv_; }
	const NetWorldEnvironmentSnapshot &CurrentWorldEnvironment() const { return worldEnv_; }
	void ServerBroadcastWorldEffect(const WorldEffectNotification &ev);
	bool PopServerWorldEffectEvent(WorldEffectNotification &out);
	bool PopServerProjectileEvent(NetProjectileEvent &out);
	bool ServerApplyNpcDamageToPlayer(uint8_t targetPlayerId, uint8_t damageAmount, uint32_t nowMs);
	bool ServerNpcReclaimVehicle(uint16_t vehicleId, uint8_t driverPlayerId);
	void ServerRecordCrime(uint8_t playerId, CrimeKind kind, uint32_t nowMs);
	void ServerSetPlayerWantedStars(uint8_t playerId, uint8_t stars, uint32_t nowMs);
	void ServerMarkPoliceSight(uint8_t playerId, uint32_t nowMs);
	void ServerBroadcastPoliceHeli(const NetPoliceHeliState &state, bool reliable = false);
	const NetPoliceHeliState &CurrentPoliceHeliState(uint8_t slot = 0u) const { return policeHeliStates_[slot < kMaxPoliceHeliSlots ? slot : 0u]; }
	bool PopServerPoliceHeliDamageEvent(PoliceHeliDamageEvent &out);
	void ServerBroadcastNpcWeaponFire(uint8_t weaponType, const Vec3 &muzzlePos, const Vec3 &aimDir,
	                                  const Vec3 &impactPos, bool hasImpact, uint32_t nowMs,
	                                  uint16_t shooterEntityId = kInvalidEntityId,
	                                  uint8_t hitKind = WEAPON_HIT_WORLD);
	void ServerExtendEntityDespawn(uint16_t entityId, uint32_t despawnAtMs);
	bool ServerRevivePedEntity(uint16_t entityId, uint16_t restoredHealth = 100u);

	// Evaluates a lag-compensated VR hit claim against the rewound 6DoF rig history (<= 250 ms).
	DamageOutcome EvaluateLagCompensatedHit(uint8_t shooterId, const DamageClaim &claim, uint32_t nowMs);

private:
	enum class PeerAuthState : uint8_t {
		AwaitingHello = 0,
		AwaitingAuth = 1,
		Authenticated = 2
	};

	struct PoseHistorySlot {
		uint32_t serverTimeMs = 0;
		NetVrRigSnapshot snap{};
		bool valid = false;
	};

	struct PeerSession {
		PeerHandle handle = kInvalidPeerHandle;
		PeerAuthState authState = PeerAuthState::AwaitingHello;
		uint8_t playerId = kInvalidPlayerId;
		uint8_t teamId = 0;
		uint16_t avatarId = 0;
		std::string name;
		SessionManifest clientManifest{};
		NetSessionCrypto crypto;
		std::array<uint8_t, 16> clientNonce{};
		std::array<uint8_t, 16> serverNonce{};
		uint8_t health = 100;
		uint8_t armour = 0;
		bool alive = true;
		uint32_t spawnProtectedUntilMs = 0;
		uint8_t lastBroadcastShieldSec = 0;
		uint8_t wantedStars = 0;
		uint16_t kills = 0;
		uint16_t deaths = 0;
		uint32_t score = 0;
		uint32_t lastPingMs = 0;
		bool hasSentPing = false;
		uint32_t voiceWindowStartMs = 0;
		uint16_t voicePacketsThisSec = 0;
		bool hasSnapshot = false;
		NetVrRigSnapshot latestSnap{};
		VrRigSnapshotBuffer rigBuffer{};
		std::array<PoseHistorySlot, kHistoryTicks> history{};
		size_t historyWriteIdx = 0;
		std::unordered_set<uint16_t> knownEntities;
		std::unordered_map<uint16_t, uint32_t> lastEntitySentMs;
		uint32_t lastAoiSyncMs = 0;
		uint32_t lastFlameDamageMs = 0;
		uint32_t lastFlameGroundFireMs = 0;
		uint32_t lastPvpDamageMs = 0;
		uint32_t lastPickupHealUntilMs = 0;
		uint32_t lastGarageSyncMs = 0;
		bool hasReceivedInitialHealthSync = false;
		uint8_t votedMapOption = 0xFFu;
		// Phase V3-9: Server Ops hardening (IP tracking, idle timeout, rate/malformed flood protection).
		std::string remoteIp;
		uint32_t lastActivityMs = 0;
		Vec3 lastActivityPos{};
		uint32_t pktWindowStartMs = 0;
		uint16_t pktsThisSec = 0;
		uint16_t lastPktsPerSec = 0;
		uint16_t malformedStrikes = 0;
	};

	struct ActiveServerProjectile {
		uint16_t projectileId = 0;
		uint16_t clientSeq = 0;
		uint8_t instigatorPlayerId = kInvalidPlayerId;
		NetProjectileType type = NetProjectileType::Grenade;
		Vec3 position{};
		Vec3 velocity{};
		uint32_t lastStepMs = 0;
		uint32_t fuseEndMs = 0;
	};

	void HandleTransportEvent(const TransportEvent &ev, uint32_t nowMs);
	void HandleControlPacket(PeerSession &peer, const uint8_t *data, size_t size, uint32_t nowMs);
	void HandleEncryptedPacket(PeerSession &peer, Channel ch, const uint8_t *plain, size_t size, uint32_t nowMs);
	bool SendEncrypted(PeerSession &peer, Channel ch, const std::vector<uint8_t> &plain);
	void BroadcastEncrypted(Channel ch, const std::vector<uint8_t> &plain);
	bool IsHighPriorityEntityForPeer(const ManagedNetEntity &entity, const PeerSession &peer) const;
	void SendEntitySpawnToPeer(PeerSession &peer, const ManagedNetEntity &entity);
	void SendEntityDespawnToPeer(PeerSession &peer, uint16_t entityId);
	void BroadcastEntitySpawn(const ManagedNetEntity &entity);
	void BroadcastEntityDespawn(uint16_t entityId);
	void BroadcastEntityAdopt(uint16_t entityId, uint8_t newOwnerPlayerId, uint16_t newLeaseEpoch, bool pursuitHandover);
	void BroadcastVehicleCustody(uint16_t vehicleId, uint8_t custodianPlayerId, uint16_t leaseEpoch);
	void HandleAmbientReleaseOrAdopt(uint16_t entityId, uint8_t leavingOwnerId, bool ownerDisconnected, uint32_t nowMs);
	void SyncPeerAoiRelevancy(PeerSession &peer, uint32_t nowMs);
	void DespawnAllActiveWaveEnemies();
	void BroadcastPlayerShieldState(PeerSession &peer, uint32_t nowMs);
	void BroadcastWaveState();
	void RefreshCopsAndCrooksStagingAssignments(uint32_t nowMs);
	void BroadcastObjectiveState();
	void BroadcastCoopActivityState();
	void BroadcastCoopLeadAssign(const CoopLeadAssignEvent &ev);
	void BroadcastCoopMissionState();
	void BroadcastCoopDownedStates();
	void BroadcastMatchLifecycle();
	void BeginPostMatchVote(uint32_t nowMs);
	bool ApplyPostMatchVoteWinner();
	void BroadcastMapVoteState();
	void BroadcastTeamAssignment(uint8_t playerId, uint8_t teamId);
	void EvaluateStartReadiness(MatchWaitReason &outReason, uint8_t &outT0, uint8_t &outT1) const;
	void StepMatchLifecycle(uint32_t nowMs);
	void BroadcastScoreboard();
	void SendReject(PeerHandle handle, RejectReason reason);
	uint8_t AllocatePlayerId() const;
	Vec3 ChooseDistributedRespawn(uint8_t victimId) const;
	bool SampleHistoricalRig(const PeerSession &target, uint32_t targetTimeMs, NetVrRigSnapshot &out) const;
	void ValidateWeaponFireWorldRewind(PeerSession &shooter, WeaponFireNotification &ev, uint32_t nowMs);
	void HandleProjectileEvent(PeerSession &peer, const NetProjectileEvent &inEv, uint32_t nowMs);
	void StepActiveProjectiles(uint32_t nowMs);
	void ApplyServerExplosionBlast(uint8_t instigatorPlayerId, NetProjectileType type,
	                               const Vec3 &blastPos, uint16_t projectileId, uint32_t nowMs);
	void RelayProjectileEvent(const NetProjectileEvent &ev, uint8_t excludePlayerId);

	CoordinatorConfig cfg_;
	std::unique_ptr<INetTransport> transport_;
	std::string roomCode_;
	bool running_ = false;
	uint32_t tickCounter_ = 0;
	uint32_t lastKeepaliveMs_ = 0;
	uint64_t rngSeq_ = 1;
	uint8_t sharedWantedStars_ = 0;
	std::unordered_map<PeerHandle, std::unique_ptr<PeerSession>> peers_;
	std::unordered_map<uint8_t, PeerHandle> playerToPeer_;
	SpatialGrid2D playerGrid_;
	OwnershipLeaseManager ownership_;
	WaveSurvivalController waveController_;
	ObjectiveModeController objectiveController_;
	std::array<uint32_t, 8> arenaPickupRespawnAtMs_{};
	CoopActivityController coopActivity_;
	StoryCoopCoordinatorState storyCoop_;
	CoopCutsceneSyncEvent activeCutsceneStart_{};
	uint32_t activeCutsceneStartServerMs_ = 0;
	bool hasActiveCutsceneStart_ = false;
	static constexpr uint32_t kReviveHoldTtlMs = 350u;
	struct ActiveReviveHold {
		CoopReviveActionInput input{};
		uint32_t expiresAtMs = 0;
	};
	std::unordered_map<uint8_t, ActiveReviveHold> activeReviveInputs_;
	uint32_t lastStoryCoopStepMs_ = 0;
	MatchLifecycleState matchState_{};
	MapVoteState mapVoteState_{};
	uint32_t matchPhaseStartedMs_ = 0;
	uint32_t matchLastBroadcastSec_ = 0xFFFFFFFFu;
	uint32_t matchEffectiveTimeLimitSec_ = 0;
	bool matchOvertimeActive_ = false;
	bool matchForceStarted_ = false;
	std::unordered_map<uint16_t, bool> waveEnemyIds_;
	std::unordered_map<uint16_t, VehicleSnapshotBuffer> vehicleSnapBuffers_;
	std::unordered_map<uint16_t, AmbientPedSnapshotBuffer> ambientPedSnapBuffers_;
	std::unordered_map<uint16_t, uint32_t> pendingDeadDespawns_;
	std::unordered_map<uint16_t, uint32_t> tempPromotedUntilMs_;
	std::unordered_map<uint16_t, uint32_t> lastEntityAdoptMs_;
	std::deque<WorldEntityDamageEvent> serverEntityDamageQueue_;
	std::deque<WeaponFireNotification> serverWeaponFireQueue_;
	std::deque<EntityInteractionNotification> serverEntityInteractionQueue_;
	std::deque<WorldEffectNotification> serverWorldEffectQueue_;
	std::deque<NetProjectileEvent> serverProjectileQueue_;
	std::unordered_map<uint16_t, ActiveServerProjectile> activeProjectiles_;
	uint16_t nextProjectileId_ = 1;
	NetWorldEnvironmentSnapshot worldEnv_{};
	bool hasWorldEnv_ = false;
	WantedCrimeTracker wantedCrimeTracker_;
	std::array<NetPoliceHeliState, kMaxPoliceHeliSlots> policeHeliStates_{};
	std::array<uint8_t, kMaxPoliceHeliSlots> policeHeliOwnerPlayerId_{};
	std::array<uint32_t, kMaxPoliceHeliSlots> policeHeliLastUpdateMs_{};
	std::deque<PoliceHeliDamageEvent> serverPoliceHeliDamageQueue_;
	uint16_t npcShotSeq_ = 0;
	std::unordered_set<std::string> bannedIps_;
	ServerOpsLog opsLog_;
	uint32_t lastStepNowMs_ = 0;
	std::array<uint8_t, 32> serverIdentitySecret_{};
	std::array<uint8_t, 32> serverIdentityPublic_{};
	bool hasServerIdentity_ = false;
};

// Lightweight client-side protocol session used by game clients and host integration tests.
class NetClientSession {
public:
	enum class State : uint8_t {
		Disconnected = 0,
		Connecting = 1,
		Handshaking = 2,
		Connected = 3,
		Rejected = 4
	};

	NetClientSession(SessionManifest clientManifest,
	                 std::string playerName,
	                 std::unique_ptr<INetTransport> transport,
	                 uint64_t deterministicCryptoSeed = 0);
	~NetClientSession();

	bool Connect(const std::string &host, uint16_t port);
	void SetLobbyPassword(const std::string &password) { lobbyPassword_ = password; }
	void SetExpectedServerKeyFingerprint(uint64_t fp) { expectedServerKeyFingerprint_ = fp; }
	uint64_t ExpectedServerKeyFingerprint() const { return expectedServerKeyFingerprint_; }
	uint64_t ConnectedServerKeyFingerprint() const { return connectedServerKeyFingerprint_; }
	void Disconnect();
	void Step(uint32_t nowMs);

	bool SendVrRigSnapshot(const NetVrRigSnapshot &snap);
	bool SendWeaponFire(uint8_t weaponType, uint8_t handIndex,
	                    const Vec3 &muzzlePos, const Vec3 &aimDir,
	                    const Vec3 &impactPos, bool hasImpact,
	                    uint32_t clientShotServerTimeMs = 0,
	                    uint16_t spreadSeed = 0,
	                    uint8_t hitKind = WEAPON_HIT_WORLD,
	                    uint16_t hitEntityId = kInvalidEntityId);
	bool SendDamageClaim(const DamageClaim &claim);
	bool RequestEntitySpawn(NetEntityKind kind, uint16_t modelId, const Vec3 &pos,
	                        OwnershipTier initialTier = OwnershipTier::CruiseOwned,
	                        uint8_t colour1 = 0xFFu, uint8_t colour2 = 0xFFu,
	                        int8_t extra0 = -2, int8_t extra1 = -2);
	bool SendVehicleSnapshot(const NetVehicleSnapshot &snap);
	bool SendAmbientBatch(const std::vector<NetAmbientPedSnapshot> &peds,
	                      const std::vector<NetVehicleSnapshot> &cruiseCars);
	bool RequestVehicleSeat(uint16_t vehicleNetId, uint8_t requestedSeat, uint8_t maxSeats = 4);
	bool RequestLeaveVehicleSeat(uint16_t vehicleNetId);
	bool ReportLocalWantedLevel(uint8_t stars);
	bool ReportWaveEnemyKilled(uint16_t entityId);
	bool SendWorldEntityDamage(uint16_t entityId, uint16_t damageAmount, uint8_t weaponType = 0);
	bool SendPedRevived(uint16_t entityId, uint8_t restoredHealth);
	bool SendEntityInteraction(uint16_t entityId, EntityInteractionKind kind,
	                           const Vec3 &sourcePos, const Vec3 &impulseDir,
	                           float intensity = 1.0f);
	bool SendWorldEffect(WorldEffectKind kind, uint8_t subType, uint16_t modelId,
	                     const Vec3 &position, const Vec3 &direction, float magnitude = 1.0f);
	bool SendProjectileEvent(const NetProjectileEvent &ev);
	bool SendPoliceHeliDamage(uint16_t heliId, uint16_t damageAmount, uint8_t weaponType = 0);
	bool SendPing3d(const Vec3 &worldPos, uint8_t pingKind = 0);
	bool SendVoiceFrame(VoiceChannelMode mode, VoiceCodecId codec, uint16_t seq,
	                    const uint8_t *encoded, size_t len);

	// V3 Distributed Client-Authoritative World client commands:
	bool ClaimLocalAmbientEntity(uint32_t tempId, NetEntityKind kind, uint16_t modelId,
	                             const Vec3 &pos, uint8_t pedType = 0,
	                             uint8_t colour1 = 0xFFu, uint8_t colour2 = 0xFFu,
	                             int8_t extra0 = -2, int8_t extra1 = -2,
	                             bool isMissionEntity = false);
	bool ReleaseAmbientEntity(uint16_t entityId);
	bool SendVehicleSettled(uint16_t vehicleId);
	bool SendCopHandover(uint16_t copEntityId, uint16_t cruiserEntityId, uint8_t targetPlayerId);
	bool SendPedSpeech(uint16_t entityId, uint16_t soundId);
	bool SendRespray(uint16_t vehicleId, uint8_t colour1, uint8_t colour2);
	bool SendVehicleRadioSync(uint16_t vehicleId, uint8_t radioStation,
	                          uint32_t trackPosMs = 0u, uint32_t customTrackHash = 0u);
	bool SendVehicleBombSync(uint16_t vehicleId, uint8_t bombType, bool detonating = false);
	bool SendGarageDoorSync(uint8_t garageIndex, uint8_t garageState, uint8_t doorRatioQ);
	bool SendCoopActivityAction(uint8_t action, CoopActivityKind kind, const Vec3 &pos = {});
	bool SendPickupTaken(SharedPickupKind kind, const Vec3 &position, uint8_t pickupId = 0xFFu,
	                     uint16_t modelIndex = 0u, uint16_t quantity = 0u);
	bool SendPlayerHealthSync(uint8_t health, uint8_t armour, bool alive,
	                          bool invulnerable, uint16_t deathAnimId = 0xFFFFu);
	bool SendPlayerAvatarSync(uint16_t avatarId);
	uint16_t GetPlayerAvatarId(uint8_t playerId) const;
	bool SendPoliceHeliUpdate(const NetPoliceHeliState &state, bool reliable = false);
	bool RequestTeamSelect(uint8_t teamOrAuto); // 0=Red/Crooks, 1=Blue/Cops, 2=Auto-Balance
	bool SendMapVote(uint8_t optionIndex); // 0..2 during PostMatch
	// Phase V3-11: Story / Mission Co-op client commands & state:
	bool SendCoopLeadTransferRequest(uint8_t newLeadPlayerId);
	bool SendCoopMissionState(const CoopMissionStateSnapshot &snap);
	bool SendCoopMissionBlips(const CoopMissionBlipBatch &batch);
	bool SendCoopCutsceneSync(const CoopCutsceneSyncEvent &ev);
	bool SendCoopObjectiveTrigger(const CoopObjectiveTriggerEvent &ev);
	bool SendCoopMoneyEvent(const CoopMoneyNotification &ev);
	bool SendCoopHideoutGarageSync(const CoopHideoutGarageSnapshot &snap);
	bool SendCoopSaveChunkMeta(const CoopSaveChunkMetaPacket &meta);
	bool SendCoopSaveChunkData(const CoopSaveChunkDataPacket &chunk);
	bool SendCoopSaveChunkAck(const CoopSaveChunkAckPacket &ack);
	bool SendVehicleNpcPassengers(const VehicleNpcPassengersPacket &pkt);
	bool SendCoopScriptedCamera(const CoopScriptedCameraState &cam);
	uint8_t ScriptLeadPlayerId() const { return scriptLeadPlayerId_; }
	bool IsLocalScriptLead() const {
		return state_ == State::Connected &&
		       serverManifest_.mode == GameModeId::StoryCoop &&
		       localPlayerId_ != kInvalidPlayerId &&
		       scriptLeadPlayerId_ == localPlayerId_;
	}
	const CoopMissionStateSnapshot &CurrentStoryCoopMissionState() const { return storyCoopMissionState_; }
	bool HasReceivedCoopMissionState() const { return hasReceivedCoopMissionState_; }
	void ClearTransientWorldStateForCoopReload();
	const CoopMissionBlipBatch &CurrentStoryCoopBlips() const { return storyCoopBlips_; }
	const CoopScriptedCameraState &CurrentStoryCoopScriptedCamera() const { return storyCoopScriptedCam_; }
	uint32_t StoryCoopScriptedCameraSeq() const { return storyCoopScriptedCamSeq_; }
	const CoopHideoutGarageSnapshot &CurrentStoryCoopGarages() const { return storyCoopGarages_; }
	const std::unordered_map<uint8_t, CoopPlayerDownedState> &CurrentStoryCoopDownedStates() const { return storyCoopDowned_; }
	bool IsStoryCoopTeamWiped() const { return storyCoopTeamWiped_; }
	bool PopCoopLeadAssignEvent(CoopLeadAssignEvent &out);
	bool PopCoopCutsceneEvent(CoopCutsceneSyncEvent &out);
	bool PopCoopObjectiveTriggerEvent(CoopObjectiveTriggerEvent &out);
	bool PopCoopMoneyEvent(CoopMoneyNotification &out);
	bool PopCoopHideoutGarageEvent(CoopHideoutGarageSnapshot &out);
	bool PopCoopSaveChunkMetaEvent(CoopSaveChunkMetaPacket &out);
	bool PopCoopSaveChunkDataEvent(CoopSaveChunkDataPacket &out);
	bool PopCoopSaveChunkAckEvent(CoopSaveChunkAckPacket &out);

	static constexpr uint32_t kServerResponseTimeoutMs = 15000u;

	State GetState() const { return state_; }
	RejectReason LastRejectReason() const { return rejectReason_; }
	bool WasUnexpectedlyDisconnected() const { return unexpectedDisconnect_; }
	uint32_t LastServerRecvMs() const { return lastServerRecvMs_; }
	uint8_t LocalPlayerId() const { return localPlayerId_; }
	uint8_t LocalTeamId() const { return localTeamId_; }
	uint16_t LocalVehicleId() const { return localVehicleId_; }
	uint8_t LocalVehicleSeat() const { return localVehicleSeat_; }
	uint8_t EffectiveWantedStars() const { return effectiveWantedStars_; }
	const WaveState &CurrentWaveState() const { return waveState_; }
	const ObjectiveStateSnapshot &CurrentObjectiveState() const { return objectiveState_; }
	const CoopActivityState &CurrentCoopActivityState() const { return coopActivityState_; }
	const MatchLifecycleState &CurrentMatchState() const { return matchState_; }
	const MapVoteState &CurrentMapVoteState() const { return mapVoteState_; }
	uint32_t MapVoteRotationSeq() const { return mapVoteRotationSeq_; }
	const std::string &ServerRoomCode() const { return serverRoomCode_; }
	const SessionManifest &ServerManifest() const { return serverManifest_; }
	TransportStats GetTransportStats() const;

	bool SampleRemoteRig(uint8_t remotePlayerId, uint32_t renderServerTimeMs, NetVrRigSnapshot &out,
	                     uint32_t interpDelayMs = VrRigSnapshotBuffer::kDefaultInterpDelayMs) const;
	size_t KnownRemoteRigCount() const { return remoteRigs_.size(); }
	const std::unordered_map<uint16_t, ManagedNetEntity> &KnownEntities() const { return knownEntities_; }
	const ManagedNetEntity *FindEntity(uint16_t entityId) const;
	bool GetVehicleSnapshot(uint16_t entityId, NetVehicleSnapshot &out) const;
	bool SampleVehicleSnapshot(uint16_t entityId, uint32_t renderServerTimeMs, NetVehicleSnapshot &out,
	                           uint32_t interpDelayMs = VehicleSnapshotBuffer::kDefaultInterpDelayMs) const;
	bool GetAmbientPedSnapshot(uint16_t entityId, NetAmbientPedSnapshot &out) const;
	bool SampleAmbientPedSnapshot(uint16_t entityId, uint32_t renderServerTimeMs, NetAmbientPedSnapshot &out,
	                              uint32_t interpDelayMs = AmbientPedSnapshotBuffer::kDefaultInterpDelayMs) const;
	uint32_t EstimatedServerTimeMs(uint32_t localNowMs) const;
	bool HasServerClockSync() const { return hasServerClock_; }
	int64_t ServerClockOffsetMs() const { return serverClockOffsetMs_; }
	const std::vector<SeatTransitionEvent> &ReceivedSeatEvents() const { return seatEvents_; }
	bool PopPendingEjectEvent(SeatTransitionEvent &out);
	bool PopWorldEntityDamageEvent(WorldEntityDamageEvent &out);
	bool PopEntityInteractionEvent(EntityInteractionNotification &out);
	bool PopWeaponFireEvent(WeaponFireNotification &out);
	bool PopWorldEffectEvent(WorldEffectNotification &out);
	bool PopProjectileEvent(NetProjectileEvent &out);
	bool HasWorldEnvironment() const { return hasWorldEnv_; }
	uint32_t WorldEnvironmentSeq() const { return worldEnvSeq_; }
	const NetWorldEnvironmentSnapshot &WorldEnvironment() const { return worldEnv_; }
	const NetPoliceHeliState &CurrentPoliceHeliState(uint8_t slot = 0u) const { return policeHeliStates_[slot < kMaxPoliceHeliSlots ? slot : 0u]; }
	bool HasPoliceHeliState(uint8_t slot = 0u) const { return hasPoliceHeliState_[slot < kMaxPoliceHeliSlots ? slot : 0u]; }
	uint32_t PoliceHeliLastUpdateMs(uint8_t slot = 0u) const { return policeHeliLastUpdateMs_[slot < kMaxPoliceHeliSlots ? slot : 0u]; }
	bool PopPoliceHeliDamageEvent(PoliceHeliDamageEvent &out);
	bool PopPingEvent(Ping3dNotification &out);
	bool PopVoicePacket(VoiceWirePacket &out);
	bool PopAssignedEntityNetId(EntityAssignNetIdEvent &out);
	bool PopEntityAdoptEvent(EntityAdoptEvent &out);
	bool PopVehicleCustodyEvent(VehicleCustodyEvent &out);
	bool PopCarPromotedEvent(CarPromotedEvent &out);
	bool PopPedSpeechEvent(PedSpeechNotification &out);
	bool PopResprayEvent(ResprayNotification &out);
	bool PopVehicleRadioEvent(VehicleRadioNotification &out);
	bool PopVehicleBombEvent(VehicleBombNotification &out);
	bool PopGarageDoorEvent(GarageDoorNotification &out);
	bool PopPickupTakenEvent(PickupTakenNotification &out);
	bool PopPlayerHealthEvent(PlayerHealthNotification &out);
	bool HasReceivedObjectiveState() const { return hasObjectiveState_; }
	bool PopLocalTeamChanged(uint8_t &newTeamOut);
	const std::vector<DamageOutcome> &ReceivedDamageEvents() const { return damageEvents_; }
	const std::vector<PlayerScoreEntry> &LastScoreboard() const { return scoreboard_; }

private:
	void HandleEvent(const TransportEvent &ev, uint32_t nowMs);
	void UpdateServerClock(uint32_t serverTimeMs, uint32_t localNowMs, bool hardReset);
	bool SendEncrypted(Channel ch, const std::vector<uint8_t> &plain);

	SessionManifest clientManifest_;
	SessionManifest serverManifest_{};
	std::string playerName_;
	std::string lobbyPassword_;
	std::unique_ptr<INetTransport> transport_;
	uint64_t deterministicSeed_ = 0;
	State state_ = State::Disconnected;
	RejectReason rejectReason_ = RejectReason::None;
	PeerHandle serverPeer_ = kInvalidPeerHandle;
	uint8_t localPlayerId_ = kInvalidPlayerId;
	uint8_t localTeamId_ = 0;
	std::string serverRoomCode_;
	NetSessionCrypto crypto_;
	std::array<uint8_t, 16> clientNonce_{};
	uint64_t expectedServerKeyFingerprint_ = 0u;
	uint64_t connectedServerKeyFingerprint_ = 0u;
	std::unordered_map<uint8_t, VrRigSnapshotBuffer> remoteRigs_;
	std::unordered_map<uint8_t, uint16_t> playerAvatars_;
	std::unordered_map<uint16_t, ManagedNetEntity> knownEntities_;
	std::unordered_map<uint16_t, VehicleSnapshotBuffer> remoteVehicles_;
	std::unordered_map<uint16_t, AmbientPedSnapshotBuffer> remoteAmbientPeds_;
	bool hasServerClock_ = false;
	int64_t serverClockOffsetMs_ = 0;
	uint32_t lastServerRecvMs_ = 0;
	uint32_t connectStartMs_ = 0;
	bool everConnected_ = false;
	bool unexpectedDisconnect_ = false;
	uint16_t localVehicleId_ = kInvalidEntityId;
	uint8_t localVehicleSeat_ = 7;
	uint8_t effectiveWantedStars_ = 0;
	WaveState waveState_{};
	ObjectiveStateSnapshot objectiveState_{};
	CoopActivityState coopActivityState_{};
	bool hasObjectiveState_ = false;
	bool localTeamChanged_ = false;
	MatchLifecycleState matchState_{};
	MapVoteState mapVoteState_{};
	uint32_t mapVoteRotationSeq_ = 0u;
	std::vector<SeatTransitionEvent> seatEvents_;
	std::vector<SeatTransitionEvent> pendingEjects_;
	std::deque<WorldEntityDamageEvent> pendingEntityDamages_;
	std::deque<EntityInteractionNotification> pendingEntityInteractions_;
	std::deque<WeaponFireNotification> pendingWeaponFires_;
	std::deque<NetProjectileEvent> pendingProjectiles_;
	uint16_t localShotSeq_ = 0;
	std::deque<WorldEffectNotification> pendingWorldEffects_;
	NetWorldEnvironmentSnapshot worldEnv_{};
	bool hasWorldEnv_ = false;
	uint32_t worldEnvSeq_ = 0;
	std::array<NetPoliceHeliState, kMaxPoliceHeliSlots> policeHeliStates_{};
	std::array<bool, kMaxPoliceHeliSlots> hasPoliceHeliState_{};
	std::array<uint32_t, kMaxPoliceHeliSlots> policeHeliLastUpdateMs_{};
	std::deque<PoliceHeliDamageEvent> pendingPoliceHeliDamages_;
	std::deque<Ping3dNotification> pendingPings_;
	std::deque<VoiceWirePacket> pendingVoice_;
	std::deque<EntityAssignNetIdEvent> pendingAssignedIds_;
	std::unordered_map<uint32_t, ManagedNetEntity> pendingTempClaims_;
	std::deque<EntityAdoptEvent> pendingAdopts_;
	std::deque<VehicleCustodyEvent> pendingCustodies_;
	std::deque<CarPromotedEvent> pendingCarPromotions_;
	std::deque<PedSpeechNotification> pendingPedSpeeches_;
	std::deque<ResprayNotification> pendingResprays_;
	std::deque<VehicleRadioNotification> pendingVehicleRadios_;
	std::deque<VehicleBombNotification> pendingVehicleBombs_;
	std::deque<GarageDoorNotification> pendingGarageDoors_;
	std::deque<PickupTakenNotification> pendingPickups_;
	std::deque<PlayerHealthNotification> pendingPlayerHealths_;
	std::vector<DamageOutcome> damageEvents_;
	std::vector<PlayerScoreEntry> scoreboard_;
	// Phase V3-11: Story / Mission Co-op client state & queues
	uint8_t scriptLeadPlayerId_ = kInvalidPlayerId;
	bool hasReceivedCoopMissionState_ = false;
	CoopMissionStateSnapshot storyCoopMissionState_{};
	CoopMissionBlipBatch storyCoopBlips_{};
	CoopScriptedCameraState storyCoopScriptedCam_{};
	uint32_t storyCoopScriptedCamSeq_ = 0;
	CoopHideoutGarageSnapshot storyCoopGarages_{};
	std::unordered_map<uint8_t, CoopPlayerDownedState> storyCoopDowned_;
	bool storyCoopTeamWiped_ = false;
	std::deque<CoopLeadAssignEvent> pendingCoopLeadAssigns_;
	std::deque<CoopCutsceneSyncEvent> pendingCoopCutscenes_;
	std::deque<CoopObjectiveTriggerEvent> pendingCoopTriggers_;
	std::deque<CoopMoneyNotification> pendingCoopMoney_;
	std::deque<CoopHideoutGarageSnapshot> pendingCoopGarages_;
	std::deque<CoopSaveChunkMetaPacket> pendingCoopSaveMetas_;
	std::deque<CoopSaveChunkDataPacket> pendingCoopSaveChunks_;
	std::deque<CoopSaveChunkAckPacket> pendingCoopSaveAcks_;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_COORDINATOR_H
