#include "NetCoordinator.h"
#include "NetMatchRules.h"
#include "NetSpawnResolver.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>

namespace lcvr::net {

namespace {

constexpr char kRoomAlphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"; // 32 unambiguous chars

bool RaySphereIntersect(const Vec3 &origin, const Vec3 &dirNorm, float maxDist,
                        const Vec3 &center, float radius, float &hitDistOut)
{
	const float ocx = origin.x - center.x;
	const float ocy = origin.y - center.y;
	const float ocz = origin.z - center.z;
	const float b = ocx * dirNorm.x + ocy * dirNorm.y + ocz * dirNorm.z;
	const float c = (ocx * ocx + ocy * ocy + ocz * ocz) - radius * radius;
	if(c > 0.0f && b > 0.0f)
		return false;
	const float disc = b * b - c;
	if(disc < 0.0f)
		return false;
	float t = -b - std::sqrt(disc);
	if(t < 0.0f) t = 0.0f;
	if(t > maxDist)
		return false;
	hitDistOut = t;
	return true;
}

Vec3 NormalizeDir(Vec3 d)
{
	const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
	if(!std::isfinite(len) || len < 1e-5f)
		return { 0.0f, 1.0f, 0.0f };
	return { d.x / len, d.y / len, d.z / len };
}

} // namespace

std::string GenerateRoomCode(uint64_t seed)
{
	uint64_t x = seed ^ 0x9E3779B97F4A7C15ull;
	auto nextChar = [&]() -> char {
		x ^= x >> 12u;
		x ^= x << 25u;
		x ^= x >> 27u;
		const uint64_t v = x * 0x2545F4914F6CDD1Dull;
		return kRoomAlphabet[(v >> 59u) & 31u];
	};
	std::string code = "LC-";
	code.push_back(nextChar());
	code.push_back(nextChar());
	code.push_back(nextChar());
	code.push_back(nextChar());
	return code;
}

void FillSecureRandom(uint8_t *out, size_t len, uint64_t deterministicSeed)
{
	if(len == 0 || out == nullptr)
		return;
	if(deterministicSeed != 0){
		uint64_t s = deterministicSeed;
		for(size_t i = 0; i < len; ++i){
			s += 0x9E3779B97F4A7C15ull;
			uint64_t z = s;
			z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
			out[i] = static_cast<uint8_t>((z ^ (z >> 31u)) & 0xFFu);
		}
		return;
	}
#if defined(__linux__) || defined(__ANDROID__)
	std::ifstream urand("/dev/urandom", std::ios::binary);
	if(urand.read(reinterpret_cast<char *>(out), static_cast<std::streamsize>(len)))
		return;
#endif
	std::random_device rd;
	for(size_t i = 0; i < len; ++i)
		out[i] = static_cast<uint8_t>(rd() & 0xFFu);
}

// ===========================================================================
// NetCoordinator
// ===========================================================================

NetCoordinator::NetCoordinator(CoordinatorConfig cfg, std::unique_ptr<INetTransport> transport)
	: cfg_(std::move(cfg)), transport_(std::move(transport))
{
	const uint8_t tierCap = MaxPlayersForMode(cfg_.manifest.mode, cfg_.manifest.hostTier);
	if(cfg_.manifest.maxPlayers == 0 || cfg_.manifest.maxPlayers > tierCap)
		cfg_.manifest.maxPlayers = tierCap;
	if(cfg_.manifest.mode == GameModeId::StoryCoop)
		cfg_.manifest.arena = ArenaMapId::LibertyCity;

	uint8_t roomSeedBytes[8]{};
	FillSecureRandom(roomSeedBytes, sizeof(roomSeedBytes),
		cfg_.deterministicCryptoSeed ? (cfg_.deterministicCryptoSeed ^ 0xA5A5u) : 0u);
	uint64_t roomSeed = 0;
	for(int i = 0; i < 8; ++i)
		roomSeed |= (static_cast<uint64_t>(roomSeedBytes[i]) << (i * 8));
	roomCode_ = GenerateRoomCode(roomSeed);
	policeHeliOwnerPlayerId_.fill(kInvalidPlayerId);
	policeHeliLastUpdateMs_.fill(0u);
}

NetCoordinator::~NetCoordinator()
{
	Stop();
	crypto_wipe(serverIdentitySecret_.data(), serverIdentitySecret_.size());
}

bool NetCoordinator::Start()
{
	if(!transport_)
		return false;
	// Initialize stable server X25519 identity keypair (persisted to identityKeyFile when set)
	// so TOFU clients can pin ServerKeyFingerprint() across connections and restarts.
	bool loadedIdentity = false;
	if(!cfg_.identityKeyFile.empty()){
		std::ifstream ifs(cfg_.identityKeyFile, std::ios::binary);
		if(ifs){
			std::array<uint8_t, 32> fileKey{};
			if(ifs.read(reinterpret_cast<char *>(fileKey.data()), 32) && ifs.gcount() == 32){
				uint8_t nz = 0;
				for(uint8_t b : fileKey) nz |= b;
				if(nz != 0u){
					serverIdentitySecret_ = fileKey;
					loadedIdentity = true;
				}
			}
		}
	}
	if(!loadedIdentity){
		const uint64_t idSeed = cfg_.deterministicCryptoSeed
			? (cfg_.deterministicCryptoSeed ^ 0x5EED1D01u)
			: 0u;
		FillSecureRandom(serverIdentitySecret_.data(), serverIdentitySecret_.size(), idSeed);
		if(!cfg_.identityKeyFile.empty()){
			std::ofstream ofs(cfg_.identityKeyFile, std::ios::binary | std::ios::trunc);
			if(ofs)
				ofs.write(reinterpret_cast<const char *>(serverIdentitySecret_.data()), 32);
		}
	}
	crypto_x25519_public_key(serverIdentityPublic_.data(), serverIdentitySecret_.data());
	hasServerIdentity_ = true;

	if(!transport_->BindServer(cfg_.port, cfg_.manifest.maxPlayers))
		return false;
	// Synchronize manifest & coordinator kill/time limits cleanly regardless of which side set them.
	if(cfg_.matchKillLimit != 20u && cfg_.manifest.matchKillLimit == 20u)
		cfg_.manifest.matchKillLimit = cfg_.matchKillLimit;
	else
		cfg_.matchKillLimit = cfg_.manifest.matchKillLimit;
	if(cfg_.matchTimeLimitSec != 300u && cfg_.manifest.matchTimeLimitSec == 300u)
		cfg_.manifest.matchTimeLimitSec = cfg_.matchTimeLimitSec;
	else
		cfg_.matchTimeLimitSec = cfg_.manifest.matchTimeLimitSec;
	objectiveController_.Reset(cfg_.manifest.mode, cfg_.manifest.arena, 1u, cfg_.manifest.matchTargetRounds, false,
		static_cast<uint32_t>(cfg_.deterministicCryptoSeed ^ 0xA511E9B3u),
		cfg_.manifest.objectiveTargetValue);
	coopActivity_.Reset();
	arenaPickupRespawnAtMs_.fill(0u);
	storyCoop_.Reset(cfg_.manifest.coopCampaignId, cfg_.manifest.coopSharedLives);
	activeReviveInputs_.clear();
	lastStoryCoopStepMs_ = 0u;
	matchState_ = MatchLifecycleState{};
	matchState_.killLimit = cfg_.matchKillLimit;
	matchState_.timeLimitSec = cfg_.matchTimeLimitSec;
	matchState_.minPlayersRequired = std::clamp<uint8_t>(cfg_.manifest.minPlayersToStart, 1u, 32u);
	matchOvertimeActive_ = false;
	matchForceStarted_ = false;
	matchEffectiveTimeLimitSec_ = (cfg_.manifest.mode == GameModeId::CopsAndCrooks && cfg_.matchTimeLimitSec == 0u)
		? 300u : cfg_.matchTimeLimitSec;
	if(IsPvpCombatMode(cfg_.manifest.mode)){
		if(matchState_.minPlayersRequired > 1u ||
		   (IsTeamGameMode(cfg_.manifest.mode) && cfg_.manifest.requireStrictEvenTeams)){
			matchState_.phase = MatchPhase::WaitingForTeams;
			matchState_.waitReason = MatchWaitReason::NeedMorePlayers;
			matchState_.remainingSec = 0;
		}else{
			matchState_.phase = MatchPhase::Active;
			matchState_.remainingSec = static_cast<uint16_t>(std::min<uint32_t>(65535u, matchEffectiveTimeLimitSec_));
		}
	}else{
		matchState_.phase = MatchPhase::FreeRoam;
		matchState_.remainingSec = 0;
	}
	matchPhaseStartedMs_ = 0;
	matchLastBroadcastSec_ = 0xFFFFFFFFu;
	vehicleSnapBuffers_.clear();
	ambientPedSnapBuffers_.clear();
	opsLog_.SetLogFilePath(cfg_.adminLogFile);
	opsLog_.Record(0u, "START",
		"Room " + roomCode_ + " bound on UDP " + std::to_string(BoundPort()) +
		" (" + GameModeDisplayName(cfg_.manifest.mode) +
		", FP=" + FormatKeyFingerprintHex(ServerKeyFingerprint()) +
		(cfg_.lobbyPassword.empty() ? "" : ", PASSWORDED") +
		(cfg_.inviteOnly ? ", INVITE-ONLY" : "") + ")");
	running_ = true;
	return true;
}

void NetCoordinator::Stop()
{
	if(running_ && transport_){
		opsLog_.Record(lastStepNowMs_, "STOP", "Server shutting down (" + roomCode_ + ")");
		// Notify connected peers before shutdown so clients detect graceful server stop immediately.
		ByteWriter bye(4);
		bye.WriteU8(static_cast<uint8_t>(PacketType::Disconnect));
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
				SendEncrypted(*kv.second, Channel::Control, bye.Buffer());
		}
		std::vector<TransportEvent> flushEvents;
		transport_->Poll(0u, flushEvents);
	}
	running_ = false;
	lastKeepaliveMs_ = 0;
	sharedWantedStars_ = 0;
	wantedCrimeTracker_.Reset();
	policeHeliStates_ = {};
	policeHeliOwnerPlayerId_.fill(kInvalidPlayerId);
	policeHeliLastUpdateMs_.fill(0u);
	serverPoliceHeliDamageQueue_.clear();
	peers_.clear();
	playerToPeer_.clear();
	playerGrid_.Clear();
	ownership_.Reset();
	waveController_.Reset();
	objectiveController_.Reset(cfg_.manifest.mode, cfg_.manifest.arena, 1u, cfg_.manifest.matchTargetRounds, false,
		static_cast<uint32_t>(tickCounter_ ^ 0x51F15E5u),
		cfg_.manifest.objectiveTargetValue);
	coopActivity_.Reset();
	arenaPickupRespawnAtMs_.fill(0u);
	storyCoop_.Reset(cfg_.manifest.coopCampaignId, cfg_.manifest.coopSharedLives);
	activeReviveInputs_.clear();
	lastStoryCoopStepMs_ = 0u;
	matchState_ = MatchLifecycleState{};
	mapVoteState_ = MapVoteState{};
	matchPhaseStartedMs_ = 0;
	matchLastBroadcastSec_ = 0xFFFFFFFFu;
	matchEffectiveTimeLimitSec_ = 0;
	matchOvertimeActive_ = false;
	matchForceStarted_ = false;
	waveEnemyIds_.clear();
	vehicleSnapBuffers_.clear();
	ambientPedSnapBuffers_.clear();
	pendingDeadDespawns_.clear();
	tempPromotedUntilMs_.clear();
	serverEntityDamageQueue_.clear();
	serverWeaponFireQueue_.clear();
	serverEntityInteractionQueue_.clear();
	serverWorldEffectQueue_.clear();
	serverProjectileQueue_.clear();
	activeProjectiles_.clear();
	nextProjectileId_ = 1;
	hasWorldEnv_ = false;
	worldEnv_ = {};
	if(transport_)
		transport_->Shutdown();
}

uint16_t NetCoordinator::BoundPort() const
{
	return transport_ ? transport_->LocalBoundPort() : 0;
}

size_t NetCoordinator::ConnectedPlayerCount() const
{
	size_t count = 0;
	for(const auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
			++count;
	}
	return count;
}

HostTier NetCoordinator::LowestConnectedTier() const
{
	HostTier lowest = cfg_.manifest.hostTier;
	for(const auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
			if(static_cast<uint8_t>(kv.second->clientManifest.hostTier) < static_cast<uint8_t>(lowest))
				lowest = kv.second->clientManifest.hostTier;
		}
	}
	return lowest;
}

ClusterSpawnQuota NetCoordinator::CurrentClusterQuota() const
{
	const uint8_t n = static_cast<uint8_t>(std::min<size_t>(32, ConnectedPlayerCount()));
	return ComputeClusterSpawnQuota(LowestConnectedTier(), cfg_.manifest.traffic, n);
}

LanDiscoveryBeacon NetCoordinator::BuildDiscoveryBeacon() const
{
	LanDiscoveryBeacon b{};
	b.gamePort = BoundPort();
	b.activePlayers = static_cast<uint8_t>(ConnectedPlayerCount());
	b.maxPlayers = cfg_.manifest.maxPlayers;
	b.hostTier = cfg_.manifest.hostTier;
	b.mode = cfg_.manifest.mode;
	b.arena = cfg_.manifest.arena;
	b.roomCode = roomCode_;
	b.serverName = cfg_.serverName;
	b.engine = cfg_.manifest.engine;
	b.weapons = cfg_.manifest.weapons;
	return b;
}

TransportStats NetCoordinator::GetTransportStats() const
{
	return transport_ ? transport_->GetStats() : TransportStats{};
}

bool NetCoordinator::GetPlayerScore(uint8_t playerId, PlayerScoreEntry &out) const
{
	auto it = playerToPeer_.find(playerId);
	if(it == playerToPeer_.end())
		return false;
	auto pIt = peers_.find(it->second);
	if(pIt == peers_.end() || !pIt->second)
		return false;
	const PeerSession &p = *pIt->second;
	out = { p.playerId, p.teamId, p.name, p.kills, p.deaths, p.score, p.health, p.alive };
	return true;
}

std::vector<PlayerScoreEntry> NetCoordinator::GetScoreboard() const
{
	std::vector<PlayerScoreEntry> rows;
	for(const auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
			const PeerSession &p = *kv.second;
			rows.push_back({ p.playerId, p.teamId, p.name, p.kills, p.deaths, p.score, p.health, p.alive });
		}
	}
	std::sort(rows.begin(), rows.end(), [](const PlayerScoreEntry &a, const PlayerScoreEntry &b) {
		if(a.score != b.score) return a.score > b.score;
		return a.playerId < b.playerId;
	});
	return rows;
}

void NetCoordinator::Step(uint32_t nowMs)
{
	if(!running_ || !transport_)
		return;
	++tickCounter_;
	lastStepNowMs_ = nowMs;

	std::vector<TransportEvent> events;
	transport_->Poll(nowMs, events);
	for(const auto &ev : events)
		HandleTransportEvent(ev, nowMs);

	StepActiveProjectiles(nowMs);

	// Periodic entity ownership lease maintenance & Co-op Wave Survival step.
	if((tickCounter_ % 6u) == 0u){
		std::vector<PlayerBubbleObserver> observers;
		observers.reserve(peers_.size());
		for(const auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->hasSnapshot){
				const auto &p = *kv.second;
				const float yaw = p.latestSnap.bodyYawRad;
				observers.push_back({
					p.playerId, p.teamId, p.latestSnap.rootPos,
					{ -std::sin(yaw), std::cos(yaw), 0.0f }, true
				});
			}
		}
		if(!observers.empty()){
			const auto leaseEvents = ownership_.UpdateLeases(observers);
			for(uint16_t migratedId : leaseEvents.migratedEntities){
				const ManagedNetEntity *ent = ownership_.Find(migratedId);
				if(!ent) continue;
				BroadcastEntityAdopt(ent->entityId, ent->ownerPlayerId, ent->leaseEpoch, false);
			}
			for(uint16_t despawnedId : leaseEvents.despawnedEntities){
				const bool wasWaveEnemy = (waveEnemyIds_.erase(despawnedId) > 0u);
				vehicleSnapBuffers_.erase(despawnedId);
				ambientPedSnapBuffers_.erase(despawnedId);
				tempPromotedUntilMs_.erase(despawnedId);
				BroadcastEntityDespawn(despawnedId);
				if(wasWaveEnemy && waveController_.RecordWaveEnemyDespawnedWithoutKill())
					BroadcastWaveState();
			}
		}

		// Periodic 2 Hz lightweight server keepalive so idle clients always receive
		// packets well inside the 15 s disconnect-timeout watchdog and stay clock-synced.
		if(lastKeepaliveMs_ == 0u || (nowMs >= lastKeepaliveMs_ && (nowMs - lastKeepaliveMs_) >= 2000u)){
			lastKeepaliveMs_ = nowMs;
			ByteWriter ka(8);
			ka.WriteU8(static_cast<uint8_t>(PacketType::ServerKeepalive));
			ka.WriteU32(nowMs);
			BroadcastEncrypted(Channel::Snapshots, ka.Buffer());
		}

		// Per-client AOI relevancy sync (every ~200 ms per peer with a known position):
		// spawns entities entering the peer's tier AOI and despawns entities beyond hysteresis.
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			PeerSession &peer = *kv.second;
			const uint8_t shieldSec = (peer.spawnProtectedUntilMs > nowMs)
				? static_cast<uint8_t>(std::min<uint32_t>(255u, (peer.spawnProtectedUntilMs - nowMs + 999u) / 1000u))
				: 0u;
			if(shieldSec != peer.lastBroadcastShieldSec)
				BroadcastPlayerShieldState(peer, nowMs);
			if(peer.hasSnapshot && (nowMs >= peer.lastAoiSyncMs + 200u || peer.lastAoiSyncMs == 0u)){
				SyncPeerAoiRelevancy(peer, nowMs);
			}
		}

		// Periodic evasion cooldown decay for wanted players (every ~1 s).
		if(cfg_.manifest.wanted != WantedPolicy::Disabled && (tickCounter_ % 30u) == 0u){
			for(auto &kv : peers_){
				if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
					continue;
				PeerSession &p = *kv.second;
				if(p.wantedStars == 0u)
					continue;
				uint8_t decayedStars = p.wantedStars;
				if(wantedCrimeTracker_.StepEvasionDecay(p.playerId, nowMs, decayedStars) &&
				   decayedStars != p.wantedStars){
					ServerSetPlayerWantedStars(p.playerId, decayedStars, nowMs);
				}
			}
		}

		if(cfg_.manifest.mode == GameModeId::WaveSurvival && !observers.empty()){
			if(waveController_.State().intermission && waveController_.State().teamWiped && !waveEnemyIds_.empty())
				DespawnAllActiveWaveEnemies();
			std::vector<WaveEnemySpawnSpec> spawns;
			const bool waveChanged = waveController_.StepAndGenerateSpawns(
				nowMs, LowestConnectedTier(), observers, spawns);
			for(const auto &sp : spawns){
				const uint16_t eid = ownership_.SpawnEntity(
					NetEntityKind::AmbientPed, sp.pedModelId, sp.assignedOwnerPlayerId,
					sp.position, OwnershipTier::PromotedActive);
				if(ManagedNetEntity *mut = ownership_.FindMutable(eid)){
					mut->pedType = static_cast<uint8_t>(AmbientPedKind::WaveEnemy);
					mut->extra0 = static_cast<int8_t>(sp.weaponType);
					mut->health = sp.health;
				}
				waveEnemyIds_[eid] = true;
				if(const ManagedNetEntity *ent = ownership_.Find(eid))
					BroadcastEntitySpawn(*ent);
			}
			if(waveChanged)
				BroadcastWaveState();
		}

		// Despawn dead peds / wrecked cars after their corpse/wreck display grace window.
		if(!pendingDeadDespawns_.empty()){
			std::vector<uint16_t> expired;
			for(const auto &dkv : pendingDeadDespawns_){
				if(nowMs >= dkv.second)
					expired.push_back(dkv.first);
			}
			for(uint16_t eid : expired)
				ServerDespawnWorldEntity(eid);
		}
	}

	// Step objective modes (FEN_TY4..7, GtaRace, CopsAndCrooks) at ~10 Hz.
	// Pause objective scoring/capture/escape while waiting in pre-match staging or countdown,
	// while still stepping the 8 s post-round intermission during PostMatch so auto-rollover triggers cleanly.
	const bool objectivesActive =
		(matchState_.phase == MatchPhase::Active) ||
		(matchState_.phase == MatchPhase::PostMatch && objectiveController_.State().roundEnded);
	if(IsObjectiveGameMode(cfg_.manifest.mode) && (tickCounter_ % 3u) == 0u){
		std::vector<ObjectivePlayerInput> objInputs;
		objInputs.reserve(peers_.size());
		for(const auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
				const auto &p = *kv.second;
				if(!p.hasSnapshot && objectivesActive)
					continue;
				objInputs.push_back({
					p.playerId, p.teamId, p.latestSnap.rootPos, p.alive, p.latestSnap.inVehicle, p.latestSnap.vehicleSeat
				});
			}
		}
		if(!objInputs.empty()){
			if(objectivesActive){
				const bool wasEnded = objectiveController_.State().roundEnded;
				const uint16_t prevRound = objectiveController_.State().roundNumber;
				std::vector<ObjectiveScoreAward> awards;
				const bool changed = objectiveController_.Step(nowMs, objInputs, awards);
				if(!awards.empty()){
					for(const auto &a : awards){
						auto phIt = playerToPeer_.find(a.playerId);
						if(phIt != playerToPeer_.end()){
							auto pIt = peers_.find(phIt->second);
							if(pIt != peers_.end() && pIt->second)
								pIt->second->score += a.points;
						}
					}
					BroadcastScoreboard();
				}
				if(!wasEnded && objectiveController_.State().roundEnded){
					// Enter authoritative PostMatch phase during the 8 s intermission so PvP damage is blocked!
					matchState_.phase = MatchPhase::PostMatch;
					matchState_.remainingSec = 8u;
					matchState_.winnerIdOrTeam = objectiveController_.State().winnerIdOrTeam;
					matchState_.winnerIsTeam = IsTeamGameMode(cfg_.manifest.mode);
					matchPhaseStartedMs_ = nowMs;
					matchLastBroadcastSec_ = 8u;
					BroadcastObjectiveState();
					BroadcastMatchLifecycle();
					const bool seriesFinished = (cfg_.manifest.mode != GameModeId::CopsAndCrooks) ||
						(objectiveController_.State().roundNumber >= cfg_.manifest.matchTargetRounds);
					if(seriesFinished)
						BeginPostMatchVote(nowMs);
				}
				const bool roundAutoRolled = wasEnded && !objectiveController_.State().roundEnded &&
					(objectiveController_.State().roundNumber != prevRound);
				if(roundAutoRolled){
					const bool resetSeriesScoreboard =
						(cfg_.manifest.mode != GameModeId::CopsAndCrooks) ||
						(objectiveController_.State().roundNumber <= 1u);
					if(resetSeriesScoreboard && ApplyPostMatchVoteWinner()){
						RestartMatch(nowMs);
						return;
					}
					// Restore all players alive BEFORE computing rotated Boss/Captain/Driver seats
					// so Boss position & live tracking initialize cleanly at the new round's Point A!
					for(auto &kv : peers_){
						if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
							kv.second->health = 100;
							kv.second->armour = 0;
							kv.second->alive = true;
							kv.second->lastPvpDamageMs = 0u;
							kv.second->hasReceivedInitialHealthSync = false;
							kv.second->spawnProtectedUntilMs = nowMs + 7000u;
							if(resetSeriesScoreboard){
								kv.second->kills = 0;
								kv.second->deaths = 0;
								kv.second->score = 0;
							}
						}
					}
					if(resetSeriesScoreboard)
						BroadcastScoreboard();
					if(cfg_.manifest.mode == GameModeId::CopsAndCrooks){
						const auto &st = objectiveController_.State();
						std::vector<ObjectivePlayerInput> stagingInputs = objInputs;
						for(auto &si : stagingInputs){
							si.alive = true;
							si.inVehicle = false;
							si.position = ((si.teamId % 2u) == 0u) ? st.crooksSpawnPos : st.copsSpawnPos;
						}
						std::vector<ObjectiveScoreAward> ignoredAwards;
						objectiveController_.Step(nowMs, stagingInputs, ignoredAwards);
					}
					const uint16_t cdSec = (cfg_.manifest.mode == GameModeId::CopsAndCrooks) ? 5u : 3u;
					matchState_.roundNumber = objectiveController_.State().roundNumber;
					matchState_.phase = MatchPhase::Countdown;
					matchState_.remainingSec = cdSec;
					matchPhaseStartedMs_ = nowMs;
					matchLastBroadcastSec_ = cdSec;
					matchOvertimeActive_ = false;
					matchEffectiveTimeLimitSec_ = (cfg_.manifest.mode == GameModeId::CopsAndCrooks && cfg_.matchTimeLimitSec == 0u)
						? 300u : cfg_.matchTimeLimitSec;
					BroadcastObjectiveState();
					BroadcastMatchLifecycle();
				}else if(changed || (tickCounter_ % 30u) == 0u){
					BroadcastObjectiveState();
				}
			}else if(cfg_.manifest.mode == GameModeId::CopsAndCrooks && (tickCounter_ % 15u) == 0u){
				// Keep Cops & Crooks crew seat assignments & Boss role fresh during staging/countdown
				// using team staging positions (never {0,0,0} ocean coords) so Boss radar markers stay accurate
				// while preventing early Boss escape before the match goes Active.
				const auto &st = objectiveController_.State();
				std::vector<ObjectivePlayerInput> stagingInputs = objInputs;
				for(auto &si : stagingInputs){
					si.alive = true;
					si.inVehicle = false;
					si.position = ((si.teamId % 2u) == 0u) ? st.crooksSpawnPos : st.copsSpawnPos;
				}
				std::vector<ObjectiveScoreAward> ignoredAwards;
				objectiveController_.Step(nowMs, stagingInputs, ignoredAwards);
				BroadcastObjectiveState();
			}
		}
	}

	// Step Co-op Side-Activities (Rampage / Vigilante / Paramedic / Firefighter / Taxi) in FreeRoamCoop
	// and between missions in StoryCoop!
	const bool coopActivityModeAllowed =
		(cfg_.manifest.mode == GameModeId::FreeRoamCoop) ||
		(cfg_.manifest.mode == GameModeId::StoryCoop &&
		 storyCoop_.MissionState().phase == CoopMissionPhase::FreeRoamBetweenMissions);
	if(coopActivityModeAllowed && coopActivity_.State().active && (tickCounter_ % 6u) == 0u){
		std::vector<CoopActivityPlayerInput> cInputs;
		cInputs.reserve(peers_.size());
		for(const auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated || !kv.second->hasSnapshot)
				continue;
			const auto &p = *kv.second;
			cInputs.push_back({
				p.playerId,
				p.latestSnap.rootPos,
				p.alive,
				p.latestSnap.inVehicle,
				std::hypot(p.latestSnap.velocity.x, p.latestSnap.velocity.y)
			});
		}
		uint32_t cashAwarded = 0u;
		if(coopActivity_.Step(nowMs, cInputs, cashAwarded)){
			if(cashAwarded > 0u){
				for(auto &kv : peers_){
					if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
						kv.second->score += static_cast<int32_t>(cashAwarded);
				}
				BroadcastScoreboard();
			}
			BroadcastCoopActivityState();
		}
	}

	// Phase V3-11: Step Story Co-op Downed / Bleedout / VR Revive / Team-Wipe state machine.
	if(cfg_.manifest.mode == GameModeId::StoryCoop){
		const uint32_t dtMs = (lastStoryCoopStepMs_ > 0u && nowMs > lastStoryCoopStepMs_)
			? std::min<uint32_t>(nowMs - lastStoryCoopStepMs_, 250u)
			: 0u;
		lastStoryCoopStepMs_ = nowMs;
		if(dtMs > 0u && storyCoop_.Downed().IsMissionActive()){
			std::vector<CoopReviveActionInput> revInputs;
			revInputs.reserve(activeReviveInputs_.size());
			for(auto it = activeReviveInputs_.begin(); it != activeReviveInputs_.end(); ){
				if(nowMs > it->second.expiresAtMs){
					it = activeReviveInputs_.erase(it);
					continue;
				}
				// Refresh helper position from live rig snapshot so walking away immediately breaks revive.
				auto phIt = playerToPeer_.find(it->first);
				if(phIt != playerToPeer_.end()){
					auto pIt = peers_.find(phIt->second);
					if(pIt != peers_.end() && pIt->second && pIt->second->hasSnapshot)
						it->second.input.helperPos = pIt->second->latestSnap.rootPos;
				}
				revInputs.push_back(it->second.input);
				++it;
			}
			const auto dEv = storyCoop_.Downed().Step(dtMs, revInputs);
			if(dEv.stateChanged){
				storyCoop_.MutableMissionState().sharedLivesRemaining = storyCoop_.Downed().SharedLivesRemaining();
				BroadcastCoopDownedStates();
				BroadcastCoopMissionState();
			}
		}else if(!storyCoop_.Downed().IsMissionActive() && !activeReviveInputs_.empty()){
			activeReviveInputs_.clear();
		}
	}

	// Phase V3-9: Idle timeout watchdog (runs every ~1 s when idleTimeoutSec > 0).
	if(cfg_.idleTimeoutSec > 0u && (tickCounter_ % 30u) == 0u){
		const uint32_t timeoutMs = cfg_.idleTimeoutSec * 1000u;
		std::vector<uint8_t> idlePlayers;
		for(const auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			const PeerSession &p = *kv.second;
			if(p.lastActivityMs > 0u && nowMs > p.lastActivityMs && (nowMs - p.lastActivityMs) >= timeoutMs)
				idlePlayers.push_back(p.playerId);
		}
		for(uint8_t pid : idlePlayers){
			auto pIt = playerToPeer_.find(pid);
			if(pIt == playerToPeer_.end()) continue;
			auto peerIt = peers_.find(pIt->second);
			if(peerIt == peers_.end() || !peerIt->second) continue;
			PeerSession &p = *peerIt->second;
			opsLog_.Record(nowMs, "IDLE_KICK",
				"P" + std::to_string(unsigned(pid)) + " (" + p.name + ") idle >= " +
				std::to_string(cfg_.idleTimeoutSec) + "s");
			ByteWriter bye(4);
			bye.WriteU8(static_cast<uint8_t>(PacketType::Disconnect));
			bye.WriteU8(static_cast<uint8_t>(RejectReason::IdleTimeout));
			SendEncrypted(p, Channel::Control, bye.Buffer());
			const PeerHandle h = p.handle;
			transport_->Disconnect(h);
			HandleTransportEvent({ TransportEvent::Type::Disconnected, h, Channel::Control, {} }, nowMs);
		}
	}

	// Step DM / TDM match lifecycle (timer, kill-limit victory, 8 s podium, 3 s rematch countdown).
	StepMatchLifecycle(nowMs);
	if(transport_)
		transport_->Flush();
}

void NetCoordinator::HandleTransportEvent(const TransportEvent &ev, uint32_t nowMs)
{
	if(ev.type == TransportEvent::Type::Connected){
		const std::string remoteIp = transport_ ? transport_->GetPeerRemoteIp(ev.peer) : std::string{};
		if(!remoteIp.empty() && bannedIps_.find(remoteIp) != bannedIps_.end()){
			opsLog_.Record(nowMs, "REJECT", "Blocked banned IP " + remoteIp);
			SendReject(ev.peer, RejectReason::Banned);
			return;
		}
		auto peer = std::make_unique<PeerSession>();
		peer->handle = ev.peer;
		peer->remoteIp = remoteIp;
		peer->lastActivityMs = nowMs;
		peer->pktWindowStartMs = nowMs;
		const uint64_t seed = cfg_.deterministicCryptoSeed
			? (cfg_.deterministicCryptoSeed + (rngSeq_++ * 0x10001u))
			: 0u;
		peer->crypto.GenerateKeyPairFromSeed(serverIdentitySecret_.data());
		FillSecureRandom(peer->serverNonce.data(), peer->serverNonce.size(),
			cfg_.deterministicCryptoSeed ? (seed ^ 0x7777u) : 0u);
		peers_[ev.peer] = std::move(peer);
		return;
	}

	if(ev.type == TransportEvent::Type::Disconnected){
		auto it = peers_.find(ev.peer);
		if(it != peers_.end()){
			uint8_t leavingId = kInvalidPlayerId;
			Vec3 leavingLastPos{};
			if(it->second && it->second->playerId != kInvalidPlayerId){
				leavingId = it->second->playerId;
				opsLog_.Record(nowMs, "LEAVE",
					"P" + std::to_string(unsigned(leavingId)) + " (" + it->second->name +
					(it->second->remoteIp.empty() ? ")" : (", " + it->second->remoteIp + ")")));
				if(it->second->hasSnapshot)
					leavingLastPos = it->second->latestSnap.rootPos;
				playerGrid_.Remove(leavingId);
				playerToPeer_.erase(leavingId);
			}
			peers_.erase(it);

			if(leavingId != kInvalidPlayerId){
				// Release seats/custody and seamlessly adopt or despawn entities owned by the leaver.
				std::vector<uint16_t> ownedByLeaver;
				std::vector<uint16_t> vehiclesWithLeaver;
				for(const auto &kv : ownership_.Entities()){
					const ManagedNetEntity &ent = kv.second;
					if(ent.ownerPlayerId == leavingId)
						ownedByLeaver.push_back(kv.first);
					if(ent.kind == NetEntityKind::Vehicle){
						bool touched = (ent.custodianPlayerId == leavingId);
						for(uint8_t occ : ent.seatOccupants){
							if(occ == leavingId) touched = true;
						}
						if(touched)
							vehiclesWithLeaver.push_back(kv.first);
					}
				}
				for(uint16_t vid : vehiclesWithLeaver){
					uint8_t releasedSeat = 7;
					if(ownership_.ReleaseVehicleSeat(vid, leavingId, &releasedSeat)){
						if(releasedSeat == 0u && cfg_.manifest.mode == GameModeId::StoryCoop){
							if(const ManagedNetEntity *mv = ownership_.Find(vid);
							   mv != nullptr && mv->isMissionEntity &&
							   storyCoop_.ScriptLeadPlayerId() != kInvalidPlayerId &&
							   storyCoop_.ScriptLeadPlayerId() != leavingId){
								uint16_t newEp = 0;
								if(ownership_.TransferOwner(vid, storyCoop_.ScriptLeadPlayerId(), &newEp))
									BroadcastEntityAdopt(vid, storyCoop_.ScriptLeadPlayerId(), newEp, false);
							}
						}
						const ManagedNetEntity *vent = ownership_.Find(vid);
						ByteWriter res(16);
						res.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
						res.WriteU16(vid);
						res.WriteU8(leavingId);
						res.WriteU8(1u);
						res.WriteU8(7u);
						res.WriteU8(kInvalidPlayerId);
						res.WriteU16(vent ? vent->leaseEpoch : 0u);
						BroadcastEncrypted(Channel::Control, res.Buffer());
					}
					if(const ManagedNetEntity *vent = ownership_.Find(vid);
					   vent != nullptr && vent->custodianPlayerId == leavingId){
						ownership_.ClearVehicleCustodian(vid);
						BroadcastVehicleCustody(vid, kInvalidPlayerId, vent->leaseEpoch);
					}
				}
				for(uint16_t eid : ownedByLeaver){
					HandleAmbientReleaseOrAdopt(eid, leavingId, /*ownerDisconnected=*/true, nowMs);
				}
				if(cfg_.manifest.mode == GameModeId::StoryCoop){
					activeReviveInputs_.erase(leavingId);
					std::vector<uint8_t> remainingIds;
					for(const auto &pkv : peers_){
						if(pkv.second && pkv.second->authState == PeerAuthState::Authenticated)
							remainingIds.push_back(pkv.second->playerId);
					}
					CoopLeadAssignEvent failAssign{};
					if(storyCoop_.OnPlayerLeft(leavingId, remainingIds, failAssign)){
						BroadcastCoopLeadAssign(failAssign);
						for(const auto &ekv : ownership_.Entities()){
							if(ekv.second.isMissionEntity && ekv.second.ownerPlayerId == leavingId){
								uint16_t newEp = 0;
								if(ownership_.TransferOwner(ekv.first, failAssign.leadPlayerId, &newEp))
									BroadcastEntityAdopt(ekv.first, failAssign.leadPlayerId, newEp, false);
							}
						}
					}
					if(storyCoop_.Downed().IsMissionActive())
						BroadcastCoopDownedStates();
				}
				if(cfg_.manifest.mode == GameModeId::WaveSurvival && ConnectedPlayerCount() == 0u){
					DespawnAllActiveWaveEnemies();
					waveController_.Reset();
				}
				if(IsObjectiveGameMode(cfg_.manifest.mode) &&
				   objectiveController_.OnPlayerDisconnected(leavingId, leavingLastPos, nowMs)){
					BroadcastObjectiveState();
				}
				BroadcastScoreboard();
				StepMatchLifecycle(nowMs);
			}
		}
		return;
	}

	if(ev.type == TransportEvent::Type::Packet){
		auto it = peers_.find(ev.peer);
		if(it == peers_.end() || !it->second)
			return;
		PeerSession &peer = *it->second;

		// Phase V3-9: Per-peer packet rate limiter & malformed-packet flood protection.
		if(nowMs >= peer.pktWindowStartMs + 1000u){
			peer.lastPktsPerSec = peer.pktsThisSec;
			peer.pktsThisSec = 0u;
			peer.pktWindowStartMs = nowMs;
		}
		const bool isListenHostLocalPeer =
			(cfg_.manifest.hostTier != HostTier::DedicatedServer &&
			 peer.authState == PeerAuthState::Authenticated &&
			 peer.playerId == 0u);
		// Exempt Story Co-op Script Lead's reliable Control channel (e.g. chunked BLAKE2b save mirror
		// transfers) so dedicated-server or transferred Leads are never throttled or kicked mid-save.
		const bool isStoryCoopLeadControl =
			(cfg_.manifest.mode == GameModeId::StoryCoop &&
			 peer.authState == PeerAuthState::Authenticated &&
			 peer.playerId == storyCoop_.ScriptLeadPlayerId() &&
			 ev.channel == Channel::Control);
		if(!isStoryCoopLeadControl)
			peer.pktsThisSec = static_cast<uint16_t>(std::min<uint32_t>(65535u, peer.pktsThisSec + 1u));
		if(!isListenHostLocalPeer && !isStoryCoopLeadControl &&
		   cfg_.maxPacketsPerSec > 0u && peer.pktsThisSec > cfg_.maxPacketsPerSec){
			if(peer.pktsThisSec == cfg_.maxPacketsPerSec + 1u){
				std::fprintf(stderr, "[NetCoord] RATE_LIMIT throttled peer '%s' (%u pkt/s)\n",
					peer.name.empty() ? std::to_string(ev.peer).c_str() : peer.name.c_str(),
					unsigned(peer.pktsThisSec));
				opsLog_.Record(nowMs, "RATE_LIMIT",
					"Throttled peer " + (peer.name.empty() ? std::to_string(ev.peer) : peer.name) +
					" (" + std::to_string(peer.pktsThisSec) + " pkt/s)");
			}
			if(static_cast<uint32_t>(peer.pktsThisSec) > static_cast<uint32_t>(cfg_.maxPacketsPerSec) * 2u){
				std::fprintf(stderr, "[NetCoord] RATE_LIMIT kicking peer '%s' (%u pkt/s)\n",
					peer.name.empty() ? std::to_string(ev.peer).c_str() : peer.name.c_str(),
					unsigned(peer.pktsThisSec));
				if(peer.authState == PeerAuthState::Authenticated){
					ByteWriter bye(4);
					bye.WriteU8(static_cast<uint8_t>(PacketType::Disconnect));
					bye.WriteU8(static_cast<uint8_t>(RejectReason::RateLimited));
					SendEncrypted(peer, Channel::Control, bye.Buffer());
				}else{
					SendReject(peer.handle, RejectReason::RateLimited);
				}
				const PeerHandle h = peer.handle;
				transport_->Disconnect(h);
				HandleTransportEvent({ TransportEvent::Type::Disconnected, h, Channel::Control, {} }, nowMs);
			}
			return;
		}

		if(peer.authState == PeerAuthState::AwaitingHello){
			if(ev.channel == Channel::Control)
				HandleControlPacket(peer, ev.payload.data(), ev.payload.size(), nowMs);
			return;
		}

		// From AwaitingAuth onward, packets are AEAD encrypted under the derived X25519 keys.
		std::vector<uint8_t> plain;
		if(!peer.crypto.OpenPacket(ev.payload.data(), ev.payload.size(),
		                           static_cast<uint8_t>(ev.channel), plain)){
			peer.malformedStrikes += 1u;
			if(peer.authState == PeerAuthState::AwaitingAuth){
				opsLog_.Record(nowMs, "REJECT", "Crypto auth failed from " + peer.remoteIp);
				SendReject(peer.handle, RejectReason::CryptoAuthFailed);
			}else if(peer.malformedStrikes >= 20u){
				opsLog_.Record(nowMs, "RATE_LIMIT",
					"Dropped P" + std::to_string(unsigned(peer.playerId)) + " after 20 malformed/tampered packets");
				ByteWriter bye(4);
				bye.WriteU8(static_cast<uint8_t>(PacketType::Disconnect));
				bye.WriteU8(static_cast<uint8_t>(RejectReason::RateLimited));
				SendEncrypted(peer, Channel::Control, bye.Buffer());
				const PeerHandle h = peer.handle;
				transport_->Disconnect(h);
				HandleTransportEvent({ TransportEvent::Type::Disconnected, h, Channel::Control, {} }, nowMs);
			}
			return;
		}
		HandleEncryptedPacket(peer, ev.channel, plain.data(), plain.size(), nowMs);
	}
}

void NetCoordinator::HandleControlPacket(PeerSession &peer, const uint8_t *data, size_t size, uint32_t /*nowMs*/)
{
	ByteReader r(data, size);
	uint32_t magic = 0;
	uint8_t ptype = 0;
	uint16_t protoVer = 0;
	if(!r.ReadU32(magic) || magic != kProtocolMagic ||
	   !r.ReadU8(ptype) || ptype != static_cast<uint8_t>(PacketType::ClientHello) ||
	   !r.ReadU16(protoVer)){
		SendReject(peer.handle, RejectReason::MalformedPacket);
		return;
	}
	if(protoVer != kProtocolVersion){
		SendReject(peer.handle, RejectReason::ProtocolMismatch);
		return;
	}

	uint8_t clientPub[32]{};
	if(!r.ReadBytes(clientPub, sizeof(clientPub)) ||
	   !r.ReadBytes(peer.clientNonce.data(), peer.clientNonce.size())){
		SendReject(peer.handle, RejectReason::MalformedPacket);
		return;
	}

	if(!peer.crypto.DeriveSessionKeys(/*isServer=*/true, clientPub,
	                                  peer.clientNonce.data(), peer.serverNonce.data())){
		SendReject(peer.handle, RejectReason::CryptoAuthFailed);
		return;
	}

	peer.authState = PeerAuthState::AwaitingAuth;

	ByteWriter w(128);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::ServerChallenge));
	w.WriteBytes(peer.crypto.PublicKey().data(), 32);
	w.WriteBytes(peer.serverNonce.data(), 16);
	cfg_.manifest.Serialize(w);
	transport_->Send(peer.handle, Channel::Control, w.Buffer().data(), w.Size());
}

void NetCoordinator::HandleEncryptedPacket(PeerSession &peer, Channel ch,
                                           const uint8_t *plain, size_t size, uint32_t nowMs)
{
	ByteReader r(plain, size);
	uint8_t ptypeRaw = 0;
	if(!r.ReadU8(ptypeRaw))
		return;
	const PacketType ptype = static_cast<PacketType>(ptypeRaw);

	if(peer.authState == PeerAuthState::AwaitingAuth){
		if(ch != Channel::Control || ptype != PacketType::ClientAuth)
			return;
		SessionManifest cm{};
		std::string name;
		if(!cm.Deserialize(r) || !r.ReadString(name, 32)){
			SendReject(peer.handle, RejectReason::MalformedPacket);
			return;
		}
		std::string providedPassword;
		if(r.Remaining() >= 1u)
			(void)r.ReadString(providedPassword, 32);
		if(!cfg_.lobbyPassword.empty() && !ConstantTimePasswordEquals(cfg_.lobbyPassword, providedPassword)){
			opsLog_.Record(nowMs, "REJECT",
				"Wrong lobby password from " + (name.empty() ? peer.remoteIp : name));
			SendReject(peer.handle, RejectReason::InvalidPassword);
			return;
		}
		const ManifestVerdict verdict = ValidateClientCompatibility(cfg_.manifest, cm);
		if(!verdict.compatible){
			opsLog_.Record(nowMs, "REJECT",
				std::string(RejectReasonName(verdict.reason)) + " from " + (name.empty() ? peer.remoteIp : name));
			SendReject(peer.handle, verdict.reason);
			return;
		}
		const uint8_t newId = AllocatePlayerId();
		if(newId == kInvalidPlayerId){
			opsLog_.Record(nowMs, "REJECT", "Server full for " + (name.empty() ? peer.remoteIp : name));
			SendReject(peer.handle, RejectReason::ServerFull);
			return;
		}
		peer.clientManifest = cm;
		peer.name = name.empty() ? ("Player" + std::to_string(newId)) : name;
		peer.playerId = newId;
		peer.lastActivityMs = nowMs;
		opsLog_.Record(nowMs, "JOIN",
			"P" + std::to_string(unsigned(newId)) + " (" + peer.name +
			(peer.remoteIp.empty() ? ")" : (", " + peer.remoteIp + ")")));
		if(IsCooperativeMode(cfg_.manifest.mode)){
			peer.teamId = 0u;
		}else if(IsTeamGameMode(cfg_.manifest.mode)){
			// Auto-balance on join: place into whichever team currently has fewer players.
			uint8_t c0 = 0, c1 = 0;
			for(const auto &kv : peers_){
				if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
					if((kv.second->teamId % 2u) == 0u) ++c0;
					else ++c1;
				}
			}
			peer.teamId = (c0 <= c1) ? 0u : 1u;
		}else{
			peer.teamId = newId;
		}
		peer.authState = PeerAuthState::Authenticated;
		playerToPeer_[newId] = peer.handle;

		ByteWriter w(96);
		w.WriteU8(static_cast<uint8_t>(PacketType::ServerWelcome));
		w.WriteU8(peer.playerId);
		w.WriteU8(peer.teamId);
		w.WriteU32(nowMs);
		w.WriteString(roomCode_, 16);
		cfg_.manifest.Serialize(w);
		SendEncrypted(peer, Channel::Control, w.Buffer());

		// Synchronize current shared wanted level & active wave state to newly joined peer.
		if(cfg_.manifest.wanted == WantedPolicy::SharedCoop && sharedWantedStars_ > 0){
			ByteWriter ww(8);
			ww.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
			ww.WriteU8(peer.playerId);
			ww.WriteU8(sharedWantedStars_);
			ww.WriteU8(1u);
			SendEncrypted(peer, Channel::Control, ww.Buffer());
		}
		if(cfg_.manifest.mode == GameModeId::WaveSurvival && waveController_.IsStarted()){
			ByteWriter ws(24);
			ws.WriteU8(static_cast<uint8_t>(PacketType::WaveStateUpdate));
			waveController_.State().Encode(ws);
			SendEncrypted(peer, Channel::Control, ws.Buffer());
		}
		if(IsObjectiveGameMode(cfg_.manifest.mode)){
			if(cfg_.manifest.mode == GameModeId::CopsAndCrooks)
				RefreshCopsAndCrooksStagingAssignments(nowMs);
			ByteWriter os(160);
			os.WriteU8(static_cast<uint8_t>(PacketType::ObjectiveStateUpdate));
			objectiveController_.State().Encode(os);
			SendEncrypted(peer, Channel::Control, os.Buffer());
		}
		if(matchState_.phase != MatchPhase::FreeRoam){
			ByteWriter ms(24);
			ms.WriteU8(static_cast<uint8_t>(PacketType::MatchLifecycleUpdate));
			matchState_.Encode(ms);
			SendEncrypted(peer, Channel::Control, ms.Buffer());
		}
		if((cfg_.manifest.mode == GameModeId::FreeRoamCoop || cfg_.manifest.mode == GameModeId::StoryCoop) &&
		   coopActivity_.State().active){
			ByteWriter cw(64);
			cw.WriteU8(static_cast<uint8_t>(PacketType::CoopActivityUpdate));
			coopActivity_.State().Encode(cw);
			SendEncrypted(peer, Channel::Control, cw.Buffer());
		}
		if(cfg_.manifest.mode == GameModeId::StoryCoop){
			const bool isListenZero = (cfg_.manifest.hostTier != HostTier::DedicatedServer);
			CoopLeadAssignEvent assignEv{};
			if(storyCoop_.OnPlayerJoined(peer.playerId, isListenZero, assignEv)){
				BroadcastCoopLeadAssign(assignEv);
			}else if(storyCoop_.ScriptLeadPlayerId() != kInvalidPlayerId){
				CoopLeadAssignEvent curLead{};
				curLead.leadPlayerId = storyCoop_.ScriptLeadPlayerId();
				curLead.campaignId = storyCoop_.CampaignId();
				curLead.reason = CoopLeadReason::InitialHost;
				ByteWriter lw(16);
				lw.WriteU8(static_cast<uint8_t>(PacketType::CoopLeadAssign));
				curLead.Encode(lw);
				SendEncrypted(peer, Channel::Control, lw.Buffer());
			}
			{
				ByteWriter mw(256);
				mw.WriteU8(static_cast<uint8_t>(PacketType::CoopMissionStateSync));
				storyCoop_.MissionState().Encode(mw);
				SendEncrypted(peer, Channel::Control, mw.Buffer());
			}
			if(!storyCoop_.BlipBatch().blips.empty() || !storyCoop_.BlipBatch().markers.empty()){
				ByteWriter bw(512);
				bw.WriteU8(static_cast<uint8_t>(PacketType::CoopMissionBlipSync));
				storyCoop_.BlipBatch().Encode(bw);
				SendEncrypted(peer, Channel::Control, bw.Buffer());
			}
			if(hasActiveCutsceneStart_ && storyCoop_.CutsceneActive()){
				CoopCutsceneSyncEvent lateStart = activeCutsceneStart_;
				if(nowMs >= activeCutsceneStartServerMs_)
					lateStart.cutsceneTimeMs = nowMs - activeCutsceneStartServerMs_;
				ByteWriter cw(1024);
				cw.WriteU8(static_cast<uint8_t>(PacketType::CoopCutsceneSync));
				lateStart.Encode(cw);
				SendEncrypted(peer, Channel::Control, cw.Buffer());
			}
			{
				ByteWriter gw(192);
				gw.WriteU8(static_cast<uint8_t>(PacketType::CoopHideoutGarageSync));
				storyCoop_.GarageSnapshot().Encode(gw);
				SendEncrypted(peer, Channel::Control, gw.Buffer());
			}
			// Immediately push the Script Lead's (or any active teammate's) latest rig pose so
			// newly joined Story Co-op players spawn right beside the host on frame 0!
			{
				const uint8_t leadPid = storyCoop_.ScriptLeadPlayerId();
				const PeerSession *anchorPeer = nullptr;
				if(leadPid != kInvalidPlayerId && leadPid != peer.playerId){
					if(auto phIt = playerToPeer_.find(leadPid); phIt != playerToPeer_.end()){
						if(auto pIt = peers_.find(phIt->second);
						   pIt != peers_.end() && pIt->second && pIt->second->hasSnapshot){
							anchorPeer = pIt->second.get();
						}
					}
				}
				if(anchorPeer == nullptr){
					for(const auto &pkv : peers_){
						if(pkv.second && pkv.second->authState == PeerAuthState::Authenticated &&
						   pkv.second->playerId != peer.playerId && pkv.second->hasSnapshot){
							anchorPeer = pkv.second.get();
							break;
						}
					}
				}
				if(anchorPeer != nullptr){
					ByteWriter rw(160);
					rw.WriteU8(static_cast<uint8_t>(PacketType::VrRigSnapshot));
					rw.WriteU32(nowMs);
					anchorPeer->latestSnap.Encode(rw);
					SendEncrypted(peer, Channel::Control, rw.Buffer());
				}
			}
			BroadcastCoopDownedStates();
		}
		// Sync existing peers' chosen cosmetic avatars to the newly joined player.
		for(auto &ekv : peers_){
			if(!ekv.second || ekv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(ekv.second->playerId == peer.playerId || ekv.second->avatarId == 0u)
				continue;
			ByteWriter avw(8);
			avw.WriteU8(static_cast<uint8_t>(PacketType::PlayerAvatarSync));
			avw.WriteU8(ekv.second->playerId);
			avw.WriteU16(ekv.second->avatarId);
			SendEncrypted(peer, Channel::Control, avw.Buffer());
		}
		if(hasWorldEnv_){
			NetWorldEnvironmentSnapshot envNow = worldEnv_;
			const uint32_t dtMs = (nowMs >= worldEnv_.serverTimeMs) ? (nowMs - worldEnv_.serverTimeMs) : 0u;
			if(envNow.worldCyclePhaseMs <= 0x3FFFFu)
				envNow.worldCyclePhaseMs = (envNow.worldCyclePhaseMs + dtMs) & 0x3FFFFu;
			if(envNow.bridgePhaseMs != 0xFFFFu){
				envNow.bridgePhaseMs = static_cast<uint16_t>(std::min<uint32_t>((envNow.bridgePhaseMs + dtMs) & 0xFFFFu, 65534u));
				ComputeBridgeStateAndLiftFromPhase(envNow.bridgePhaseMs, envNow.bridgeState, envNow.bridgeLiftQ);
			}
			envNow.serverTimeMs = nowMs;
			ByteWriter ew(48);
			ew.WriteU8(static_cast<uint8_t>(PacketType::WorldEnvironmentSync));
			envNow.Encode(ew);
			SendEncrypted(peer, Channel::Control, ew.Buffer());
		}
		for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
			if(policeHeliStates_[slot].IsActive()){
				ByteWriter hw(80);
				hw.WriteU8(static_cast<uint8_t>(PacketType::PoliceHeliUpdate));
				policeHeliStates_[slot].Encode(hw);
				SendEncrypted(peer, Channel::Control, hw.Buffer());
			}
		}

		// Late-join world sync: transmit currently active entities (initial set trimmed by AOI on first rig snapshot).
		BroadcastScoreboard();
		for(const auto &ekv : ownership_.Entities()){
			ManagedNetEntity ent = ekv.second;
			if(ent.kind == NetEntityKind::Vehicle){
				NetVehicleSnapshot latestVs{};
				if(GetLatestVehicleSnapshot(ent.entityId, latestVs))
					ent.position = latestVs.position;
			}else if(ent.kind == NetEntityKind::AmbientPed){
				NetAmbientPedSnapshot latestPs{};
				if(GetLatestAmbientPedSnapshot(ent.entityId, latestPs))
					ent.position = latestPs.position;
			}
			SendEntitySpawnToPeer(peer, ent);
			if(ent.kind == NetEntityKind::Vehicle && ent.bombType != 0u){
				ByteWriter bw(8);
				bw.WriteU8(static_cast<uint8_t>(PacketType::VehicleBombSync));
				bw.WriteU8(ent.ownerPlayerId);
				bw.WriteU16(ent.entityId);
				bw.WriteU8(ent.bombType);
				bw.WriteU8(0u);
				SendEncrypted(peer, Channel::Events, bw.Buffer());
			}
		}
		return;
	}

	if(peer.authState != PeerAuthState::Authenticated)
		return;

	if(ptype != PacketType::VrRigSnapshot && ptype != PacketType::PlayerHealthSync)
		peer.lastActivityMs = nowMs;

	switch(ptype){
	case PacketType::VrRigSnapshot: {
		NetVrRigSnapshot snap{};
		if(!snap.Decode(r))
			return;
		const float movedSq =
			(snap.rootPos.x - peer.lastActivityPos.x) * (snap.rootPos.x - peer.lastActivityPos.x) +
			(snap.rootPos.y - peer.lastActivityPos.y) * (snap.rootPos.y - peer.lastActivityPos.y);
		if(!peer.hasSnapshot || movedSq > 0.25f || std::fabs(snap.bodyYawRad - peer.latestSnap.bodyYawRad) > 0.08f){
			peer.lastActivityMs = nowMs;
			peer.lastActivityPos = snap.rootPos;
		}
		snap.playerId = peer.playerId; // Authoritative player ID enforcement
		snap.headLocalOffset = ClampHeadLocalOffset(snap.headLocalOffset);
		const bool firstSnap = !peer.hasSnapshot;
		const Vec3 prevPos = peer.latestSnap.rootPos;
		const bool largeJump = !firstSnap &&
			((snap.rootPos.x - prevPos.x) * (snap.rootPos.x - prevPos.x) +
			 (snap.rootPos.y - prevPos.y) * (snap.rootPos.y - prevPos.y) +
			 (snap.rootPos.z - prevPos.z) * (snap.rootPos.z - prevPos.z) > 25.0f * 25.0f);
		peer.latestSnap = snap;
		peer.hasSnapshot = true;
		peer.rigBuffer.Push(nowMs, snap);
		peer.history[peer.historyWriteIdx] = { nowMs, snap, true };
		peer.historyWriteIdx = (peer.historyWriteIdx + 1u) % kHistoryTicks;
		playerGrid_.Upsert(peer.playerId, snap.rootPos);
		if(firstSnap || largeJump)
			SyncPeerAoiRelevancy(peer, nowMs);

		ByteWriter out(64);
		out.WriteU8(static_cast<uint8_t>(PacketType::VrRigSnapshot));
		out.WriteU32(nowMs);
		snap.Encode(out);

		// Spatial-interest-filtered relay:
		// - Send at full 20-30 Hz to peers currently inside playerInterestRadiusMeters.
		// - If this player just moved/teleported out of a peer's AOI (e.g. busted -> police station,
		//   wasted -> hospital, or drove away), send ONE reliable final snapshot to peers that were
		//   within AOI at prevPos so their remote avatar never stays frozen at the old spot!
		std::vector<uint32_t> nearbyIds;
		playerGrid_.QueryRadius(snap.rootPos, cfg_.playerInterestRadiusMeters, nearbyIds);
		std::unordered_set<uint8_t> sentTo;
		sentTo.reserve(nearbyIds.size() + 4u);
		const Channel curCh = largeJump ? Channel::Events : Channel::Snapshots;
		for(uint32_t pid32 : nearbyIds){
			const uint8_t pid = static_cast<uint8_t>(pid32);
			if(pid == peer.playerId || !sentTo.insert(pid).second)
				continue;
			auto pHandleIt = playerToPeer_.find(pid);
			if(pHandleIt == playerToPeer_.end())
				continue;
			auto targetIt = peers_.find(pHandleIt->second);
			if(targetIt != peers_.end() && targetIt->second &&
			   targetIt->second->authState == PeerAuthState::Authenticated){
				SendEncrypted(*targetIt->second, curCh, out.Buffer());
			}
		}
		if(!firstSnap){
			const float movedSq =
				(snap.rootPos.x - prevPos.x) * (snap.rootPos.x - prevPos.x) +
				(snap.rootPos.y - prevPos.y) * (snap.rootPos.y - prevPos.y) +
				(snap.rootPos.z - prevPos.z) * (snap.rootPos.z - prevPos.z);
			if(movedSq > 1.0f){
				std::vector<uint32_t> prevNearbyIds;
				playerGrid_.QueryRadius(prevPos, cfg_.playerInterestRadiusMeters, prevNearbyIds);
				for(uint32_t pid32 : prevNearbyIds){
					const uint8_t pid = static_cast<uint8_t>(pid32);
					if(pid == peer.playerId || !sentTo.insert(pid).second)
						continue;
					auto pHandleIt = playerToPeer_.find(pid);
					if(pHandleIt == playerToPeer_.end())
						continue;
					auto targetIt = peers_.find(pHandleIt->second);
					if(targetIt != peers_.end() && targetIt->second &&
					   targetIt->second->authState == PeerAuthState::Authenticated){
						SendEncrypted(*targetIt->second, Channel::Events, out.Buffer());
					}
				}
			}
		}
		break;
	}
	case PacketType::WeaponFireEvent: {
		WeaponFireNotification ev{};
		uint8_t flags = 0;
		if(!r.ReadU8(ev.weaponType) || !r.ReadU8(ev.handIndex) || !r.ReadU8(flags) ||
		   !r.ReadU16(ev.shotSeq) || !r.ReadU32(ev.clientShotServerTimeMs) ||
		   !r.ReadU16(ev.spreadSeed) || !r.ReadU8(ev.hitKind) || !r.ReadU16(ev.hitEntityId) ||
		   !r.ReadF32(ev.muzzlePos.x) || !r.ReadF32(ev.muzzlePos.y) || !r.ReadF32(ev.muzzlePos.z) ||
		   !r.ReadF32(ev.aimDir.x) || !r.ReadF32(ev.aimDir.y) || !r.ReadF32(ev.aimDir.z) ||
		   !r.ReadF32(ev.impactPos.x) || !r.ReadF32(ev.impactPos.y) || !r.ReadF32(ev.impactPos.z))
			return;
		if(!std::isfinite(ev.muzzlePos.x) || !std::isfinite(ev.muzzlePos.y) || !std::isfinite(ev.muzzlePos.z) ||
		   !std::isfinite(ev.impactPos.x) || !std::isfinite(ev.impactPos.y) || !std::isfinite(ev.impactPos.z))
			return;
		ev.shooterPlayerId = peer.playerId;
		ev.handIndex = (ev.handIndex == 0u) ? 0u : 1u;
		ev.aimDir = NormalizeDir(ev.aimDir);
		ev.hasImpact = (flags & 1u) != 0u;
		if(ev.hitKind > WEAPON_HIT_PLAYER)
			ev.hitKind = WEAPON_HIT_WORLD;
		ev.muzzlePos.x = ClampF(ev.muzzlePos.x, -3000.0f, 3000.0f);
		ev.muzzlePos.y = ClampF(ev.muzzlePos.y, -3000.0f, 3000.0f);
		ev.muzzlePos.z = ClampF(ev.muzzlePos.z, -200.0f, 800.0f);
		ev.impactPos.x = ClampF(ev.impactPos.x, -3000.0f, 3000.0f);
		ev.impactPos.y = ClampF(ev.impactPos.y, -3000.0f, 3000.0f);
		ev.impactPos.z = ClampF(ev.impactPos.z, -200.0f, 800.0f);

		// Preserve full 7 s anti-spawn-camp invincibility in PvP modes.
		if(!IsPvpCombatMode(cfg_.manifest.mode))
			peer.spawnProtectedUntilMs = 0u;

		// Authoritative server-rewind hitscan validation against ambient peds & vehicles.
		ValidateWeaponFireWorldRewind(peer, ev, nowMs);

		if(serverWeaponFireQueue_.size() < 128u)
			serverWeaponFireQueue_.push_back(ev);

		ByteWriter out(72);
		out.WriteU8(static_cast<uint8_t>(PacketType::WeaponFireEvent));
		out.WriteU8(ev.shooterPlayerId);
		out.WriteU16(kInvalidEntityId); // shooterEntityId (player shot)
		out.WriteU8(ev.weaponType);
		out.WriteU8(ev.handIndex);
		out.WriteU8(ev.hasImpact ? 1u : 0u);
		out.WriteU16(ev.shotSeq);
		out.WriteU32(ev.clientShotServerTimeMs);
		out.WriteU16(ev.spreadSeed);
		out.WriteU8(ev.hitKind);
		out.WriteU16(ev.hitEntityId);
		out.WriteF32(ev.muzzlePos.x);
		out.WriteF32(ev.muzzlePos.y);
		out.WriteF32(ev.muzzlePos.z);
		out.WriteF32(ev.aimDir.x);
		out.WriteF32(ev.aimDir.y);
		out.WriteF32(ev.aimDir.z);
		out.WriteF32(ev.impactPos.x);
		out.WriteF32(ev.impactPos.y);
		out.WriteF32(ev.impactPos.z);

		constexpr float kFireRelayRadiusSq = 260.0f * 260.0f;
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			PeerSession &dst = *kv.second;
			if(dst.playerId == peer.playerId)
				continue;
			if(dst.hasSnapshot){
				const float dx = dst.latestSnap.rootPos.x - ev.muzzlePos.x;
				const float dy = dst.latestSnap.rootPos.y - ev.muzzlePos.y;
				if(dx * dx + dy * dy > kFireRelayRadiusSq)
					continue;
			}
			SendEncrypted(dst, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::DamageClaimEvent: {
		DamageClaim claim{};
		if(!r.ReadU8(claim.targetPlayerId) ||
		   !r.ReadU32(claim.clientShotServerTimeMs) ||
		   !r.ReadF32(claim.rayOrigin.x) || !r.ReadF32(claim.rayOrigin.y) || !r.ReadF32(claim.rayOrigin.z) ||
		   !r.ReadF32(claim.rayDir.x) || !r.ReadF32(claim.rayDir.y) || !r.ReadF32(claim.rayDir.z) ||
		   !r.ReadF32(claim.maxRangeMeters) || !r.ReadU8(claim.weaponType) || !r.ReadU8(claim.baseDamage))
			return;

		if(!IsPvpCombatMode(cfg_.manifest.mode))
			peer.spawnProtectedUntilMs = 0u;
		const DamageOutcome res = EvaluateLagCompensatedHit(peer.playerId, claim, nowMs);
		if(!res.accepted)
			return;

		ByteWriter dmgMsg(48);
		dmgMsg.WriteU8(static_cast<uint8_t>(PacketType::DamageAppliedEvent));
		dmgMsg.WriteU8(res.shooterId);
		dmgMsg.WriteU8(res.targetId);
		dmgMsg.WriteU8(res.damageApplied);
		dmgMsg.WriteU8(res.remainingHealth);
		dmgMsg.WriteU8(static_cast<uint8_t>((res.headshot ? 1u : 0u) | (res.killed ? 2u : 0u)));
		dmgMsg.WriteF32(res.respawnPos.x);
		dmgMsg.WriteF32(res.respawnPos.y);
		dmgMsg.WriteF32(res.respawnPos.z);
		dmgMsg.WriteU8(res.remainingArmour);

		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
				SendEncrypted(*kv.second, Channel::Events, dmgMsg.Buffer());
		}

		if(res.killed){
			if(IsObjectiveGameMode(cfg_.manifest.mode)){
				std::vector<ObjectiveScoreAward> killAwards;
				if(objectiveController_.OnPlayerKilled(res.targetId, res.shooterId, res.deathPos, nowMs, killAwards)){
					for(const auto &a : killAwards){
						auto phIt = playerToPeer_.find(a.playerId);
						if(phIt != playerToPeer_.end()){
							auto pIt = peers_.find(phIt->second);
							if(pIt != peers_.end() && pIt->second)
								pIt->second->score += a.points;
						}
					}
					BroadcastObjectiveState();
				}
			}
			BroadcastScoreboard();
			StepMatchLifecycle(nowMs);
		}
		break;
	}
	case PacketType::EntitySpawn: {
		uint8_t kindRaw = 0, tierRaw = 0;
		uint16_t modelId = 0;
		Vec3 pos{};
		uint8_t colour1 = 0xFFu, colour2 = 0xFFu;
		int8_t extra0 = -1, extra1 = -1;
		if(!r.ReadU8(kindRaw) || !r.ReadU16(modelId) || !r.ReadU8(tierRaw) ||
		   !r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z) ||
		   !r.ReadU8(colour1) || !r.ReadU8(colour2) || !r.ReadI8(extra0) || !r.ReadI8(extra1))
			return;
		if(kindRaw > static_cast<uint8_t>(NetEntityKind::ThrownWeapon) ||
		   tierRaw > static_cast<uint8_t>(OwnershipTier::MissionAuthoritative))
			return;
		if(tierRaw == static_cast<uint8_t>(OwnershipTier::MissionAuthoritative) &&
		   (cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId()))
			tierRaw = static_cast<uint8_t>(OwnershipTier::PromotedActive);

		const NetEntityKind kind = static_cast<NetEntityKind>(kindRaw);
		const OwnershipTier tier = static_cast<OwnershipTier>(tierRaw);

		if(tier == OwnershipTier::CruiseOwned){
			const ClusterSpawnQuota quota = CurrentClusterQuota();
			if(kind == NetEntityKind::Vehicle &&
			   ownership_.CountByKind(NetEntityKind::Vehicle, OwnershipTier::CruiseOwned) >= quota.maxVehicles)
				return;
			if(kind == NetEntityKind::AmbientPed &&
			   ownership_.CountByKind(NetEntityKind::AmbientPed, OwnershipTier::CruiseOwned) >= quota.maxPeds)
				return;

			std::vector<PlayerBubbleObserver> observers;
			for(const auto &kv : peers_){
				if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->hasSnapshot){
					const float yaw = kv.second->latestSnap.bodyYawRad;
					observers.push_back({
						kv.second->playerId, kv.second->teamId, kv.second->latestSnap.rootPos,
						{ -std::sin(yaw), std::cos(yaw), 0.0f }, true
					});
				}
			}
			if(!observers.empty() && !CanSpawnAmbientForAllPlayers(pos, peer.playerId, observers, false))
				return;
		}else if(ownership_.ActiveCount() >= 128u){
			return;
		}

		const uint16_t eid = ownership_.SpawnEntity(kind, modelId, peer.playerId, pos, tier);
		ownership_.SetEntityVisualAppearance(eid, colour1, colour2, extra0, extra1);
		if(const ManagedNetEntity *ent = ownership_.Find(eid))
			BroadcastEntitySpawn(*ent);
		break;
	}
	case PacketType::EntityDespawn: {
		uint16_t entityId = kInvalidEntityId;
		if(!r.ReadU16(entityId))
			return;
		if(waveEnemyIds_.find(entityId) != waveEnemyIds_.end()){
			ReportWaveEnemyEliminated(entityId, nowMs, peer.playerId);
		}else if(const ManagedNetEntity *ent = ownership_.Find(entityId)){
			if(ent->ownerPlayerId == peer.playerId && ownership_.RemoveEntity(entityId)){
				vehicleSnapBuffers_.erase(entityId);
				ambientPedSnapBuffers_.erase(entityId);
				tempPromotedUntilMs_.erase(entityId);
				BroadcastEntityDespawn(entityId);
			}
		}
		break;
	}
	case PacketType::VehicleSnapshot: {
		NetVehicleSnapshot snap{};
		if(!snap.Decode(r))
			return;
		if(!ownership_.AcceptOwnerUpdate(snap.entityId, peer.playerId, snap.leaseEpoch, snap.position))
			return;
		vehicleSnapBuffers_[snap.entityId].Push(nowMs, snap);

		std::vector<uint32_t> nearbyPlayers;
		playerGrid_.QueryRadius(snap.position, 320.0f, nearbyPlayers);

		ByteWriter out(48);
		out.WriteU8(static_cast<uint8_t>(PacketType::VehicleSnapshot));
		out.WriteU32(nowMs);
		snap.Encode(out);

		const ManagedNetEntity *vehEnt = ownership_.Find(snap.entityId);
		for(uint32_t pid32 : nearbyPlayers){
			const uint8_t pid = static_cast<uint8_t>(pid32);
			if(pid == peer.playerId) continue;
			auto phIt = playerToPeer_.find(pid);
			if(phIt == playerToPeer_.end()) continue;
			auto targetIt = peers_.find(phIt->second);
			if(targetIt != peers_.end() && targetIt->second &&
			   targetIt->second->authState == PeerAuthState::Authenticated){
				PeerSession &dst = *targetIt->second;
				if(vehEnt != nullptr && dst.knownEntities.find(snap.entityId) == dst.knownEntities.end()){
					ManagedNetEntity spawnEnt = *vehEnt;
					spawnEnt.position = snap.position;
					SendEntitySpawnToPeer(dst, spawnEnt);
				}
				SendEncrypted(dst, Channel::Snapshots, out.Buffer());
				dst.lastEntitySentMs[snap.entityId] = nowMs;
			}
		}
		break;
	}
	case PacketType::AmbientBatchSnapshot: {
		uint8_t pedCount = 0, vehCount = 0;
		if(!r.ReadU8(pedCount) || !r.ReadU8(vehCount))
			return;
		std::vector<NetAmbientPedSnapshot> validPeds;
		std::vector<NetVehicleSnapshot> validVehs;
		validPeds.reserve(pedCount);
		validVehs.reserve(vehCount);

		for(uint8_t i = 0; i < pedCount; ++i){
			NetAmbientPedSnapshot ps{};
			if(!ps.Decode(r)) return;
			if(ownership_.AcceptOwnerUpdate(ps.entityId, peer.playerId, ps.leaseEpoch, ps.position)){
				ambientPedSnapBuffers_[ps.entityId].Push(nowMs, ps);
				validPeds.push_back(ps);
			}
		}
		for(uint8_t i = 0; i < vehCount; ++i){
			NetVehicleSnapshot vs{};
			if(!vs.Decode(r)) return;
			if(ownership_.AcceptOwnerUpdate(vs.entityId, peer.playerId, vs.leaseEpoch, vs.position)){
				vehicleSnapBuffers_[vs.entityId].Push(nowMs, vs);
				validVehs.push_back(vs);
			}
		}
		if(validPeds.empty() && validVehs.empty())
			return;

		// Relay only AOI-relevant entities with distance-tiered update throttling per peer.
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			PeerSession &dst = *kv.second;
			if(dst.playerId == peer.playerId || !dst.hasSnapshot)
				continue;

			const Vec3 &dstPos = dst.latestSnap.rootPos;
			const HostTier dstTier = dst.clientManifest.hostTier;
			std::vector<NetAmbientPedSnapshot> dstPeds;
			std::vector<NetVehicleSnapshot> dstVehs;
			for(const auto &ps : validPeds){
				if(dst.knownEntities.find(ps.entityId) == dst.knownEntities.end())
					continue;
				const float dx = ps.position.x - dstPos.x;
				const float dy = ps.position.y - dstPos.y;
				const float d2 = dx * dx + dy * dy;
				const ManagedNetEntity *ent = ownership_.Find(ps.entityId);
				const bool urgent = (ps.health == 0u) || (ent && ent->destroyed);
				const bool boosted = urgent || (ent && IsHighPriorityEntityForPeer(*ent, dst)) ||
					IsEntityTemporarilyPromoted(ps.entityId, nowMs);
				const uint32_t minInt = ComputeAoiSnapshotIntervalMs(dstTier, d2, boosted);
				auto lsIt = dst.lastEntitySentMs.find(ps.entityId);
				if(!urgent && lsIt != dst.lastEntitySentMs.end() && nowMs >= lsIt->second &&
				   (nowMs - lsIt->second) < minInt)
					continue;
				dst.lastEntitySentMs[ps.entityId] = nowMs;
				dstPeds.push_back(ps);
			}
			for(const auto &vs : validVehs){
				if(dst.knownEntities.find(vs.entityId) == dst.knownEntities.end())
					continue;
				const float dx = vs.position.x - dstPos.x;
				const float dy = vs.position.y - dstPos.y;
				const float d2 = dx * dx + dy * dy;
				const ManagedNetEntity *ent = ownership_.Find(vs.entityId);
				const bool urgent = (vs.health == 0u) || (ent && ent->destroyed);
				const bool boosted = urgent || (ent && IsHighPriorityEntityForPeer(*ent, dst)) ||
					IsEntityTemporarilyPromoted(vs.entityId, nowMs);
				const uint32_t minInt = ComputeAoiSnapshotIntervalMs(dstTier, d2, boosted);
				auto lsIt = dst.lastEntitySentMs.find(vs.entityId);
				if(!urgent && lsIt != dst.lastEntitySentMs.end() && nowMs >= lsIt->second &&
				   (nowMs - lsIt->second) < minInt)
					continue;
				dst.lastEntitySentMs[vs.entityId] = nowMs;
				dstVehs.push_back(vs);
			}
			if(dstPeds.empty() && dstVehs.empty())
				continue;

			constexpr size_t kMaxPlainChunkBytes = kMaxSafeMtu - 100u;
			size_t pi = 0, ci = 0;
			while(pi < dstPeds.size() || ci < dstVehs.size()){
				size_t chunkBytes = 7u;
				size_t pChunk = 0, cChunk = 0;
				while(pi + pChunk < dstPeds.size() && pChunk < 255u &&
				      (pChunk == 0 || chunkBytes + dstPeds[pi + pChunk].WireBytes() <= kMaxPlainChunkBytes)){
					chunkBytes += dstPeds[pi + pChunk].WireBytes();
					++pChunk;
				}
				while(ci + cChunk < dstVehs.size() && cChunk < 255u &&
				      (chunkBytes + kVehicleSnapshotWireBytes <= kMaxPlainChunkBytes || (pChunk == 0 && cChunk == 0))){
					chunkBytes += kVehicleSnapshotWireBytes;
					++cChunk;
				}
				ByteWriter out(chunkBytes);
				out.WriteU8(static_cast<uint8_t>(PacketType::AmbientBatchSnapshot));
				out.WriteU32(nowMs);
				out.WriteU8(static_cast<uint8_t>(pChunk));
				out.WriteU8(static_cast<uint8_t>(cChunk));
				for(size_t i = 0; i < pChunk; ++i) dstPeds[pi + i].Encode(out);
				for(size_t i = 0; i < cChunk; ++i) dstVehs[ci + i].Encode(out);
				SendEncrypted(dst, Channel::AmbientVoice, out.Buffer());
				pi += pChunk;
				ci += cChunk;
			}
		}
		break;
	}
	case PacketType::SeatClaimRequest: {
		uint16_t vehicleId = kInvalidEntityId;
		uint8_t requestedSeat = 0;
		uint8_t maxSeats = 4;
		if(!r.ReadU16(vehicleId) || !r.ReadU8(requestedSeat))
			return;
		if(r.Remaining() >= 1u)
			r.ReadU8(maxSeats);
		maxSeats = std::clamp<uint8_t>(maxSeats, 1u, 4u);
		if(requestedSeat >= maxSeats){
			if(maxSeats <= 1u){
				ByteWriter res(16);
				res.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
				res.WriteU16(vehicleId);
				res.WriteU8(peer.playerId);
				res.WriteU8(0u);
				res.WriteU8(7u);
				res.WriteU8(kInvalidPlayerId);
				res.WriteU16(0u);
				BroadcastEncrypted(Channel::Control, res.Buffer());
				break;
			}
			requestedSeat = 1u;
		}

		// P1-7: CTF flag & Rat Race bullion carriers are restricted to on-foot or passenger seat (no driving!).
		if(requestedSeat == 0u &&
		   objectiveController_.IsPlayerCarryingRestrictedObjective(peer.playerId)){
			ByteWriter res(16);
			res.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
			res.WriteU16(vehicleId);
			res.WriteU8(peer.playerId);
			res.WriteU8(0u);
			res.WriteU8(7u);
			res.WriteU8(kInvalidPlayerId);
			res.WriteU16(0u);
			BroadcastEncrypted(Channel::Control, res.Buffer());
			break;
		}

		const uint8_t currentOccupant = ownership_.FindSeatOccupant(vehicleId, requestedSeat);
		uint8_t occupantTeamId = kInvalidPlayerId;
		if(currentOccupant != kInvalidPlayerId){
			auto ohIt = playerToPeer_.find(currentOccupant);
			if(ohIt != playerToPeer_.end()){
				auto opIt = peers_.find(ohIt->second);
				if(opIt != peers_.end() && opIt->second)
					occupantTeamId = opIt->second->teamId;
			}
		}

		const bool wasAmbientCar = [&]() {
			const ManagedNetEntity *cur = ownership_.Find(vehicleId);
			return cur != nullptr && cur->kind == NetEntityKind::Vehicle &&
			       !cur->isSessionVehicle && !cur->isMissionEntity;
		}();

		const bool allowCarjackFriendlyFire = !IsTeamGameMode(cfg_.manifest.mode);
		const SeatClaimOutcome outcome = ownership_.TryClaimVehicleSeat(
			vehicleId, requestedSeat, peer.playerId, peer.teamId,
			occupantTeamId, allowCarjackFriendlyFire, tickCounter_, maxSeats);

		if(outcome.granted && outcome.assignedSeat == 0){
			ownership_.ClearVehicleCustodian(vehicleId);
			if(wasAmbientCar){
				uint16_t promoEpoch = outcome.newLeaseEpoch;
				ownership_.PromoteAmbientCarToSession(vehicleId, peer.playerId, &promoEpoch);
				ByteWriter pm(12);
				pm.WriteU8(static_cast<uint8_t>(PacketType::CarPromoted));
				pm.WriteU16(vehicleId);
				pm.WriteU8(peer.playerId);
				pm.WriteU16(promoEpoch);
				BroadcastEncrypted(Channel::Control, pm.Buffer());
			}
		}

		ByteWriter res(16);
		res.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
		res.WriteU16(vehicleId);
		res.WriteU8(peer.playerId);
		res.WriteU8(outcome.granted ? 1u : 0u);
		res.WriteU8(outcome.assignedSeat);
		res.WriteU8(outcome.ejectedPlayerId);
		res.WriteU16(outcome.newLeaseEpoch);
		BroadcastEncrypted(Channel::Control, res.Buffer());

		// Sync the driver's current car radio station & armed 8-Ball bomb state to newly boarded passengers!
		if(outcome.granted && outcome.assignedSeat >= 1u){
			if(const ManagedNetEntity *vent = ownership_.Find(vehicleId)){
				if(vent->radioStation != 0xFFu){
					const uint32_t elapsed = (nowMs >= vent->radioSyncedServerMs)
						? (nowMs - vent->radioSyncedServerMs)
						: 0u;
					ByteWriter rw(20);
					rw.WriteU8(static_cast<uint8_t>(PacketType::VehicleRadioSync));
					rw.WriteU8(vent->seatOccupants[0]);
					rw.WriteU16(vehicleId);
					rw.WriteU8(vent->radioStation);
					rw.WriteU32(vent->radioTrackPosMs + elapsed);
					rw.WriteU32(nowMs);
					rw.WriteU32(vent->radioCustomTrackHash);
					SendEncrypted(peer, Channel::Events, rw.Buffer());
				}
				if(vent->bombType != 0u){
					ByteWriter bw(8);
					bw.WriteU8(static_cast<uint8_t>(PacketType::VehicleBombSync));
					bw.WriteU8(vent->ownerPlayerId);
					bw.WriteU16(vehicleId);
					bw.WriteU8(vent->bombType);
					bw.WriteU8(0u);
					SendEncrypted(peer, Channel::Events, bw.Buffer());
				}
			}
		}
		break;
	}
	case PacketType::SeatLeaveRequest: {
		uint16_t vehicleId = kInvalidEntityId;
		if(!r.ReadU16(vehicleId))
			return;
		uint8_t releasedSeat = 7;
		if(ownership_.ReleaseVehicleSeat(vehicleId, peer.playerId, &releasedSeat)){
			if(releasedSeat == 0u && cfg_.manifest.mode == GameModeId::StoryCoop){
				if(const ManagedNetEntity *mv = ownership_.Find(vehicleId);
				   mv != nullptr && mv->isMissionEntity &&
				   storyCoop_.ScriptLeadPlayerId() != kInvalidPlayerId &&
				   mv->ownerPlayerId != storyCoop_.ScriptLeadPlayerId()){
					uint16_t newEp = 0;
					if(ownership_.TransferOwner(vehicleId, storyCoop_.ScriptLeadPlayerId(), &newEp))
						BroadcastEntityAdopt(vehicleId, storyCoop_.ScriptLeadPlayerId(), newEp, false);
				}
			}
			const ManagedNetEntity *ent = ownership_.Find(vehicleId);
			ByteWriter res(16);
			res.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
			res.WriteU16(vehicleId);
			res.WriteU8(peer.playerId);
			res.WriteU8(1u);
			res.WriteU8(7u); // On-foot
			res.WriteU8(kInvalidPlayerId);
			res.WriteU16(ent ? ent->leaseEpoch : 0u);
			BroadcastEncrypted(Channel::Control, res.Buffer());

			// Grant short-lived custodian ownership to the exiting driver until the car comes to rest
			// (for Story Co-op mission vehicles, custody already returned directly to the Script Lead).
			if(releasedSeat == 0 && ent != nullptr && !ent->destroyed && !ent->isMissionEntity){
				ownership_.SetVehicleCustodian(vehicleId, peer.playerId);
				const ManagedNetEntity *updated = ownership_.Find(vehicleId);
				BroadcastVehicleCustody(vehicleId, peer.playerId, updated ? updated->leaseEpoch : 1u);
			}
		}
		break;
	}
	case PacketType::WorldEntityDamage: {
		uint16_t entityId = kInvalidEntityId;
		uint16_t damageAmount = 0;
		uint8_t weaponType = 0;
		if(!r.ReadU16(entityId) || !r.ReadU16(damageAmount) || !r.ReadU8(weaponType))
			return;
		if(damageAmount > 2500u)
			return;
		ManagedNetEntity *ent = ownership_.FindMutable(entityId);
		if(!ent)
			return;
		if(peer.hasSnapshot){
			const float dx = peer.latestSnap.rootPos.x - ent->position.x;
			const float dy = peer.latestSnap.rootPos.y - ent->position.y;
			const float dz = peer.latestSnap.rootPos.z - ent->position.z;
			const float distSq = dx * dx + dy * dy + dz * dz;
			const float maxRange = (damageAmount == 0u) ? 35.0f : 165.0f;
			if(distSq > maxRange * maxRange)
				return;
		}
		if(damageAmount == 0u){
			// Authoritative Paramedic CPR revive reported by a client (restored HP in weaponType).
			if(ent->kind != NetEntityKind::AmbientPed || !ent->destroyed || weaponType == 0u)
				return;
			if(peer.playerId != kInvalidPlayerId && ent->ownerPlayerId != peer.playerId){
				uint16_t newEpoch = ent->leaseEpoch;
				if(ownership_.TransferOwner(entityId, peer.playerId, &newEpoch))
					BroadcastEntityAdopt(entityId, peer.playerId, newEpoch, false);
			}
			ServerRevivePedEntity(entityId, weaponType);
			return;
		}
		if(ent->destroyed)
			return;
		ent->health = (damageAmount >= ent->health) ? 0u : static_cast<uint16_t>(ent->health - damageAmount);
		const NetEntityKind entKind = ent->kind;
		const uint16_t entModelId = ent->modelId;
		const Vec3 entPos = ent->position;
		const uint16_t entHealth = ent->health;
		const bool entDestroyed = (ent->health == 0u) || ent->destroyed;
		if(ent->health == 0u){
			ent->destroyed = true;
			if(waveEnemyIds_.find(entityId) != waveEnemyIds_.end()){
				ReportWaveEnemyEliminated(entityId, nowMs, peer.playerId);
			}else{
				// Match GTA III singleplayer corpse/wreck lifetimes (60 s in Population.cpp & CarCtrl.cpp)
				// so Ambulances have time to revive dead peds and Firetrucks have time to extinguish wrecks.
				// In V3 distributed mode, the owner's native GTA III reaps at 60 s and sends EntityReleaseRequest;
				// keep a 65 s safety backstop for client-owned entities so orphaned dead entities still clean up.
				const uint32_t deadLifetimeMs = (ent->ownerPlayerId == kServerWorldOwnerId) ? 60000u : 65000u;
				pendingDeadDespawns_[entityId] = nowMs + deadLifetimeMs;
			}
			// Auto-credit Co-op Rampage & Vigilante side-activities on ambient ped/vehicle kills.
			if((cfg_.manifest.mode == GameModeId::FreeRoamCoop ||
			    (cfg_.manifest.mode == GameModeId::StoryCoop &&
			     storyCoop_.MissionState().phase == CoopMissionPhase::FreeRoamBetweenMissions)) &&
			   coopActivity_.State().active){
				uint32_t actCash = 0u;
				bool actChanged = false;
				if(coopActivity_.State().kind == CoopActivityKind::Rampage &&
				   (entKind == NetEntityKind::AmbientPed || entKind == NetEntityKind::Vehicle)){
					actChanged = coopActivity_.RecordProgressEvent(CoopActivityKind::Rampage, entPos, nowMs, actCash);
				}else if(coopActivity_.State().kind == CoopActivityKind::Vigilante){
					actChanged = coopActivity_.RecordProgressEvent(CoopActivityKind::Vigilante, entPos, nowMs, actCash);
				}
				if(actChanged){
					if(actCash > 0u){
						for(auto &kv : peers_){
							if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
								kv.second->score += static_cast<int32_t>(actCash);
						}
						BroadcastScoreboard();
					}
					BroadcastCoopActivityState();
				}
			}
		}
		if(cfg_.manifest.wanted != WantedPolicy::Disabled && peer.playerId != kInvalidPlayerId){
			if(entKind == NetEntityKind::AmbientPed){
				if(IsPolicePedModelId(entModelId))
					ServerRecordCrime(peer.playerId, entDestroyed ? CrimeKind::PoliceKilled : CrimeKind::PoliceAssaulted, nowMs);
				else if(entDestroyed)
					ServerRecordCrime(peer.playerId, CrimeKind::CivilianKilled, nowMs);
			}else if(entKind == NetEntityKind::Vehicle){
				if(entDestroyed)
					ServerRecordCrime(peer.playerId, CrimeKind::VehicleDestroyed, nowMs);
				else if(IsPoliceVehicleModelId(entModelId))
					ServerRecordCrime(peer.playerId, CrimeKind::PoliceAssaulted, nowMs);
			}
		}
		WorldEntityDamageEvent ev{};
		ev.entityId = entityId;
		ev.remainingHealth = entHealth;
		ev.attackerPlayerId = peer.playerId;
		ev.weaponType = weaponType;
		ev.destroyed = entDestroyed;
		if(serverEntityDamageQueue_.size() < 256u)
			serverEntityDamageQueue_.push_back(ev);

		ByteWriter dw(12);
		dw.WriteU8(static_cast<uint8_t>(PacketType::WorldEntityDamage));
		dw.WriteU16(ev.entityId);
		dw.WriteU16(ev.remainingHealth);
		dw.WriteU8(ev.attackerPlayerId);
		dw.WriteU8(ev.weaponType);
		dw.WriteU8(ev.destroyed ? 1u : 0u);
		BroadcastEncrypted(Channel::Events, dw.Buffer());
		break;
	}
	case PacketType::EntityInteractionEvent: {
		EntityInteractionNotification ev{};
		uint8_t kindRaw = 0;
		if(!r.ReadU16(ev.entityId) || !r.ReadU8(kindRaw) ||
		   !r.ReadF32(ev.sourcePos.x) || !r.ReadF32(ev.sourcePos.y) || !r.ReadF32(ev.sourcePos.z) ||
		   !r.ReadF32(ev.impulseDir.x) || !r.ReadF32(ev.impulseDir.y) || !r.ReadF32(ev.impulseDir.z) ||
		   !r.ReadF32(ev.intensity))
			return;
		if(kindRaw > static_cast<uint8_t>(EntityInteractionKind::VehicleRam))
			return;
		if(!std::isfinite(ev.sourcePos.x) || !std::isfinite(ev.sourcePos.y) || !std::isfinite(ev.sourcePos.z) ||
		   !std::isfinite(ev.impulseDir.x) || !std::isfinite(ev.impulseDir.y) || !std::isfinite(ev.impulseDir.z) ||
		   !std::isfinite(ev.intensity))
			return;
		const ManagedNetEntity *ent = ownership_.Find(ev.entityId);
		if(!ent || ent->destroyed)
			return;

		ev.instigatorPlayerId = peer.playerId;
		ev.kind = static_cast<EntityInteractionKind>(kindRaw);
		ev.sourcePos.x = ClampF(ev.sourcePos.x, -3000.0f, 3000.0f);
		ev.sourcePos.y = ClampF(ev.sourcePos.y, -3000.0f, 3000.0f);
		ev.sourcePos.z = ClampF(ev.sourcePos.z, -200.0f, 800.0f);
		ev.impulseDir = NormalizeDir(ev.impulseDir);
		ev.intensity = ClampF(ev.intensity, 0.0f, 50.0f);

		// Temporarily promote reacted entities into a 6-second high-rate simulation window.
		tempPromotedUntilMs_[ev.entityId] = nowMs + 6000u;

		if(serverEntityInteractionQueue_.size() < 128u)
			serverEntityInteractionQueue_.push_back(ev);

		// Forward to the authoritative player owner if not server-world-owned.
		if(ent->ownerPlayerId != kServerWorldOwnerId && ent->ownerPlayerId != peer.playerId){
			auto phIt = playerToPeer_.find(ent->ownerPlayerId);
			if(phIt != playerToPeer_.end()){
				auto dstIt = peers_.find(phIt->second);
				if(dstIt != peers_.end() && dstIt->second &&
				   dstIt->second->authState == PeerAuthState::Authenticated){
					ByteWriter iw(40);
					iw.WriteU8(static_cast<uint8_t>(PacketType::EntityInteractionEvent));
					iw.WriteU16(ev.entityId);
					iw.WriteU8(ev.instigatorPlayerId);
					iw.WriteU8(static_cast<uint8_t>(ev.kind));
					iw.WriteF32(ev.sourcePos.x);
					iw.WriteF32(ev.sourcePos.y);
					iw.WriteF32(ev.sourcePos.z);
					iw.WriteF32(ev.impulseDir.x);
					iw.WriteF32(ev.impulseDir.y);
					iw.WriteF32(ev.impulseDir.z);
					iw.WriteF32(ev.intensity);
					SendEncrypted(*dstIt->second, Channel::Events, iw.Buffer());
				}
			}
		}
		break;
	}
	case PacketType::WorldEffectEvent: {
		WorldEffectNotification ev{};
		if(!ev.Decode(r))
			return;
		ev.instigatorPlayerId = peer.playerId;
		ev.direction = NormalizeDir(ev.direction);
		if(serverWorldEffectQueue_.size() < 128u)
			serverWorldEffectQueue_.push_back(ev);

		// Auto-credit Co-op Firefighter when a firetruck water cannon sprays near the active fire spot.
		if(ev.kind == WorldEffectKind::WaterCannon &&
		   cfg_.manifest.mode == GameModeId::FreeRoamCoop &&
		   coopActivity_.State().active &&
		   coopActivity_.State().kind == CoopActivityKind::Firefighter){
			const Vec3 sprayHit{
				ev.position.x + ev.direction.x * 10.0f,
				ev.position.y + ev.direction.y * 10.0f,
				ev.position.z + ev.direction.z * 10.0f
			};
			uint32_t actCash = 0u;
			if(coopActivity_.RecordProgressEvent(CoopActivityKind::Firefighter, sprayHit, nowMs, actCash) ||
			   coopActivity_.RecordProgressEvent(CoopActivityKind::Firefighter, ev.position, nowMs, actCash)){
				if(actCash > 0u){
					for(auto &kv : peers_){
						if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
							kv.second->score += static_cast<int32_t>(actCash);
					}
					BroadcastScoreboard();
				}
				BroadcastCoopActivityState();
			}
		}

		ByteWriter out(48);
		out.WriteU8(static_cast<uint8_t>(PacketType::WorldEffectEvent));
		ev.Encode(out);

		const float relayRadiusSq = (ev.kind == WorldEffectKind::PedSpeech)
			? (65.0f * 65.0f)
			: (260.0f * 260.0f);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			PeerSession &dst = *kv.second;
			if(dst.playerId == peer.playerId)
				continue;
			if(dst.hasSnapshot){
				const float dx = dst.latestSnap.rootPos.x - ev.position.x;
				const float dy = dst.latestSnap.rootPos.y - ev.position.y;
				if(dx * dx + dy * dy > relayRadiusSq)
					continue;
			}
			SendEncrypted(dst, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::ProjectileEvent: {
		NetProjectileEvent pev{};
		if(!pev.Decode(r))
			return;
		HandleProjectileEvent(peer, pev, nowMs);
		break;
	}
	case PacketType::PoliceHeliDamage: {
		uint16_t heliId = 0, dmgAmt = 0;
		uint8_t wType = 0;
		if(!r.ReadU16(heliId) || !r.ReadU16(dmgAmt) || !r.ReadU8(wType) || dmgAmt == 0u)
			return;
		bool matchedHeli = false;
		uint8_t heliOwnerPlayerId = kInvalidPlayerId;
		for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
			if(policeHeliStates_[slot].IsActive() && policeHeliStates_[slot].heliId == heliId){
				matchedHeli = true;
				heliOwnerPlayerId = policeHeliStates_[slot].targetPlayerId;
				break;
			}
		}
		if(matchedHeli){
			const uint16_t clampedDmg = std::min<uint16_t>(dmgAmt, 500u);
			if(serverPoliceHeliDamageQueue_.size() < 64u)
				serverPoliceHeliDamageQueue_.push_back({ peer.playerId, heliId, clampedDmg, wType });
			// Relay remote damage back to the client owning CHeli::pHelis[slot] so teammates can shoot down each other's choppers!
			if(heliOwnerPlayerId != kInvalidPlayerId && heliOwnerPlayerId != peer.playerId){
				auto phIt = playerToPeer_.find(heliOwnerPlayerId);
				if(phIt != playerToPeer_.end()){
					auto dstIt = peers_.find(phIt->second);
					if(dstIt != peers_.end() && dstIt->second &&
					   dstIt->second->authState == PeerAuthState::Authenticated){
						ByteWriter out(10);
						out.WriteU8(static_cast<uint8_t>(PacketType::PoliceHeliDamage));
						out.WriteU8(peer.playerId);
						out.WriteU16(heliId);
						out.WriteU16(clampedDmg);
						out.WriteU8(wType);
						SendEncrypted(*dstIt->second, Channel::Events, out.Buffer());
					}
				}
			}
			if(cfg_.manifest.wanted != WantedPolicy::Disabled)
				ServerRecordCrime(peer.playerId, CrimeKind::PoliceAssaulted, nowMs);
		}
		break;
	}
	case PacketType::WantedLevelUpdate: {
		uint8_t stars = 0;
		if(!r.ReadU8(stars))
			return;
		const uint8_t capStars = std::clamp<uint8_t>(cfg_.manifest.maxWantedStars, 1u, 6u);
		stars = std::min<uint8_t>(capStars, stars);
		if(cfg_.manifest.wanted == WantedPolicy::Disabled){
			ByteWriter ww(8);
			ww.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
			ww.WriteU8(peer.playerId);
			ww.WriteU8(0u);
			ww.WriteU8(0u);
			SendEncrypted(peer, Channel::Control, ww.Buffer());
		}else if(cfg_.manifest.wanted == WantedPolicy::PerPlayer){
			peer.wantedStars = stars;
			wantedCrimeTracker_.ForceStars(peer.playerId, stars, nowMs);
			ByteWriter ww(8);
			ww.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
			ww.WriteU8(peer.playerId);
			ww.WriteU8(peer.wantedStars);
			ww.WriteU8(0u);
			SendEncrypted(peer, Channel::Control, ww.Buffer());
		}else if(cfg_.manifest.wanted == WantedPolicy::SharedCoop){
			sharedWantedStars_ = stars;
			for(auto &kv : peers_){
				if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
					kv.second->wantedStars = sharedWantedStars_;
					wantedCrimeTracker_.ForceStars(kv.second->playerId, sharedWantedStars_, nowMs);
				}
			}
			ByteWriter ww(8);
			ww.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
			ww.WriteU8(peer.playerId);
			ww.WriteU8(sharedWantedStars_);
			ww.WriteU8(1u);
			BroadcastEncrypted(Channel::Control, ww.Buffer());
		}
		break;
	}
	case PacketType::Ping3dEvent: {
		constexpr uint32_t kPingCooldownMs = 750u;
		if(peer.hasSentPing && nowMs >= peer.lastPingMs && (nowMs - peer.lastPingMs) < kPingCooldownMs)
			return;
		uint8_t pingKind = 0;
		Vec3 pos{};
		if(!r.ReadU8(pingKind) || !r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z))
			return;
		if(!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z))
			return;
		pos.x = ClampF(pos.x, -3000.0f, 3000.0f);
		pos.y = ClampF(pos.y, -3000.0f, 3000.0f);
		pos.z = ClampF(pos.z, -200.0f, 800.0f);
		peer.lastPingMs = nowMs;
		peer.hasSentPing = true;

		ByteWriter out(32);
		out.WriteU8(static_cast<uint8_t>(PacketType::Ping3dEvent));
		out.WriteU8(peer.playerId);
		out.WriteU8(peer.teamId);
		out.WriteU8(pingKind);
		out.WriteF32(pos.x);
		out.WriteF32(pos.y);
		out.WriteF32(pos.z);
		out.WriteU32(nowMs);

		const bool teamOnly = IsTeamGameMode(cfg_.manifest.mode);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			PeerSession &dst = *kv.second;
			if(teamOnly && dst.teamId != peer.teamId)
				continue;
			if(!teamOnly && dst.hasSnapshot && peer.hasSnapshot){
				const float dx = dst.latestSnap.rootPos.x - peer.latestSnap.rootPos.x;
				const float dy = dst.latestSnap.rootPos.y - peer.latestSnap.rootPos.y;
				if(dx * dx + dy * dy > 300.0f * 300.0f)
					continue;
			}
			SendEncrypted(dst, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::VoiceFrame: {
		if(nowMs >= peer.voiceWindowStartMs + 1000u){
			peer.voiceWindowStartMs = nowMs;
			peer.voicePacketsThisSec = 0;
		}
		if(peer.voicePacketsThisSec >= 65u)
			return;
		VoiceWirePacket vp{};
		if(!vp.Decode(r))
			return;
		if(vp.mode == VoiceChannelMode::Off)
			return;
		peer.voicePacketsThisSec += 1u;
		vp.speakerPlayerId = peer.playerId; // Authoritative speaker identity

		ByteWriter out(256);
		out.WriteU8(static_cast<uint8_t>(PacketType::VoiceFrame));
		vp.Encode(out);

		const bool teamRadioAllowed =
			IsTeamGameMode(cfg_.manifest.mode) || IsCooperativeMode(cfg_.manifest.mode);
		if(vp.mode == VoiceChannelMode::TeamRadio && teamRadioAllowed){
			for(auto &kv : peers_){
				if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
					continue;
				if(kv.second->playerId == peer.playerId) continue;
				if(IsCooperativeMode(cfg_.manifest.mode) || kv.second->teamId == peer.teamId)
					SendEncrypted(*kv.second, Channel::AmbientVoice, out.Buffer());
			}
		}else{
			// Proximity3D spatial interest routing (38 m radius).
			if(!peer.hasSnapshot) return;
			std::vector<uint32_t> nearby;
			playerGrid_.QueryRadius(peer.latestSnap.rootPos, kVoiceProximityMaxMeters, nearby);
			for(uint32_t pid32 : nearby){
				const uint8_t pid = static_cast<uint8_t>(pid32);
				if(pid == peer.playerId) continue;
				auto phIt = playerToPeer_.find(pid);
				if(phIt == playerToPeer_.end()) continue;
				auto dstIt = peers_.find(phIt->second);
				if(dstIt != peers_.end() && dstIt->second &&
				   dstIt->second->authState == PeerAuthState::Authenticated){
					SendEncrypted(*dstIt->second, Channel::AmbientVoice, out.Buffer());
				}
			}
		}
		break;
	}
	case PacketType::EntityTempClaim: {
		uint32_t tempId = 0;
		uint8_t kindRaw = 0, pedType = 0, c1 = 0xFFu, c2 = 0xFFu;
		uint16_t modelId = 0;
		int8_t e0 = -2, e1 = -2;
		Vec3 pos{};
		if(!r.ReadU32(tempId) || !r.ReadU8(kindRaw) || !r.ReadU16(modelId) || !r.ReadU8(pedType) ||
		   !r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z) ||
		   !r.ReadU8(c1) || !r.ReadU8(c2) || !r.ReadI8(e0) || !r.ReadI8(e1))
			return;
		if(kindRaw > static_cast<uint8_t>(NetEntityKind::ThrownWeapon))
			return;
		if(!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
		   std::fabs(pos.x) > 3500.0f || std::fabs(pos.y) > 3500.0f || pos.z < -200.0f || pos.z > 1000.0f)
			return;
		// Cap global distributed entities so malicious clients cannot flood EntityTempClaim.
		if(ownership_.ActiveCount() >= 192u)
			return;
		uint8_t missionFlag = 0u;
		if(r.Remaining() >= 1u)
			r.ReadU8(missionFlag);
		const bool allowMission = (missionFlag != 0u &&
		                           cfg_.manifest.mode == GameModeId::StoryCoop &&
		                           peer.playerId == storyCoop_.ScriptLeadPlayerId());
		const OwnershipTier initTier = allowMission
			? OwnershipTier::MissionAuthoritative
			: OwnershipTier::CruiseOwned;
		const uint16_t assignedId = ownership_.SpawnEntity(
			static_cast<NetEntityKind>(kindRaw), modelId, peer.playerId, pos, initTier);
		ownership_.SetEntityVisualAppearance(assignedId, c1, c2, e0, e1);
		if(ManagedNetEntity *ent = ownership_.FindMutable(assignedId)){
			ent->pedType = pedType;
			ent->isSessionVehicle = false;
			ByteWriter assign(12);
			assign.WriteU8(static_cast<uint8_t>(PacketType::EntityAssignNetId));
			assign.WriteU32(tempId);
			assign.WriteU16(assignedId);
			assign.WriteU16(ent->leaseEpoch);
			SendEncrypted(peer, Channel::Control, assign.Buffer());
			peer.knownEntities.insert(assignedId);

			for(auto &kv : peers_){
				if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
					continue;
				if(kv.second->playerId == peer.playerId)
					continue;
				SendEntitySpawnToPeer(*kv.second, *ent);
			}
		}
		break;
	}
	case PacketType::EntityReleaseRequest: {
		uint16_t entityId = kInvalidEntityId;
		if(!r.ReadU16(entityId))
			return;
		const ManagedNetEntity *ent = ownership_.Find(entityId);
		if(ent == nullptr || ent->ownerPlayerId != peer.playerId)
			return;
		HandleAmbientReleaseOrAdopt(entityId, peer.playerId, /*ownerDisconnected=*/false, nowMs);
		break;
	}
	case PacketType::VehicleSettled: {
		uint16_t vehicleId = kInvalidEntityId;
		if(!r.ReadU16(vehicleId))
			return;
		const ManagedNetEntity *ent = ownership_.Find(vehicleId);
		if(ent == nullptr || ent->kind != NetEntityKind::Vehicle)
			return;
		if(ent->custodianPlayerId != peer.playerId)
			return;
		ownership_.ClearVehicleCustodian(vehicleId);
		BroadcastVehicleCustody(vehicleId, kInvalidPlayerId, ent->leaseEpoch);
		break;
	}
	case PacketType::CopHandover: {
		uint16_t copEntityId = kInvalidEntityId;
		uint16_t cruiserEntityId = kInvalidEntityId;
		uint8_t targetPlayerId = kInvalidPlayerId;
		if(!r.ReadU16(copEntityId) || !r.ReadU16(cruiserEntityId) || !r.ReadU8(targetPlayerId))
			return;
		if(playerToPeer_.find(targetPlayerId) == playerToPeer_.end())
			return;
		if(const ManagedNetEntity *copEnt = ownership_.Find(copEntityId);
		   copEnt != nullptr && copEnt->ownerPlayerId == peer.playerId){
			uint16_t newEpoch = 1;
			if(ownership_.TransferOwner(copEntityId, targetPlayerId, &newEpoch))
				BroadcastEntityAdopt(copEntityId, targetPlayerId, newEpoch, true);
		}
		if(cruiserEntityId != kInvalidEntityId){
			if(const ManagedNetEntity *carEnt = ownership_.Find(cruiserEntityId);
			   carEnt != nullptr && carEnt->ownerPlayerId == peer.playerId &&
			   carEnt->seatOccupants[0] == kInvalidPlayerId){
				uint16_t newEpoch = 1;
				if(ownership_.TransferOwner(cruiserEntityId, targetPlayerId, &newEpoch))
					BroadcastEntityAdopt(cruiserEntityId, targetPlayerId, newEpoch, true);
			}
		}
		break;
	}
	case PacketType::PedSpeechEvent: {
		uint16_t entityId = kInvalidEntityId;
		uint16_t soundId = 0;
		if(!r.ReadU16(entityId) || !r.ReadU16(soundId))
			return;
		if(entityId != kInvalidEntityId){
			const ManagedNetEntity *ent = ownership_.Find(entityId);
			if(ent == nullptr || ent->ownerPlayerId != peer.playerId)
				return;
		}
		ByteWriter out(12);
		out.WriteU8(static_cast<uint8_t>(PacketType::PedSpeechEvent));
		out.WriteU8(peer.playerId);
		out.WriteU16(entityId);
		out.WriteU16(soundId);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == peer.playerId)
				continue;
			SendEncrypted(*kv.second, Channel::AmbientVoice, out.Buffer());
		}
		break;
	}
	case PacketType::ResprayEvent: {
		uint16_t vehicleId = kInvalidEntityId;
		uint8_t c1 = 0xFFu, c2 = 0xFFu;
		if(!r.ReadU16(vehicleId) || !r.ReadU8(c1) || !r.ReadU8(c2))
			return;
		ManagedNetEntity *vent = ownership_.FindMutable(vehicleId);
		if(!vent || vent->kind != NetEntityKind::Vehicle)
			return;
		bool authorized = (vent->ownerPlayerId == peer.playerId ||
		                   vent->custodianPlayerId == peer.playerId);
		for(uint8_t occ : vent->seatOccupants){
			if(occ == peer.playerId) authorized = true;
		}
		if(!authorized && peer.hasSnapshot){
			const float dx = peer.latestSnap.rootPos.x - vent->position.x;
			const float dy = peer.latestSnap.rootPos.y - vent->position.y;
			const float dz = peer.latestSnap.rootPos.z - vent->position.z;
			if(dx * dx + dy * dy + dz * dz <= 18.0f * 18.0f)
				authorized = true;
		}
		if(!authorized)
			return;
		vent->colour1 = c1;
		vent->colour2 = c2;
		vent->health = 1000u;
		vent->damagePanels = 0u;
		vent->damageDoors = 0u;
		ByteWriter out(12);
		out.WriteU8(static_cast<uint8_t>(PacketType::ResprayEvent));
		out.WriteU8(peer.playerId);
		out.WriteU16(vehicleId);
		out.WriteU8(c1);
		out.WriteU8(c2);
		BroadcastEncrypted(Channel::Events, out.Buffer());
		break;
	}
	case PacketType::PickupTakenEvent: {
		uint8_t kindRaw = 0;
		uint8_t pickupId = 0xFFu;
		uint16_t modelIndex = 0u;
		uint16_t quantity = 0u;
		Vec3 pos{};
		if(!r.ReadU8(kindRaw) || !r.ReadU8(pickupId) ||
		   !r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z))
			return;
		if(r.Remaining() >= 4){
			(void)r.ReadU16(modelIndex);
			(void)r.ReadU16(quantity);
		}
		// Authoritative arena pickup deduplication & 15 s server respawn cooldown (slots 0..7).
		if(pickupId < 8u && IsPvpCombatMode(cfg_.manifest.mode)){
			if(arenaPickupRespawnAtMs_[pickupId] != 0u && nowMs < arenaPickupRespawnAtMs_[pickupId])
				return;
			arenaPickupRespawnAtMs_[pickupId] = nowMs + ArenaPickupManager::kDefaultRespawnMs;
		}
		if(kindRaw == static_cast<uint8_t>(SharedPickupKind::Health) ||
		   kindRaw == static_cast<uint8_t>(SharedPickupKind::Armour)){
			peer.lastPickupHealUntilMs = nowMs + 3000u;
		}
		if(kindRaw == static_cast<uint8_t>(SharedPickupKind::HiddenPackage) &&
		   cfg_.manifest.mode == GameModeId::FreeRoamCoop){
			// Co-op Hidden Package discovery awards $1,000 squad score!
			for(auto &kv : peers_){
				if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
					kv.second->score += 1000;
			}
			BroadcastScoreboard();
		}
		ByteWriter out(28);
		out.WriteU8(static_cast<uint8_t>(PacketType::PickupTakenEvent));
		out.WriteU8(peer.playerId);
		out.WriteU8(kindRaw);
		out.WriteU8(pickupId);
		out.WriteF32(pos.x);
		out.WriteF32(pos.y);
		out.WriteF32(pos.z);
		out.WriteU16(modelIndex);
		out.WriteU16(quantity);
		BroadcastEncrypted(Channel::Events, out.Buffer());
		break;
	}
	case PacketType::PlayerHealthSync: {
		uint8_t hp = 100, arm = 0, flags = 0;
		uint16_t deathAnim = 0xFFFFu;
		if(!r.ReadU8(hp) || !r.ReadU8(arm) || !r.ReadU8(flags) || !r.ReadU16(deathAnim))
			return;
		hp = std::min<uint8_t>(hp, 100u);
		arm = std::min<uint8_t>(arm, 100u);
		const bool wasAlive = peer.alive;
		const bool aliveNow = (flags & 1u) != 0u;
		// Prevent stale client PlayerHealthSync or client-side self-heal tampering in PvP modes:
		// initial spawn / respawn sync is accepted once, and mid-life PvP heals require a recent
		// server-verified Health/Armour PickupTakenEvent outside the 1.5 s post-damage window.
		const bool recentPvpHit = IsPvpCombatMode(cfg_.manifest.mode) &&
			peer.lastPvpDamageMs != 0u && nowMs < peer.lastPvpDamageMs + 1500u;
		const bool isInitialOrRespawn =
			(!peer.hasReceivedInitialHealthSync && peer.lastPvpDamageMs == 0u) ||
			(!wasAlive && aliveNow);
		const bool hasRecentPickupHeal = (peer.lastPickupHealUntilMs != 0u && nowMs <= peer.lastPickupHealUntilMs);
		if(isInitialOrRespawn){
			peer.health = hp;
			peer.armour = arm;
			peer.hasReceivedInitialHealthSync = true;
			if(!wasAlive && aliveNow)
				peer.lastPvpDamageMs = 0u;
		}else if(IsPvpCombatMode(cfg_.manifest.mode) && aliveNow && (recentPvpHit || !hasRecentPickupHeal)){
			peer.health = std::min(peer.health, hp);
			peer.armour = std::min(peer.armour, arm);
		}else{
			peer.health = hp;
			peer.armour = arm;
		}
		peer.alive = aliveNow;
		hp = peer.health;
		arm = peer.armour;
		// Grant authoritative 7 s spawn protection when respawning from a non-PvP death in PvP/Wave modes.
		if(!wasAlive && peer.alive &&
		   ((IsPvpCombatMode(cfg_.manifest.mode) && cfg_.manifest.mode != GameModeId::GtaRace) ||
		    cfg_.manifest.mode == GameModeId::WaveSurvival)){
			peer.spawnProtectedUntilMs = nowMs + 7000u;
			BroadcastPlayerShieldState(peer, nowMs);
		}
		if(cfg_.manifest.mode == GameModeId::WaveSurvival && wasAlive && !peer.alive){
			if(waveController_.RecordPlayerDeath(nowMs)){
				if(waveController_.State().teamWiped)
					DespawnAllActiveWaveEnemies();
				BroadcastWaveState();
			}
		}
		if(wasAlive && !peer.alive && matchState_.phase == MatchPhase::Active){
			// Non-PvP death (fall, drowning, vehicle explosion, NPC/cop kill): record death
			// on scoreboard if not already credited by a server-authoritative PvP hit.
			if(IsPvpCombatMode(cfg_.manifest.mode) && !recentPvpHit){
				peer.deaths += 1;
				BroadcastScoreboard();
			}
			// Drop carried Stash cash / CTF flag / Rat bullion or trigger Cops 'n' Crooks
			// Boss/Captain rules on ANY death across all objective modes.
			if(IsObjectiveGameMode(cfg_.manifest.mode)){
				std::vector<ObjectiveScoreAward> objAwards;
				if(objectiveController_.OnPlayerKilled(peer.playerId, kInvalidPlayerId, peer.latestSnap.rootPos, nowMs, objAwards)){
					if(!objAwards.empty()){
						for(const auto &a : objAwards){
							auto phIt = playerToPeer_.find(a.playerId);
							if(phIt != playerToPeer_.end()){
								auto pIt = peers_.find(phIt->second);
								if(pIt != peers_.end() && pIt->second)
									pIt->second->score += a.points;
							}
						}
						BroadcastScoreboard();
					}
					BroadcastObjectiveState();
				}
			}
		}
		const uint8_t shieldSec = (peer.spawnProtectedUntilMs > nowMs)
			? static_cast<uint8_t>(std::min<uint32_t>(255u, (peer.spawnProtectedUntilMs - nowMs + 999u) / 1000u))
			: 0u;
		const uint8_t outFlags = static_cast<uint8_t>((flags & 0x03u) | (shieldSec > 0u ? 4u : 0u));
		ByteWriter out(12);
		out.WriteU8(static_cast<uint8_t>(PacketType::PlayerHealthSync));
		out.WriteU8(peer.playerId);
		out.WriteU8(hp);
		out.WriteU8(arm);
		out.WriteU8(outFlags);
		out.WriteU16(deathAnim);
		out.WriteU8(shieldSec);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == peer.playerId)
				continue;
			SendEncrypted(*kv.second, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::PlayerAvatarSync: {
		uint16_t avatarId = 0u;
		if(!r.ReadU16(avatarId))
			return;
		peer.avatarId = avatarId;
		ByteWriter out(8);
		out.WriteU8(static_cast<uint8_t>(PacketType::PlayerAvatarSync));
		out.WriteU8(peer.playerId);
		out.WriteU16(avatarId);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			SendEncrypted(*kv.second, Channel::Control, out.Buffer());
		}
		break;
	}
	case PacketType::PoliceHeliUpdate: {
		NetPoliceHeliState hs{};
		if(!hs.Decode(r))
			return;
		if(hs.heliSlot >= kMaxPoliceHeliSlots)
			return;
		auto finiteCoord = [](const Vec3 &v) {
			return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
		};
		if(!finiteCoord(hs.position) || !finiteCoord(hs.velocity) ||
		   std::fabs(hs.position.x) > 3500.0f || std::fabs(hs.position.y) > 3500.0f ||
		   hs.position.z < -200.0f || hs.position.z > 1200.0f)
			return;
		const uint8_t curOwner = policeHeliOwnerPlayerId_[hs.heliSlot];
		if(policeHeliStates_[hs.heliSlot].IsActive() &&
		   curOwner != kInvalidPlayerId && curOwner != peer.playerId &&
		   nowMs < policeHeliLastUpdateMs_[hs.heliSlot] + 5000u)
			return;
		policeHeliStates_[hs.heliSlot] = hs;
		policeHeliOwnerPlayerId_[hs.heliSlot] = hs.IsActive() ? peer.playerId : kInvalidPlayerId;
		policeHeliLastUpdateMs_[hs.heliSlot] = nowMs;
		ByteWriter out(64);
		out.WriteU8(static_cast<uint8_t>(PacketType::PoliceHeliUpdate));
		hs.Encode(out);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == peer.playerId)
				continue;
			SendEncrypted(*kv.second, ch, out.Buffer());
		}
		break;
	}
	case PacketType::VehicleRadioSync: {
		uint16_t vehicleId = kInvalidEntityId;
		uint8_t station = 0xFFu;
		uint32_t trackPosMs = 0u, customHash = 0u;
		if(!r.ReadU16(vehicleId) || !r.ReadU8(station))
			return;
		if(r.Remaining() >= 8){
			(void)r.ReadU32(trackPosMs);
			(void)r.ReadU32(customHash);
		}
		ManagedNetEntity *ent = ownership_.FindMutable(vehicleId);
		if(!ent || ent->kind != NetEntityKind::Vehicle)
			return;
		if(ent->seatOccupants[0] != peer.playerId && ent->ownerPlayerId != peer.playerId)
			return;
		ent->radioStation = station;
		ent->radioTrackPosMs = trackPosMs;
		ent->radioSyncedServerMs = nowMs;
		ent->radioCustomTrackHash = customHash;
		ByteWriter out(20);
		out.WriteU8(static_cast<uint8_t>(PacketType::VehicleRadioSync));
		out.WriteU8(peer.playerId);
		out.WriteU16(vehicleId);
		out.WriteU8(station);
		out.WriteU32(trackPosMs);
		out.WriteU32(nowMs);
		out.WriteU32(customHash);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == peer.playerId)
				continue;
			SendEncrypted(*kv.second, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::VehicleBombSync: {
		uint16_t vehicleId = kInvalidEntityId;
		uint8_t bombType = 0u, flags = 0u;
		if(!r.ReadU16(vehicleId) || !r.ReadU8(bombType) || !r.ReadU8(flags))
			return;
		ManagedNetEntity *ent = ownership_.FindMutable(vehicleId);
		if(!ent || ent->kind != NetEntityKind::Vehicle)
			return;
		bool authorized = (ent->ownerPlayerId == peer.playerId ||
		                   ent->custodianPlayerId == peer.playerId);
		for(uint8_t occ : ent->seatOccupants){
			if(occ == peer.playerId) authorized = true;
		}
		if(!authorized && peer.hasSnapshot){
			const float dx = peer.latestSnap.rootPos.x - ent->position.x;
			const float dy = peer.latestSnap.rootPos.y - ent->position.y;
			const float dz = peer.latestSnap.rootPos.z - ent->position.z;
			if(dx * dx + dy * dy + dz * dz <= 18.0f * 18.0f)
				authorized = true;
		}
		if(!authorized)
			return;
		const bool detonating = (flags & 1u) != 0u;
		ent->bombType = detonating ? 0u : bombType;
		ByteWriter out(8);
		out.WriteU8(static_cast<uint8_t>(PacketType::VehicleBombSync));
		out.WriteU8(peer.playerId);
		out.WriteU16(vehicleId);
		out.WriteU8(bombType);
		out.WriteU8(flags);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == peer.playerId)
				continue;
			SendEncrypted(*kv.second, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::GarageDoorSync: {
		uint8_t garageIndex = 0u, garageState = 0u, doorPosQ = 0u;
		if(!r.ReadU8(garageIndex) || !r.ReadU8(garageState) || !r.ReadU8(doorPosQ))
			return;
		if(garageIndex >= 32u)
			return;
		if(cfg_.manifest.mode == GameModeId::StoryCoop &&
		   peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		if(peer.lastGarageSyncMs != 0u && nowMs < peer.lastGarageSyncMs + 120u)
			return;
		peer.lastGarageSyncMs = nowMs;
		ByteWriter out(8);
		out.WriteU8(static_cast<uint8_t>(PacketType::GarageDoorSync));
		out.WriteU8(peer.playerId);
		out.WriteU8(garageIndex);
		out.WriteU8(garageState);
		out.WriteU8(doorPosQ);
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == peer.playerId)
				continue;
			SendEncrypted(*kv.second, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::CoopActivityAction: {
		uint8_t action = 0u, kindRaw = 0u;
		Vec3 pos{};
		if(!r.ReadU8(action) || !r.ReadU8(kindRaw) ||
		   !r.ReadF32(pos.x) || !r.ReadF32(pos.y) || !r.ReadF32(pos.z))
			return;
		const bool actAllowed =
			(cfg_.manifest.mode == GameModeId::FreeRoamCoop) ||
			(cfg_.manifest.mode == GameModeId::StoryCoop &&
			 storyCoop_.MissionState().phase == CoopMissionPhase::FreeRoamBetweenMissions);
		if(!actAllowed)
			return;
		if(kindRaw > static_cast<uint8_t>(CoopActivityKind::Taxi))
			return;
		const CoopActivityKind kind = static_cast<CoopActivityKind>(kindRaw);
		bool changed = false;
		uint32_t cashAwarded = 0u;
		if(action == 0u){
			changed = coopActivity_.Stop();
		}else if(action == 1u){
			const Vec3 anchor = peer.hasSnapshot ? peer.latestSnap.rootPos : pos;
			changed = coopActivity_.Start(kind, peer.playerId, anchor, nowMs);
		}else if(action == 2u){
			changed = coopActivity_.RecordProgressEvent(kind, pos, nowMs, cashAwarded);
		}
		if(changed){
			if(cashAwarded > 0u){
				for(auto &kv : peers_){
					if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
						kv.second->score += static_cast<int32_t>(cashAwarded);
				}
				BroadcastScoreboard();
			}
			BroadcastCoopActivityState();
		}
		break;
	}
	case PacketType::TeamSelectRequest: {
		uint8_t desired = 2u; // 0=Red/Crooks, 1=Blue/Cops, 2=Auto
		if(!r.ReadU8(desired))
			return;
		if(!IsTeamGameMode(cfg_.manifest.mode) || IsCooperativeMode(cfg_.manifest.mode))
			return;
		uint8_t c0 = 0, c1 = 0;
		for(const auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId){
				if((kv.second->teamId % 2u) == 0u) ++c0;
				else ++c1;
			}
		}
		const uint8_t targetTeam = (desired <= 1u) ? desired : ((c0 <= c1) ? 0u : 1u);
		if(targetTeam == (peer.teamId % 2u))
			return;
		// Unrestricted during WaitingForTeams / PostMatch; during Active/Countdown only allow moving to smaller team.
		const bool stagingOrPost =
			(matchState_.phase == MatchPhase::WaitingForTeams || matchState_.phase == MatchPhase::PostMatch);
		const uint8_t targetCount = (targetTeam == 0u) ? c0 : c1;
		const uint8_t otherCount = (targetTeam == 0u) ? c1 : c0;
		if(!stagingOrPost && targetCount > otherCount)
			return;
		peer.teamId = targetTeam;
		if(cfg_.manifest.mode == GameModeId::FenTy5_CaptureTheFlag &&
		   objectiveController_.OnPlayerDisconnected(peer.playerId, peer.latestSnap.rootPos, nowMs))
			BroadcastObjectiveState();
		BroadcastTeamAssignment(peer.playerId, peer.teamId);
		BroadcastScoreboard();
		StepMatchLifecycle(nowMs);
		break;
	}
	case PacketType::MapVoteCast: {
		uint8_t optionIdx = 0xFFu;
		if(!r.ReadU8(optionIdx))
			return;
		if(!mapVoteState_.active || optionIdx >= mapVoteState_.optionCount || optionIdx >= MapVoteState::kMaxOptions)
			return;
		peer.votedMapOption = optionIdx;
		for(uint8_t i = 0; i < MapVoteState::kMaxOptions; ++i)
			mapVoteState_.options[i].votes = 0u;
		for(const auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated &&
			   kv.second->votedMapOption < mapVoteState_.optionCount &&
			   kv.second->votedMapOption < MapVoteState::kMaxOptions){
				if(mapVoteState_.options[kv.second->votedMapOption].votes < 255u)
					mapVoteState_.options[kv.second->votedMapOption].votes += 1u;
			}
		}
		uint8_t bestIdx = 0u, bestVotes = 0u;
		for(uint8_t i = 0; i < mapVoteState_.optionCount && i < MapVoteState::kMaxOptions; ++i){
			if(mapVoteState_.options[i].votes > bestVotes){
				bestVotes = mapVoteState_.options[i].votes;
				bestIdx = i;
			}
		}
		mapVoteState_.winningIndex = bestIdx;
		BroadcastMapVoteState();
		break;
	}
	case PacketType::CoopLeadAssign: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop)
			return;
		CoopLeadAssignEvent req{};
		if(!req.Decode(r)) return;
		const bool authorized = (peer.playerId == storyCoop_.ScriptLeadPlayerId()) ||
		                        (cfg_.manifest.hostTier != HostTier::DedicatedServer && peer.playerId == 0u);
		if(!authorized)
			return;
		TransferScriptLead(req.leadPlayerId);
		break;
	}
	case PacketType::CoopMissionStateSync: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		CoopMissionStateSnapshot snap{};
		if(!snap.Decode(r)) return;
		std::vector<uint8_t> connectedIds;
		for(const auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
				connectedIds.push_back(kv.second->playerId);
		}
		storyCoop_.ApplyMissionStateFromLead(snap, connectedIds, cfg_.manifest.coopSharedLives);
		BroadcastCoopMissionState();
		BroadcastCoopDownedStates();
		break;
	}
	case PacketType::CoopMissionBlipSync: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		CoopMissionBlipBatch batch{};
		if(!batch.Decode(r)) return;
		storyCoop_.SetBlipBatch(batch);
		ByteWriter out(512);
		out.WriteU8(static_cast<uint8_t>(PacketType::CoopMissionBlipSync));
		batch.Encode(out);
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
				SendEncrypted(*kv.second, Channel::Events, out.Buffer());
		}
		break;
	}
	case PacketType::CoopCutsceneSync: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop)
			return;
		CoopCutsceneSyncEvent ev{};
		if(!ev.Decode(r)) return;
		ev.senderPlayerId = peer.playerId;
		const bool isLead = (peer.playerId == storyCoop_.ScriptLeadPlayerId());
		if(ev.action == CoopCutsceneAction::SkipVote){
			const uint8_t totalP = static_cast<uint8_t>(std::max<size_t>(1u, ConnectedPlayerCount()));
			const bool reached = storyCoop_.RecordCutsceneSkipVote(peer.playerId, totalP, isLead);
			ev.skipVoteMask = storyCoop_.CutsceneSkipVoteMask();
			ev.requiredVotes = std::max<uint8_t>(1u, static_cast<uint8_t>((totalP / 2u) + 1u));
			if(reached){
				storyCoop_.ResetCutsceneState(false);
				hasActiveCutsceneStart_ = false;
			}
			ByteWriter out(256);
			out.WriteU8(static_cast<uint8_t>(PacketType::CoopCutsceneSync));
			ev.Encode(out);
			BroadcastEncrypted(Channel::Control, out.Buffer());
			break;
		}
		if(!isLead)
			return;
		if(ev.action == CoopCutsceneAction::Start){
			storyCoop_.ResetCutsceneState(true);
			activeCutsceneStart_ = ev;
			activeCutsceneStartServerMs_ = nowMs;
			hasActiveCutsceneStart_ = true;
		}else if(ev.action == CoopCutsceneAction::EndAndRegroup){
			storyCoop_.ResetCutsceneState(false);
			hasActiveCutsceneStart_ = false;
		}
		ByteWriter out(1024);
		out.WriteU8(static_cast<uint8_t>(PacketType::CoopCutsceneSync));
		ev.Encode(out);
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
				SendEncrypted(*kv.second, Channel::Control, out.Buffer());
		}
		break;
	}
	case PacketType::VehicleNpcPassengers: {
		VehicleNpcPassengersPacket pkt{};
		if(!pkt.Decode(r))
			return;
		ManagedNetEntity *vent = ownership_.FindMutable(pkt.vehicleNetId);
		if(vent == nullptr || vent->kind != NetEntityKind::Vehicle)
			return;
		const bool allowed = (vent->ownerPlayerId == peer.playerId) ||
		                     (cfg_.manifest.mode == GameModeId::StoryCoop && peer.playerId == storyCoop_.ScriptLeadPlayerId());
		if(!allowed)
			return;
		vent->npcPassengerModels = pkt.passengerModels;
		vent->npcPassengerDeadMask = pkt.deadMask;
		vent->npcPassengerMissionMask = pkt.missionMask;
		// If a mission/story NPC now occupies a passenger seat that a non-lead player was sitting in,
		// automatically relocate that player to the next open passenger seat (or vacate cleanly).
		for(uint8_t s = 1u; s <= 3u; ++s){
			const uint8_t bit = static_cast<uint8_t>(1u << (s - 1u));
			if(vent->npcPassengerModels[s - 1u] != 0u && (vent->npcPassengerMissionMask & bit) != 0u){
				const uint8_t occ = vent->seatOccupants[s];
				if(occ != kInvalidPlayerId){
					vent->seatOccupants[s] = kInvalidPlayerId;
					uint8_t newSeat = 7u;
					for(uint8_t alt = 1u; alt <= 3u; ++alt){
						if(vent->seatOccupants[alt] == kInvalidPlayerId && !vent->IsSeatBlockedByNpc(alt)){
							vent->seatOccupants[alt] = occ;
							newSeat = alt;
							break;
						}
					}
					ByteWriter sr(16);
					sr.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
					sr.WriteU16(vent->entityId);
					sr.WriteU8(occ);
					sr.WriteU8(1u);
					sr.WriteU8(newSeat);
					sr.WriteU8(kInvalidPlayerId);
					sr.WriteU16(vent->leaseEpoch);
					BroadcastEncrypted(Channel::Control, sr.Buffer());
				}
			}
		}
		ByteWriter out(20);
		out.WriteU8(static_cast<uint8_t>(PacketType::VehicleNpcPassengers));
		pkt.Encode(out);
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
				SendEncrypted(*kv.second, Channel::Control, out.Buffer());
		}
		break;
	}
	case PacketType::CoopScriptedCameraSync: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		CoopScriptedCameraState cam{};
		if(!cam.Decode(r))
			return;
		ByteWriter out(48);
		out.WriteU8(static_cast<uint8_t>(PacketType::CoopScriptedCameraSync));
		cam.Encode(out);
		const Channel ch = cam.active ? Channel::Snapshots : Channel::Control;
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
				SendEncrypted(*kv.second, ch, out.Buffer());
		}
		break;
	}
	case PacketType::CoopObjectiveTrigger: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop)
			return;
		CoopObjectiveTriggerEvent ev{};
		if(!ev.Decode(r)) return;
		ev.senderPlayerId = peer.playerId;
		if(ev.kind == CoopObjectiveTriggerKind::RequestLeadTransfer){
			const bool authorized = (peer.playerId == storyCoop_.ScriptLeadPlayerId()) ||
			                        (cfg_.manifest.hostTier != HostTier::DedicatedServer && peer.playerId == 0u);
			if(authorized)
				TransferScriptLead(ev.auxByte);
			break;
		}
		if(ev.kind == CoopObjectiveTriggerKind::DownedReported){
			const Vec3 p = peer.hasSnapshot ? peer.latestSnap.rootPos : ev.pos;
			if(storyCoop_.Downed().OnPlayerDowned(peer.playerId, p)){
				storyCoop_.MutableMissionState().sharedLivesRemaining = storyCoop_.Downed().SharedLivesRemaining();
				BroadcastCoopDownedStates();
				BroadcastCoopMissionState();
			}
			break;
		}
		if(ev.kind == CoopObjectiveTriggerKind::BustedReported){
			const Vec3 p = peer.hasSnapshot ? peer.latestSnap.rootPos : ev.pos;
			if(storyCoop_.Downed().OnPlayerBusted(peer.playerId, p)){
				storyCoop_.MutableMissionState().sharedLivesRemaining = storyCoop_.Downed().SharedLivesRemaining();
				BroadcastCoopDownedStates();
				BroadcastCoopMissionState();
			}
			break;
		}
		if(ev.kind == CoopObjectiveTriggerKind::ReviveHoldPulse){
			CoopReviveActionInput ri{};
			ri.helperPlayerId = peer.playerId;
			ri.targetPlayerId = ev.auxByte;
			ri.helperPos = peer.hasSnapshot ? peer.latestSnap.rootPos : ev.pos;
			ri.holdingRevive = true;
			activeReviveInputs_[peer.playerId] = { ri, nowMs + kReviveHoldTtlMs };
			break;
		}
		if(ev.kind == CoopObjectiveTriggerKind::CrewWarpToCoord ||
		   ev.kind == CoopObjectiveTriggerKind::CutsceneVehicleYield){
			if(peer.playerId == storyCoop_.ScriptLeadPlayerId()){
				ByteWriter out(64);
				out.WriteU8(static_cast<uint8_t>(PacketType::CoopObjectiveTrigger));
				ev.Encode(out);
				for(auto &kv : peers_){
					if(kv.second && kv.second->authState == PeerAuthState::Authenticated &&
					   kv.second->playerId != peer.playerId)
						SendEncrypted(*kv.second, Channel::Events, out.Buffer());
				}
			}
			break;
		}
		const uint8_t leadId = storyCoop_.ScriptLeadPlayerId();
		if(leadId != kInvalidPlayerId){
			auto phIt = playerToPeer_.find(leadId);
			if(phIt != playerToPeer_.end()){
				auto dstIt = peers_.find(phIt->second);
				if(dstIt != peers_.end() && dstIt->second &&
				   dstIt->second->authState == PeerAuthState::Authenticated){
					ByteWriter out(64);
					out.WriteU8(static_cast<uint8_t>(PacketType::CoopObjectiveTrigger));
					ev.Encode(out);
					SendEncrypted(*dstIt->second, Channel::Events, out.Buffer());
				}
			}
		}
		break;
	}
	case PacketType::CoopMoneyEvent: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		CoopMoneyNotification ev{};
		if(!ev.Decode(r)) return;
		ByteWriter out(72);
		out.WriteU8(static_cast<uint8_t>(PacketType::CoopMoneyEvent));
		ev.Encode(out);
		if(ev.targetPlayerId != kInvalidPlayerId){
			auto phIt = playerToPeer_.find(ev.targetPlayerId);
			if(phIt != playerToPeer_.end()){
				auto dstIt = peers_.find(phIt->second);
				if(dstIt != peers_.end() && dstIt->second &&
				   dstIt->second->authState == PeerAuthState::Authenticated)
					SendEncrypted(*dstIt->second, Channel::Events, out.Buffer());
			}
		}else{
			for(auto &kv : peers_){
				if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
					SendEncrypted(*kv.second, Channel::Events, out.Buffer());
			}
		}
		break;
	}
	case PacketType::CoopHideoutGarageSync: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		CoopHideoutGarageSnapshot snap{};
		if(!snap.Decode(r)) return;
		storyCoop_.SetGarageSnapshot(snap);
		ByteWriter out(256);
		out.WriteU8(static_cast<uint8_t>(PacketType::CoopHideoutGarageSync));
		snap.Encode(out);
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
				SendEncrypted(*kv.second, Channel::Control, out.Buffer());
		}
		break;
	}
	case PacketType::CoopSaveChunkMeta: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		CoopSaveChunkMetaPacket meta{};
		if(!meta.Decode(r)) return;
		ByteWriter out(1100);
		out.WriteU8(static_cast<uint8_t>(PacketType::CoopSaveChunkMeta));
		meta.Encode(out);
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
				SendEncrypted(*kv.second, Channel::Control, out.Buffer());
		}
		break;
	}
	case PacketType::CoopSaveChunkData: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop || peer.playerId != storyCoop_.ScriptLeadPlayerId())
			return;
		CoopSaveChunkDataPacket chunk{};
		if(!chunk.Decode(r)) return;
		ByteWriter out(1024);
		out.WriteU8(static_cast<uint8_t>(PacketType::CoopSaveChunkData));
		chunk.Encode(out);
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated && kv.second->playerId != peer.playerId)
				SendEncrypted(*kv.second, Channel::Control, out.Buffer());
		}
		break;
	}
	case PacketType::CoopSaveChunkAck: {
		if(cfg_.manifest.mode != GameModeId::StoryCoop)
			return;
		CoopSaveChunkAckPacket ack{};
		if(!ack.Decode(r)) return;
		ack.playerId = peer.playerId;
		const uint8_t leadId = storyCoop_.ScriptLeadPlayerId();
		if(leadId != kInvalidPlayerId && leadId != peer.playerId){
			auto phIt = playerToPeer_.find(leadId);
			if(phIt != playerToPeer_.end()){
				auto dstIt = peers_.find(phIt->second);
				if(dstIt != peers_.end() && dstIt->second &&
				   dstIt->second->authState == PeerAuthState::Authenticated){
					ByteWriter out(16);
					out.WriteU8(static_cast<uint8_t>(PacketType::CoopSaveChunkAck));
					ack.Encode(out);
					SendEncrypted(*dstIt->second, Channel::Control, out.Buffer());
				}
			}
		}
		break;
	}
	default:
		break;
	}
}

void NetCoordinator::BroadcastEncrypted(Channel ch, const std::vector<uint8_t> &plain)
{
	for(auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
			SendEncrypted(*kv.second, ch, plain);
	}
}

bool NetCoordinator::IsHighPriorityEntityForPeer(const ManagedNetEntity &entity, const PeerSession &peer) const
{
	if(entity.isMissionEntity || entity.tier == OwnershipTier::MissionAuthoritative)
		return true;
	if(entity.ownerPlayerId == peer.playerId)
		return true;
	if(waveEnemyIds_.find(entity.entityId) != waveEnemyIds_.end())
		return true;
	if(entity.kind == NetEntityKind::Vehicle){
		for(uint8_t s = 0; s < 4; ++s){
			if(entity.seatOccupants[s] != kInvalidPlayerId)
				return true;
		}
	}
	if(entity.tier == OwnershipTier::PromotedActive)
		return true;
	return false;
}

void NetCoordinator::SendEntitySpawnToPeer(PeerSession &peer, const ManagedNetEntity &entity)
{
	ByteWriter w(40);
	w.WriteU8(static_cast<uint8_t>(PacketType::EntitySpawn));
	w.WriteU16(entity.entityId);
	w.WriteU8(static_cast<uint8_t>(entity.kind));
	w.WriteU16(entity.modelId);
	w.WriteU8(entity.ownerPlayerId);
	w.WriteU16(entity.leaseEpoch);
	w.WriteU8(static_cast<uint8_t>(entity.tier));
	w.WriteF32(entity.position.x);
	w.WriteF32(entity.position.y);
	w.WriteF32(entity.position.z);
	w.WriteU8(entity.colour1);
	w.WriteU8(entity.colour2);
	w.WriteI8(entity.extra0);
	w.WriteI8(entity.extra1);
	w.WriteU8(entity.pedType);
	w.WriteU8(entity.custodianPlayerId);
	const uint8_t metaFlags =
		(entity.isSessionVehicle ? 1u : 0u) |
		(entity.destroyed ? 2u : 0u) |
		(entity.isMissionEntity ? 4u : 0u);
	w.WriteU8(metaFlags);
	w.WriteU16(entity.health);
	w.WriteU16(entity.deathAnimId);
	SendEncrypted(peer, Channel::Control, w.Buffer());
	peer.knownEntities.insert(entity.entityId);
	peer.lastEntitySentMs.erase(entity.entityId);

	if(entity.kind == NetEntityKind::Vehicle){
		if(entity.npcPassengerModels[0] != 0u || entity.npcPassengerModels[1] != 0u || entity.npcPassengerModels[2] != 0u){
			VehicleNpcPassengersPacket np{};
			np.vehicleNetId = entity.entityId;
			np.passengerModels = entity.npcPassengerModels;
			np.deadMask = entity.npcPassengerDeadMask;
			np.missionMask = entity.npcPassengerMissionMask;
			ByteWriter nw(20);
			nw.WriteU8(static_cast<uint8_t>(PacketType::VehicleNpcPassengers));
			np.Encode(nw);
			SendEncrypted(peer, Channel::Control, nw.Buffer());
		}
		for(uint8_t s = 0; s < 4; ++s){
			if(entity.seatOccupants[s] != kInvalidPlayerId){
				ByteWriter sr(16);
				sr.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
				sr.WriteU16(entity.entityId);
				sr.WriteU8(entity.seatOccupants[s]);
				sr.WriteU8(1u);
				sr.WriteU8(s);
				sr.WriteU8(kInvalidPlayerId);
				sr.WriteU16(entity.leaseEpoch);
				SendEncrypted(peer, Channel::Control, sr.Buffer());
			}
		}
	}
}

void NetCoordinator::SendEntityDespawnToPeer(PeerSession &peer, uint16_t entityId)
{
	if(peer.knownEntities.erase(entityId) == 0u)
		return;
	peer.lastEntitySentMs.erase(entityId);
	ByteWriter ds(8);
	ds.WriteU8(static_cast<uint8_t>(PacketType::EntityDespawn));
	ds.WriteU16(entityId);
	SendEncrypted(peer, Channel::Control, ds.Buffer());
}

void NetCoordinator::BroadcastEntitySpawn(const ManagedNetEntity &entity)
{
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		PeerSession &peer = *kv.second;
		if(!peer.hasSnapshot){
			SendEntitySpawnToPeer(peer, entity);
			continue;
		}
		const AoiTierProfile prof = ComputeAoiTierProfile(peer.clientManifest.hostTier);
		const float dx = entity.position.x - peer.latestSnap.rootPos.x;
		const float dy = entity.position.y - peer.latestSnap.rootPos.y;
		const float d2 = dx * dx + dy * dy;
		const bool prio = IsHighPriorityEntityForPeer(entity, peer);
		if(prio){
			if(d2 <= prof.highPriorityRadiusMeters * prof.highPriorityRadiusMeters)
				SendEntitySpawnToPeer(peer, entity);
			continue;
		}
		if(d2 > prof.farRadiusMeters * prof.farRadiusMeters)
			continue;
		const bool inNear = d2 <= prof.nearRadiusMeters * prof.nearRadiusMeters;
		if(inNear){
			SendEntitySpawnToPeer(peer, entity);
		}else{
			size_t curKindCount = 0;
			for(uint16_t kid : peer.knownEntities){
				if(const ManagedNetEntity *ke = ownership_.Find(kid)){
					if(ke->kind == entity.kind && !IsHighPriorityEntityForPeer(*ke, peer))
						++curKindCount;
				}
			}
			const size_t budget = (entity.kind == NetEntityKind::Vehicle)
				? prof.maxAmbientVehicles
				: prof.maxAmbientPeds;
			if(curKindCount < budget)
				SendEntitySpawnToPeer(peer, entity);
		}
	}
}

void NetCoordinator::BroadcastEntityDespawn(uint16_t entityId)
{
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		SendEntityDespawnToPeer(*kv.second, entityId);
	}
}

void NetCoordinator::BroadcastEntityAdopt(uint16_t entityId, uint8_t newOwnerPlayerId,
                                          uint16_t newLeaseEpoch, bool pursuitHandover)
{
	ByteWriter w(12);
	w.WriteU8(static_cast<uint8_t>(PacketType::EntityAdopt));
	w.WriteU16(entityId);
	w.WriteU8(newOwnerPlayerId);
	w.WriteU16(newLeaseEpoch);
	w.WriteU8(pursuitHandover ? 1u : 0u);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::BroadcastVehicleCustody(uint16_t vehicleId, uint8_t custodianPlayerId, uint16_t leaseEpoch)
{
	ByteWriter w(12);
	w.WriteU8(static_cast<uint8_t>(PacketType::VehicleCustody));
	w.WriteU16(vehicleId);
	w.WriteU8(custodianPlayerId);
	w.WriteU16(leaseEpoch);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::HandleAmbientReleaseOrAdopt(uint16_t entityId, uint8_t leavingOwnerId,
                                                 bool ownerDisconnected, uint32_t nowMs)
{
	const ManagedNetEntity *ent = ownership_.Find(entityId);
	if(ent == nullptr)
		return;

	// Never despawn an occupied vehicle; hand it to its driver or first passenger.
	if(ent->kind == NetEntityKind::Vehicle){
		for(uint8_t occ : ent->seatOccupants){
			if(occ != kInvalidPlayerId && occ != leavingOwnerId &&
			   playerToPeer_.find(occ) != playerToPeer_.end()){
				uint16_t newEpoch = 1;
				if(ownership_.TransferOwner(entityId, occ, &newEpoch)){
					lastEntityAdoptMs_[entityId] = nowMs;
					BroadcastEntityAdopt(entityId, occ, newEpoch, false);
				}
				return;
			}
		}
	}

	const bool isNonCivPed = (ent->kind == NetEntityKind::AmbientPed) &&
		(ent->pedType != static_cast<uint8_t>(AmbientPedKind::Civilian));
	const bool isWaveEnemyPed = (ent->kind == NetEntityKind::AmbientPed) &&
		(ent->pedType == static_cast<uint8_t>(AmbientPedKind::WaveEnemy));

	// Prevent infinite EntityAdopt <-> EntityReleaseRequest ping-pong AND never adopt Lead-deleted
	// mission/intro/special-story entities (when Lead cleans up a mission Kuruma or 8-Ball, despawn it
	// cleanly instead of handing it over to another player as a duplicate car/ped!).
	const bool isSpecialStoryPed = (ent->kind == NetEntityKind::AmbientPed) &&
		(ent->modelId >= 26u && ent->modelId <= 29u); // MI_SPECIAL01..MI_SPECIAL04
	bool allowAdopt = !ent->destroyed && !isWaveEnemyPed;
	if(!ownerDisconnected && (ent->isMissionEntity || isSpecialStoryPed))
		allowAdopt = false;
	if(cfg_.manifest.mode == GameModeId::StoryCoop && storyCoop_.CutsceneActive())
		allowAdopt = false;
	if(isNonCivPed && !ownerDisconnected)
		allowAdopt = false;
	if(allowAdopt && !ownerDisconnected){
		if(auto aIt = lastEntityAdoptMs_.find(entityId);
		   aIt != lastEntityAdoptMs_.end() && nowMs >= aIt->second && (nowMs - aIt->second) < 1500u){
			allowAdopt = false;
		}
	}

	if(allowAdopt){
		std::vector<AdoptPeerCandidate> candidates;
		candidates.reserve(peers_.size());
		for(const auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == leavingOwnerId)
				continue;
			const Vec3 pos = kv.second->hasSnapshot ? kv.second->latestSnap.rootPos : Vec3{};
			candidates.push_back({ kv.second->playerId, pos, kv.second->hasSnapshot });
		}

		const float maxAdoptDist = ownerDisconnected ? 250.0f : kMaxAmbientAdoptDistMeters;
		const uint8_t adopter = SelectBestAdopter(ent->position, leavingOwnerId, candidates, maxAdoptDist);
		if(adopter != kInvalidPlayerId){
			uint16_t newEpoch = 1;
			if(ownership_.TransferOwner(entityId, adopter, &newEpoch)){
				lastEntityAdoptMs_[entityId] = nowMs;
				// The releasing peer already tore down its local entity; clear its knownEntities entry
				// so AOI will cleanly re-send EntitySpawn if it later walks back near the adopter.
				if(auto lph = playerToPeer_.find(leavingOwnerId); lph != playerToPeer_.end()){
					if(auto lp = peers_.find(lph->second); lp != peers_.end() && lp->second){
						lp->second->knownEntities.erase(entityId);
						lp->second->lastEntitySentMs.erase(entityId);
					}
				}
				if(auto phIt = playerToPeer_.find(adopter); phIt != playerToPeer_.end()){
					if(auto pIt = peers_.find(phIt->second); pIt != peers_.end() && pIt->second &&
					   pIt->second->knownEntities.find(entityId) == pIt->second->knownEntities.end()){
						if(const ManagedNetEntity *updated = ownership_.Find(entityId))
							SendEntitySpawnToPeer(*pIt->second, *updated);
					}
				}
				BroadcastEntityAdopt(entityId, adopter, newEpoch, ownerDisconnected);
				return;
			}
		}
	}

	const bool wasWaveEnemy = (waveEnemyIds_.erase(entityId) > 0u);
	vehicleSnapBuffers_.erase(entityId);
	ambientPedSnapBuffers_.erase(entityId);
	tempPromotedUntilMs_.erase(entityId);
	lastEntityAdoptMs_.erase(entityId);
	ownership_.RemoveEntity(entityId);
	BroadcastEntityDespawn(entityId);
	if(wasWaveEnemy && waveController_.RecordWaveEnemyDespawnedWithoutKill())
		BroadcastWaveState();
}

void NetCoordinator::SyncPeerAoiRelevancy(PeerSession &peer, uint32_t nowMs)
{
	if(!peer.hasSnapshot)
		return;
	peer.lastAoiSyncMs = nowMs;

	std::vector<AoiCandidate> cands;
	cands.reserve(ownership_.Entities().size());
	for(const auto &ekv : ownership_.Entities()){
		const ManagedNetEntity &ent = ekv.second;
		if(ent.ownerPlayerId == peer.playerId)
			continue; // Never AOI-despawn or re-spawn entities natively owned by this peer
		Vec3 pos = ent.position;
		if(ent.kind == NetEntityKind::Vehicle){
			NetVehicleSnapshot latestVs{};
			if(GetLatestVehicleSnapshot(ent.entityId, latestVs))
				pos = latestVs.position;
		}else if(ent.kind == NetEntityKind::AmbientPed){
			NetAmbientPedSnapshot latestPs{};
			if(GetLatestAmbientPedSnapshot(ent.entityId, latestPs))
				pos = latestPs.position;
		}
		AoiCandidate c{};
		c.entityId = ent.entityId;
		c.kind = ent.kind;
		c.position = pos;
		c.highPriority = IsHighPriorityEntityForPeer(ent, peer);
		c.currentlyKnown = (peer.knownEntities.find(ent.entityId) != peer.knownEntities.end());
		cands.push_back(c);
	}

	const AoiRelevancyDiff diff = EvaluatePeerAoiRelevancy(
		peer.clientManifest.hostTier, peer.latestSnap.rootPos, cands);

	for(uint16_t despawnId : diff.toDespawn)
		SendEntityDespawnToPeer(peer, despawnId);

	for(uint16_t spawnId : diff.toSpawn){
		const ManagedNetEntity *ent = ownership_.Find(spawnId);
		if(!ent) continue;
		ManagedNetEntity copy = *ent;
		if(copy.kind == NetEntityKind::Vehicle){
			NetVehicleSnapshot latestVs{};
			if(GetLatestVehicleSnapshot(copy.entityId, latestVs))
				copy.position = latestVs.position;
		}else if(copy.kind == NetEntityKind::AmbientPed){
			NetAmbientPedSnapshot latestPs{};
			if(GetLatestAmbientPedSnapshot(copy.entityId, latestPs))
				copy.position = latestPs.position;
		}
		SendEntitySpawnToPeer(peer, copy);
	}
}

void NetCoordinator::DespawnAllActiveWaveEnemies()
{
	if(waveEnemyIds_.empty())
		return;
	std::vector<uint16_t> toDespawn;
	toDespawn.reserve(waveEnemyIds_.size());
	for(const auto &wkv : waveEnemyIds_)
		toDespawn.push_back(wkv.first);
	waveEnemyIds_.clear();
	for(uint16_t eid : toDespawn)
		ServerDespawnWorldEntity(eid);
}

void NetCoordinator::BroadcastPlayerShieldState(PeerSession &peer, uint32_t nowMs)
{
	const uint8_t shieldSec = (peer.spawnProtectedUntilMs > nowMs)
		? static_cast<uint8_t>(std::min<uint32_t>(255u, (peer.spawnProtectedUntilMs - nowMs + 999u) / 1000u))
		: 0u;
	peer.lastBroadcastShieldSec = shieldSec;
	const uint8_t outFlags = static_cast<uint8_t>((peer.alive ? 1u : 0u) | (shieldSec > 0u ? 4u : 0u));
	ByteWriter out(12);
	out.WriteU8(static_cast<uint8_t>(PacketType::PlayerHealthSync));
	out.WriteU8(peer.playerId);
	out.WriteU8(peer.health);
	out.WriteU8(peer.armour);
	out.WriteU8(outFlags);
	out.WriteU16(0xFFFFu);
	out.WriteU8(shieldSec);
	// Send to ALL authenticated peers INCLUDING `peer` itself so local HUD + shield enforcement stay synced!
	BroadcastEncrypted(Channel::Events, out.Buffer());
}

void NetCoordinator::BroadcastWaveState()
{
	ByteWriter w(24);
	w.WriteU8(static_cast<uint8_t>(PacketType::WaveStateUpdate));
	waveController_.State().Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::BroadcastObjectiveState()
{
	ByteWriter w(192);
	w.WriteU8(static_cast<uint8_t>(PacketType::ObjectiveStateUpdate));
	objectiveController_.State().Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::BroadcastCoopActivityState()
{
	ByteWriter w(64);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopActivityUpdate));
	coopActivity_.State().Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::BroadcastCoopLeadAssign(const CoopLeadAssignEvent &ev)
{
	ByteWriter w(16);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopLeadAssign));
	ev.Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::BroadcastCoopMissionState()
{
	ByteWriter w(256);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopMissionStateSync));
	storyCoop_.MissionState().Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::BroadcastCoopDownedStates()
{
	const auto states = storyCoop_.Downed().AllStates();
	ByteWriter w(64 + states.size() * 24);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopPlayerDownedSync));
	w.WriteU8(storyCoop_.Downed().SharedLivesRemaining());
	w.WriteU8(storyCoop_.Downed().IsTeamWiped() ? 1u : 0u);
	const uint8_t count = static_cast<uint8_t>(std::min<size_t>(states.size(), 8u));
	w.WriteU8(count);
	for(uint8_t i = 0; i < count; ++i)
		states[i].Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

bool NetCoordinator::TransferScriptLead(uint8_t newLeadPlayerId)
{
	if(cfg_.manifest.mode != GameModeId::StoryCoop)
		return false;
	const uint8_t oldLead = storyCoop_.ScriptLeadPlayerId();
	std::vector<uint8_t> connectedIds;
	for(const auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
			connectedIds.push_back(kv.second->playerId);
	}
	CoopLeadAssignEvent ev{};
	if(!storyCoop_.TransferLead(newLeadPlayerId, connectedIds, ev))
		return false;
	BroadcastCoopLeadAssign(ev);
	for(const auto &ekv : ownership_.Entities()){
		if(ekv.second.isMissionEntity && ekv.second.ownerPlayerId == oldLead){
			uint16_t newEp = 0;
			if(ownership_.TransferOwner(ekv.first, newLeadPlayerId, &newEp))
				BroadcastEntityAdopt(ekv.first, newLeadPlayerId, newEp, false);
		}
	}
	return true;
}

bool NetCoordinator::ResetWorldForCoopReload(uint64_t newCampaignId, bool isNewGame)
{
	if(cfg_.manifest.mode != GameModeId::StoryCoop)
		return false;

	// Despawn every replicated world vehicle & ped so connected peers clear the previous world cleanly
	// while keeping the ENet server, room code, LAN responder, and all authenticated peers connected!
	std::vector<uint16_t> entityIds;
	entityIds.reserve(ownership_.Entities().size());
	for(const auto &kv : ownership_.Entities())
		entityIds.push_back(kv.first);
	for(uint16_t eid : entityIds)
		ServerDespawnWorldEntity(eid);
	pendingDeadDespawns_.clear();

	activeReviveInputs_.clear();
	hasActiveCutsceneStart_ = false;
	activeCutsceneStart_ = {};
	activeCutsceneStartServerMs_ = 0u;
	sharedWantedStars_ = 0u;

	std::vector<uint8_t> connectedIds;
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		PeerSession &p = *kv.second;
		connectedIds.push_back(p.playerId);
		p.health = 100u;
		if(isNewGame)
			p.armour = 0u;
		p.alive = true;
		p.wantedStars = 0u;
		wantedCrimeTracker_.ForceStars(p.playerId, 0u, lastStepNowMs_);
	}

	cfg_.manifest.coopCampaignId = newCampaignId;
	storyCoop_.ResetForWorldReload(newCampaignId, connectedIds, cfg_.manifest.coopSharedLives, isNewGame);

	// Broadcast cleared mission blips, cleared scripted camera, wanted reset, downed reset,
	// and the bumped worldReloadSeq mission state snapshot to every connected peer!
	{
		ByteWriter bw(16);
		bw.WriteU8(static_cast<uint8_t>(PacketType::CoopMissionBlipSync));
		storyCoop_.BlipBatch().Encode(bw);
		BroadcastEncrypted(Channel::Events, bw.Buffer());
	}
	{
		CoopScriptedCameraState clearCam{};
		clearCam.active = false;
		ByteWriter cw(8);
		cw.WriteU8(static_cast<uint8_t>(PacketType::CoopScriptedCameraSync));
		clearCam.Encode(cw);
		BroadcastEncrypted(Channel::Events, cw.Buffer());
	}
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		ByteWriter ww(8);
		ww.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
		ww.WriteU8(kv.second->playerId);
		ww.WriteU8(0u);
		ww.WriteU8(cfg_.manifest.wanted == WantedPolicy::SharedCoop ? 1u : 0u);
		SendEncrypted(*kv.second, Channel::Control, ww.Buffer());
	}
	BroadcastCoopDownedStates();
	BroadcastCoopMissionState();
	return true;
}

void NetCoordinator::BroadcastMatchLifecycle()
{
	ByteWriter w(32);
	w.WriteU8(static_cast<uint8_t>(PacketType::MatchLifecycleUpdate));
	matchState_.Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::BroadcastTeamAssignment(uint8_t playerId, uint8_t teamId)
{
	ByteWriter w(6);
	w.WriteU8(static_cast<uint8_t>(PacketType::TeamAssignmentUpdate));
	w.WriteU8(playerId);
	w.WriteU8(teamId);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::EvaluateStartReadiness(MatchWaitReason &outReason, uint8_t &outT0, uint8_t &outT1) const
{
	outReason = MatchWaitReason::None;
	outT0 = 0;
	outT1 = 0;
	uint8_t total = 0;
	for(const auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		++total;
		if((kv.second->teamId % 2u) == 0u) ++outT0;
		else ++outT1;
	}
	const uint8_t minReq = std::clamp<uint8_t>(cfg_.manifest.minPlayersToStart, 1u, 32u);
	if(total < minReq){
		outReason = MatchWaitReason::NeedMorePlayers;
		return;
	}
	if(IsTeamGameMode(cfg_.manifest.mode) && !IsCooperativeMode(cfg_.manifest.mode)){
		const uint8_t minPerTeam =
			(cfg_.manifest.mode == GameModeId::CopsAndCrooks && minReq >= 4u) ? 2u :
			(minReq >= 2u ? 1u : 0u);
		if(minPerTeam > 0u && (outT0 < minPerTeam || outT1 < minPerTeam)){
			outReason = (minPerTeam >= 2u) ? MatchWaitReason::NeedCrewMembers : MatchWaitReason::TeamsUnbalanced;
			return;
		}
		if(minReq >= 2u || cfg_.manifest.requireStrictEvenTeams){
			const int diff = std::abs(static_cast<int>(outT0) - static_cast<int>(outT1));
			const int maxDiff = cfg_.manifest.requireStrictEvenTeams ? 0 : 1;
			if(diff > maxDiff){
				outReason = MatchWaitReason::TeamsUnbalanced;
				return;
			}
		}
	}
}

void NetCoordinator::AutoBalanceTeams(uint32_t nowMs)
{
	if(!IsTeamGameMode(cfg_.manifest.mode) || IsCooperativeMode(cfg_.manifest.mode))
		return;
	std::vector<PeerSession *> authed;
	for(auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
			authed.push_back(kv.second.get());
	}
	std::sort(authed.begin(), authed.end(), [](const PeerSession *a, const PeerSession *b) {
		return a->playerId < b->playerId;
	});
	bool objDirty = false;
	for(size_t i = 0; i < authed.size(); ++i){
		const uint8_t newTeam = static_cast<uint8_t>(i % 2u);
		if(authed[i]->teamId != newTeam){
			authed[i]->teamId = newTeam;
			if(cfg_.manifest.mode == GameModeId::FenTy5_CaptureTheFlag &&
			   objectiveController_.OnPlayerDisconnected(authed[i]->playerId, authed[i]->latestSnap.rootPos, nowMs))
				objDirty = true;
			BroadcastTeamAssignment(authed[i]->playerId, newTeam);
		}
	}
	if(objDirty)
		BroadcastObjectiveState();
	BroadcastScoreboard();
	StepMatchLifecycle(nowMs);
}

void NetCoordinator::RefreshCopsAndCrooksStagingAssignments(uint32_t nowMs)
{
	if(cfg_.manifest.mode != GameModeId::CopsAndCrooks)
		return;
	const auto &st = objectiveController_.State();
	std::vector<ObjectivePlayerInput> inputs;
	inputs.reserve(peers_.size());
	for(const auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
			const Vec3 sp = ((kv.second->teamId % 2u) == 0u) ? st.crooksSpawnPos : st.copsSpawnPos;
			inputs.push_back({ kv.second->playerId, kv.second->teamId, sp, true, false });
		}
	}
	if(!inputs.empty()){
		std::vector<ObjectiveScoreAward> ignored;
		objectiveController_.Step(nowMs, inputs, ignored);
	}
}

void NetCoordinator::ForceStartMatch(uint32_t nowMs)
{
	if(!IsPvpCombatMode(cfg_.manifest.mode))
		return;
	MatchWaitReason wr = MatchWaitReason::None;
	uint8_t wt0 = 0, wt1 = 0;
	EvaluateStartReadiness(wr, wt0, wt1);
	matchForceStarted_ = (wr != MatchWaitReason::None);
	matchOvertimeActive_ = false;
	matchEffectiveTimeLimitSec_ = (cfg_.manifest.mode == GameModeId::CopsAndCrooks && cfg_.matchTimeLimitSec == 0u)
		? 300u : cfg_.matchTimeLimitSec;
	if(IsObjectiveGameMode(cfg_.manifest.mode)){
		objectiveController_.Reset(cfg_.manifest.mode, cfg_.manifest.arena,
			static_cast<uint16_t>(std::max<uint16_t>(1u, objectiveController_.State().roundNumber)),
			cfg_.manifest.matchTargetRounds, false, nowMs, cfg_.manifest.objectiveTargetValue);
		RefreshCopsAndCrooksStagingAssignments(nowMs);
		BroadcastObjectiveState();
	}
	const uint16_t cdSec = (cfg_.manifest.mode == GameModeId::CopsAndCrooks) ? 5u : 3u;
	matchState_.phase = MatchPhase::Countdown;
	matchState_.waitReason = MatchWaitReason::None;
	matchState_.remainingSec = cdSec;
	matchState_.winnerIdOrTeam = kInvalidPlayerId;
	matchState_.winnerIsTeam = IsTeamGameMode(cfg_.manifest.mode);
	matchState_.winnerScore = 0;
	matchPhaseStartedMs_ = nowMs;
	matchLastBroadcastSec_ = cdSec;
	BroadcastMatchLifecycle();
	BroadcastScoreboard();
}

void NetCoordinator::BeginPostMatchVote(uint32_t nowMs)
{
	if(!IsPvpCombatMode(cfg_.manifest.mode))
		return;
	mapVoteState_ = BuildPostMatchVoteCandidates(
		cfg_.manifest.mode, cfg_.manifest.arena,
		static_cast<uint32_t>(nowMs ^ (tickCounter_ * 2654435761u) ^ matchState_.roundNumber));
	for(auto &kv : peers_){
		if(kv.second)
			kv.second->votedMapOption = 0xFFu;
	}
	BroadcastMapVoteState();
}

bool NetCoordinator::ApplyPostMatchVoteWinner()
{
	if(!mapVoteState_.active || mapVoteState_.optionCount == 0u)
		return false;
	uint8_t bestIdx = 0u;
	uint8_t bestVotes = 0u;
	uint32_t totalVotes = 0u;
	for(uint8_t i = 0; i < mapVoteState_.optionCount && i < MapVoteState::kMaxOptions; ++i){
		totalVotes += mapVoteState_.options[i].votes;
		if(mapVoteState_.options[i].votes > bestVotes){
			bestVotes = mapVoteState_.options[i].votes;
			bestIdx = i;
		}
	}
	mapVoteState_.active = false;
	mapVoteState_.winningIndex = bestIdx;
	if(totalVotes == 0u){
		mapVoteState_.appliedRotation = false;
		mapVoteState_.appliedMode = cfg_.manifest.mode;
		mapVoteState_.appliedArena = cfg_.manifest.arena;
		BroadcastMapVoteState();
		return false;
	}
	const MapVoteCandidate win = mapVoteState_.options[bestIdx];
	cfg_.manifest.mode = win.mode;
	cfg_.manifest.arena = win.arena;
	mapVoteState_.appliedRotation = true;
	mapVoteState_.appliedMode = win.mode;
	mapVoteState_.appliedArena = win.arena;
	opsLog_.Record(lastStepNowMs_, "MAP_VOTE",
		"Rotated match to " + std::string(GameModeDisplayName(win.mode)) +
		" on " + std::string(ArenaDisplayName(win.arena)) +
		" (" + std::to_string(unsigned(bestVotes)) + " votes)");
	BroadcastMapVoteState();
	return true;
}

void NetCoordinator::BroadcastMapVoteState()
{
	ByteWriter w(32);
	w.WriteU8(static_cast<uint8_t>(PacketType::MapVoteUpdate));
	mapVoteState_.Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::RestartMatch(uint32_t nowMs)
{
	(void)ApplyPostMatchVoteWinner();
	matchOvertimeActive_ = false;
	matchEffectiveTimeLimitSec_ = (cfg_.manifest.mode == GameModeId::CopsAndCrooks && cfg_.matchTimeLimitSec == 0u)
		? 300u : cfg_.matchTimeLimitSec;
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		PeerSession &p = *kv.second;
		p.kills = 0;
		p.deaths = 0;
		p.score = 0;
		p.health = 100;
		p.armour = 0;
		p.alive = true;
		p.spawnProtectedUntilMs = nowMs + 7000u;
	}
	if(cfg_.manifest.mode == GameModeId::WaveSurvival){
		waveController_.Reset();
		DespawnAllActiveWaveEnemies();
		BroadcastWaveState();
	}
	if(IsObjectiveGameMode(cfg_.manifest.mode)){
		objectiveController_.Reset(
			cfg_.manifest.mode, cfg_.manifest.arena, 1u, cfg_.manifest.matchTargetRounds, false, nowMs,
			cfg_.manifest.objectiveTargetValue);
		RefreshCopsAndCrooksStagingAssignments(nowMs);
		BroadcastObjectiveState();
	}
	if(IsPvpCombatMode(cfg_.manifest.mode)){
		const uint16_t cdSec = (cfg_.manifest.mode == GameModeId::CopsAndCrooks) ? 5u : 3u;
		matchState_.roundNumber = IsObjectiveGameMode(cfg_.manifest.mode)
			? objectiveController_.State().roundNumber
			: static_cast<uint16_t>(matchState_.roundNumber + 1u);
		matchState_.phase = MatchPhase::Countdown;
		matchState_.remainingSec = cdSec;
		matchState_.winnerIdOrTeam = kInvalidPlayerId;
		matchState_.winnerIsTeam = IsTeamGameMode(cfg_.manifest.mode);
		matchState_.winnerScore = 0;
		matchPhaseStartedMs_ = nowMs;
		matchLastBroadcastSec_ = cdSec;
		BroadcastMatchLifecycle();
	}
	BroadcastScoreboard();
}

void NetCoordinator::StepMatchLifecycle(uint32_t nowMs)
{
	if(!IsPvpCombatMode(cfg_.manifest.mode))
		return;

	MatchWaitReason waitReason = MatchWaitReason::None;
	uint8_t t0 = 0, t1 = 0;
	EvaluateStartReadiness(waitReason, t0, t1);
	const uint8_t totalConnected = static_cast<uint8_t>(std::min<size_t>(32u, ConnectedPlayerCount()));
	const bool countsChanged =
		(matchState_.waitReason != waitReason ||
		 matchState_.connectedPlayers != totalConnected ||
		 matchState_.team0Count != t0 ||
		 matchState_.team1Count != t1);
	matchState_.waitReason = waitReason;
	matchState_.minPlayersRequired = std::clamp<uint8_t>(cfg_.manifest.minPlayersToStart, 1u, 32u);
	matchState_.connectedPlayers = totalConnected;
	matchState_.team0Count = t0;
	matchState_.team1Count = t1;

	if(waitReason == MatchWaitReason::None)
		matchForceStarted_ = false;

	if(totalConnected == 0u){
		matchForceStarted_ = false;
		matchOvertimeActive_ = false;
		if(matchState_.minPlayersRequired > 1u && matchState_.phase != MatchPhase::WaitingForTeams){
			matchState_.phase = MatchPhase::WaitingForTeams;
			matchState_.remainingSec = 0;
		}
		return;
	}
	if(matchPhaseStartedMs_ == 0u)
		matchPhaseStartedMs_ = nowMs;

	if(matchState_.phase == MatchPhase::WaitingForTeams){
		if(waitReason == MatchWaitReason::None){
			ForceStartMatch(nowMs);
		}else if(countsChanged){
			BroadcastMatchLifecycle();
		}
		return;
	}

	// If a live match loses its entire opposing team or drops below 2 players when minPlayers > 1
	// (and wasn't explicitly force-started solo), return cleanly to WaitingForTeams staging!
	if(!matchForceStarted_ &&
	   (matchState_.phase == MatchPhase::Active || matchState_.phase == MatchPhase::Countdown) &&
	   matchState_.minPlayersRequired > 1u){
		const bool teamEmptied = IsTeamGameMode(cfg_.manifest.mode) && !IsCooperativeMode(cfg_.manifest.mode) &&
			(t0 == 0u || t1 == 0u);
		const bool ffaAlone = !IsTeamGameMode(cfg_.manifest.mode) && totalConnected < 2u;
		if(teamEmptied || ffaAlone){
			matchState_.phase = MatchPhase::WaitingForTeams;
			matchState_.remainingSec = 0;
			matchOvertimeActive_ = false;
			matchPhaseStartedMs_ = nowMs;
			matchLastBroadcastSec_ = 0xFFFFFFFFu;
			if(IsObjectiveGameMode(cfg_.manifest.mode)){
				objectiveController_.Reset(cfg_.manifest.mode, cfg_.manifest.arena, 1u,
					cfg_.manifest.matchTargetRounds, false, nowMs, cfg_.manifest.objectiveTargetValue);
				RefreshCopsAndCrooksStagingAssignments(nowMs);
				BroadcastObjectiveState();
			}
			BroadcastMatchLifecycle();
			return;
		}
	}

	const uint32_t countdownSec = (cfg_.manifest.mode == GameModeId::CopsAndCrooks) ? 5u : 3u;
	const uint32_t kCountdownMs = countdownSec * 1000u;
	constexpr uint32_t kPostMatchMs = 8000u;
	const uint32_t elapsedMs = (nowMs >= matchPhaseStartedMs_) ? (nowMs - matchPhaseStartedMs_) : 0u;

	if(matchState_.phase == MatchPhase::Countdown){
		if(elapsedMs >= kCountdownMs){
			matchState_.phase = MatchPhase::Active;
			matchOvertimeActive_ = false;
			matchEffectiveTimeLimitSec_ = (cfg_.manifest.mode == GameModeId::CopsAndCrooks && cfg_.matchTimeLimitSec == 0u)
				? 300u : cfg_.matchTimeLimitSec;
			matchState_.remainingSec = static_cast<uint16_t>(std::min<uint32_t>(65535u, matchEffectiveTimeLimitSec_));
			matchPhaseStartedMs_ = nowMs;
			matchLastBroadcastSec_ = matchState_.remainingSec;
			BroadcastMatchLifecycle();
		}else{
			const uint16_t secLeft = static_cast<uint16_t>(
				countdownSec - std::min<uint32_t>(countdownSec - 1u, elapsedMs / 1000u));
			if(secLeft != matchLastBroadcastSec_){
				matchState_.remainingSec = secLeft;
				matchLastBroadcastSec_ = secLeft;
				BroadcastMatchLifecycle();
			}
		}
		return;
	}

	if(IsObjectiveGameMode(cfg_.manifest.mode)){
		const uint32_t elapsedSec = elapsedMs / 1000u;
		if(matchState_.phase == MatchPhase::Active &&
		   !objectiveController_.State().roundEnded &&
		   matchEffectiveTimeLimitSec_ > 0u &&
		   elapsedSec >= matchEffectiveTimeLimitSec_){
			bool needOt = false;
			const bool concluded = objectiveController_.ConcludeOnTimeLimit(nowMs, !matchOvertimeActive_, needOt);
			if(needOt){
				matchOvertimeActive_ = true;
				matchEffectiveTimeLimitSec_ += 60u;
				matchState_.remainingSec = 60u;
				matchLastBroadcastSec_ = 60u;
				BroadcastMatchLifecycle();
				return;
			}
			if(concluded){
				matchState_.phase = MatchPhase::PostMatch;
				matchState_.remainingSec = 8u;
				matchState_.winnerIdOrTeam = objectiveController_.State().winnerIdOrTeam;
				matchState_.winnerIsTeam = IsTeamGameMode(cfg_.manifest.mode);
				matchPhaseStartedMs_ = nowMs;
				matchLastBroadcastSec_ = 8u;
				BroadcastObjectiveState();
				BroadcastMatchLifecycle();
				const bool seriesFinished = (cfg_.manifest.mode != GameModeId::CopsAndCrooks) ||
					(objectiveController_.State().roundNumber >= cfg_.manifest.matchTargetRounds);
				if(seriesFinished)
					BeginPostMatchVote(nowMs);
				return;
			}
		}
		if(matchState_.phase == MatchPhase::PostMatch){
			const uint16_t secLeft = static_cast<uint16_t>(8u - std::min<uint32_t>(7u, elapsedMs / 1000u));
			if(secLeft != matchLastBroadcastSec_){
				matchState_.remainingSec = secLeft;
				matchLastBroadcastSec_ = secLeft;
				BroadcastMatchLifecycle();
			}
			return;
		}
		const uint16_t remSec = (matchEffectiveTimeLimitSec_ > elapsedSec)
			? static_cast<uint16_t>(std::min<uint32_t>(65535u, matchEffectiveTimeLimitSec_ - elapsedSec))
			: 0u;
		if(remSec != matchLastBroadcastSec_){
			matchState_.remainingSec = remSec;
			matchLastBroadcastSec_ = remSec;
			BroadcastMatchLifecycle();
		}
		return;
	}

	if(matchState_.phase == MatchPhase::Active){
		const uint32_t elapsedSec = elapsedMs / 1000u;
		const uint16_t remSec = (matchEffectiveTimeLimitSec_ > elapsedSec)
			? static_cast<uint16_t>(std::min<uint32_t>(65535u, matchEffectiveTimeLimitSec_ - elapsedSec))
			: 0u;
		const auto board = GetScoreboard();
		const MatchEndVerdict verdict = EvaluateMatchEnd(
			cfg_.manifest.mode, board, elapsedSec, cfg_.matchKillLimit, matchEffectiveTimeLimitSec_);
		if(verdict.ended && verdict.timeExpired && verdict.isTie && !matchOvertimeActive_){
			matchOvertimeActive_ = true;
			matchEffectiveTimeLimitSec_ += 60u;
			matchState_.remainingSec = 60u;
			matchLastBroadcastSec_ = 60u;
			BroadcastMatchLifecycle();
			return;
		}
		if(verdict.ended){
			matchState_.phase = MatchPhase::PostMatch;
			matchState_.remainingSec = 8u;
			matchState_.winnerIdOrTeam = verdict.winnerIdOrTeam;
			matchState_.winnerIsTeam = IsTeamGameMode(cfg_.manifest.mode);
			matchState_.winnerScore = verdict.winningScore;
			matchPhaseStartedMs_ = nowMs;
			matchLastBroadcastSec_ = 8u;
			BroadcastMatchLifecycle();
			BeginPostMatchVote(nowMs);
		}else if(remSec != matchLastBroadcastSec_){
			matchState_.remainingSec = remSec;
			matchLastBroadcastSec_ = remSec;
			BroadcastMatchLifecycle();
		}
		return;
	}

	if(matchState_.phase == MatchPhase::PostMatch){
		if(elapsedMs >= kPostMatchMs){
			RestartMatch(nowMs);
		}else{
			const uint16_t secLeft = static_cast<uint16_t>(8u - std::min<uint32_t>(7u, elapsedMs / 1000u));
			if(secLeft != matchLastBroadcastSec_){
				matchState_.remainingSec = secLeft;
				matchLastBroadcastSec_ = secLeft;
				BroadcastMatchLifecycle();
			}
		}
	}
}

void NetCoordinator::BroadcastScoreboard()
{
	const auto board = GetScoreboard();
	ByteWriter sb(256);
	sb.WriteU8(static_cast<uint8_t>(PacketType::MatchScoreUpdate));
	sb.WriteU8(static_cast<uint8_t>(board.size()));
	for(const auto &row : board){
		sb.WriteU8(row.playerId);
		sb.WriteU8(row.teamId);
		sb.WriteU16(row.kills);
		sb.WriteU16(row.deaths);
		sb.WriteU32(row.score);
		sb.WriteString(row.name, 32);
	}
	BroadcastEncrypted(Channel::Control, sb.Buffer());
}

bool NetCoordinator::SendNatPunchTo(const std::string &ip, uint16_t port)
{
	if(!running_ || !transport_ || ip.empty() || port == 0u)
		return false;
	return transport_->SendRawPunchDatagram(ip, port);
}

bool NetCoordinator::SendRawDatagram(const std::string &host, uint16_t port, const uint8_t *data, size_t len)
{
	if(!running_ || !transport_ || host.empty() || port == 0u || data == nullptr || len == 0u)
		return false;
	return transport_->SendRawDatagram(host, port, data, len);
}

bool NetCoordinator::PopInterceptedRawDatagram(RawDatagram &out)
{
	if(!running_ || !transport_)
		return false;
	return transport_->PopInterceptedRawDatagram(out);
}

bool NetCoordinator::KickPlayer(uint8_t playerId, const std::string &reason)
{
	auto pIt = playerToPeer_.find(playerId);
	if(pIt == playerToPeer_.end())
		return false;
	auto peerIt = peers_.find(pIt->second);
	if(peerIt == peers_.end() || !peerIt->second)
		return false;
	PeerSession &p = *peerIt->second;
	opsLog_.Record(lastStepNowMs_, "KICK",
		"Kicked P" + std::to_string(unsigned(playerId)) + " (" + p.name + ")" +
		(reason.empty() ? "" : (": " + reason)));
	ByteWriter bye(4);
	bye.WriteU8(static_cast<uint8_t>(PacketType::Disconnect));
	bye.WriteU8(static_cast<uint8_t>(RejectReason::Kicked));
	SendEncrypted(p, Channel::Control, bye.Buffer());
	const PeerHandle h = p.handle;
	if(transport_)
		transport_->Disconnect(h);
	HandleTransportEvent({ TransportEvent::Type::Disconnected, h, Channel::Control, {} }, lastStepNowMs_);
	return true;
}

bool NetCoordinator::BanPlayer(uint8_t playerId, const std::string &reason)
{
	auto pIt = playerToPeer_.find(playerId);
	if(pIt == playerToPeer_.end())
		return false;
	auto peerIt = peers_.find(pIt->second);
	if(peerIt == peers_.end() || !peerIt->second)
		return false;
	PeerSession &p = *peerIt->second;
	const std::string ip = p.remoteIp;
	if(!ip.empty())
		bannedIps_.insert(ip);
	opsLog_.Record(lastStepNowMs_, "BAN",
		"Banned P" + std::to_string(unsigned(playerId)) + " (" + p.name +
		(ip.empty() ? ")" : (", IP " + ip + ")")) +
		(reason.empty() ? "" : (": " + reason)));
	ByteWriter bye(4);
	bye.WriteU8(static_cast<uint8_t>(PacketType::Disconnect));
	bye.WriteU8(static_cast<uint8_t>(RejectReason::Banned));
	SendEncrypted(p, Channel::Control, bye.Buffer());
	const PeerHandle h = p.handle;
	if(transport_)
		transport_->Disconnect(h);
	HandleTransportEvent({ TransportEvent::Type::Disconnected, h, Channel::Control, {} }, lastStepNowMs_);
	return true;
}

void NetCoordinator::BanIp(const std::string &ip)
{
	if(ip.empty()) return;
	bannedIps_.insert(ip);
	opsLog_.Record(lastStepNowMs_, "BAN", "Added IP ban: " + ip);
}

bool NetCoordinator::UnbanIp(const std::string &ip)
{
	if(bannedIps_.erase(ip) == 0u)
		return false;
	opsLog_.Record(lastStepNowMs_, "UNBAN", "Removed IP ban: " + ip);
	return true;
}

bool NetCoordinator::IsIpBanned(const std::string &ip) const
{
	return !ip.empty() && bannedIps_.find(ip) != bannedIps_.end();
}

std::vector<std::string> NetCoordinator::BannedIps() const
{
	std::vector<std::string> out(bannedIps_.begin(), bannedIps_.end());
	std::sort(out.begin(), out.end());
	return out;
}

std::vector<ConnectedPeerAdminInfo> NetCoordinator::GetConnectedPeerInfos(uint32_t nowMs) const
{
	std::vector<ConnectedPeerAdminInfo> out;
	for(const auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		const PeerSession &p = *kv.second;
		ConnectedPeerAdminInfo info{};
		info.playerId = p.playerId;
		info.teamId = p.teamId;
		info.name = p.name;
		info.remoteIp = p.remoteIp;
		info.score = static_cast<int32_t>(p.score);
		info.kills = p.kills;
		info.deaths = p.deaths;
		info.idleSec = (nowMs >= p.lastActivityMs) ? ((nowMs - p.lastActivityMs) / 1000u) : 0u;
		info.packetsPerSec = std::max(p.lastPktsPerSec, p.pktsThisSec);
		info.malformedCount = p.malformedStrikes;
		out.push_back(std::move(info));
	}
	std::sort(out.begin(), out.end(), [](const ConnectedPeerAdminInfo &a, const ConnectedPeerAdminInfo &b) {
		return a.playerId < b.playerId;
	});
	return out;
}

void NetCoordinator::HotReloadSettings(const std::string &serverName,
                                       const std::string &lobbyPassword,
                                       bool inviteOnly,
                                       uint32_t idleTimeoutSec,
                                       uint16_t maxPacketsPerSec,
                                       bool allowCheats,
                                       bool friendlyFire,
                                       uint8_t maxWantedStars,
                                       uint16_t matchKillLimit,
                                       uint16_t matchTimeLimitSec,
                                       uint32_t nowMs)
{
	if(!serverName.empty())
		cfg_.serverName = serverName;
	cfg_.lobbyPassword = lobbyPassword;
	cfg_.inviteOnly = inviteOnly;
	cfg_.idleTimeoutSec = idleTimeoutSec;
	cfg_.maxPacketsPerSec = maxPacketsPerSec;
	cfg_.manifest.allowCheats = allowCheats;
	cfg_.manifest.friendlyFire = friendlyFire;
	cfg_.manifest.maxWantedStars = std::clamp<uint8_t>(maxWantedStars, 1u, 6u);
	cfg_.manifest.matchKillLimit = std::clamp<uint16_t>(matchKillLimit, 5u, 100u);
	cfg_.manifest.matchTimeLimitSec = std::clamp<uint16_t>(matchTimeLimitSec, 0u, 1800u);
	cfg_.matchKillLimit = cfg_.manifest.matchKillLimit;
	cfg_.matchTimeLimitSec = cfg_.manifest.matchTimeLimitSec;
	matchState_.killLimit = cfg_.matchKillLimit;
	matchState_.timeLimitSec = cfg_.matchTimeLimitSec;
	opsLog_.Record(nowMs, "HOT_RELOAD",
		"Updated live config: name='" + cfg_.serverName +
		"', pw=" + (cfg_.lobbyPassword.empty() ? "none" : "set") +
		", inviteOnly=" + (cfg_.inviteOnly ? "yes" : "no") +
		", idle=" + std::to_string(cfg_.idleTimeoutSec) + "s, rate=" +
		std::to_string(cfg_.maxPacketsPerSec) + "pps");
}

bool NetCoordinator::ReportWaveEnemyEliminated(uint16_t entityId, uint32_t nowMs, uint8_t killerPlayerId)
{
	auto it = waveEnemyIds_.find(entityId);
	if(it == waveEnemyIds_.end())
		return false;
	waveEnemyIds_.erase(it);
	ambientPedSnapBuffers_.erase(entityId);
	vehicleSnapBuffers_.erase(entityId);
	ownership_.RemoveEntity(entityId);

	ByteWriter ds(8);
	ds.WriteU8(static_cast<uint8_t>(PacketType::EntityDespawn));
	ds.WriteU16(entityId);
	BroadcastEncrypted(Channel::Control, ds.Buffer());

	if(killerPlayerId != kInvalidPlayerId && killerPlayerId != kServerWorldOwnerId){
		auto phIt = playerToPeer_.find(killerPlayerId);
		if(phIt != playerToPeer_.end()){
			auto pIt = peers_.find(phIt->second);
			if(pIt != peers_.end() && pIt->second){
				const uint32_t waveBonus = 100u + static_cast<uint32_t>(waveController_.State().waveNumber) * 25u;
				pIt->second->kills += 1u;
				pIt->second->score += waveBonus;
				BroadcastScoreboard();
			}
		}
	}

	if(waveController_.RecordWaveEnemyKilled(nowMs)){
		BroadcastWaveState();
		return true;
	}
	return false;
}

bool NetCoordinator::GetLatestPlayerRig(uint8_t playerId, NetVrRigSnapshot &out) const
{
	auto phIt = playerToPeer_.find(playerId);
	if(phIt == playerToPeer_.end())
		return false;
	auto it = peers_.find(phIt->second);
	if(it == peers_.end() || !it->second ||
	   it->second->authState != PeerAuthState::Authenticated ||
	   !it->second->hasSnapshot)
		return false;
	out = it->second->latestSnap;
	return true;
}

bool NetCoordinator::SamplePlayerRig(uint8_t playerId, uint32_t renderServerTimeMs,
                                     NetVrRigSnapshot &out, uint32_t interpDelayMs) const
{
	auto phIt = playerToPeer_.find(playerId);
	if(phIt == playerToPeer_.end())
		return false;
	auto it = peers_.find(phIt->second);
	if(it == peers_.end() || !it->second ||
	   it->second->authState != PeerAuthState::Authenticated ||
	   !it->second->hasSnapshot)
		return false;
	if(it->second->rigBuffer.Sample(renderServerTimeMs, out, interpDelayMs))
		return true;
	out = it->second->latestSnap;
	return true;
}

uint8_t NetCoordinator::GetPlayerWantedStars(uint8_t playerId) const
{
	auto phIt = playerToPeer_.find(playerId);
	if(phIt == playerToPeer_.end())
		return 0;
	auto it = peers_.find(phIt->second);
	if(it == peers_.end() || !it->second ||
	   it->second->authState != PeerAuthState::Authenticated)
		return 0;
	return it->second->wantedStars;
}

HostTier NetCoordinator::GetPlayerHostTier(uint8_t playerId) const
{
	auto phIt = playerToPeer_.find(playerId);
	if(phIt == playerToPeer_.end())
		return HostTier::DesktopPcvr;
	auto it = peers_.find(phIt->second);
	if(it == peers_.end() || !it->second ||
	   it->second->authState != PeerAuthState::Authenticated)
		return HostTier::DesktopPcvr;
	return it->second->clientManifest.hostTier;
}

bool NetCoordinator::GetLatestVehicleSnapshot(uint16_t entityId, NetVehicleSnapshot &out) const
{
	auto it = vehicleSnapBuffers_.find(entityId);
	if(it == vehicleSnapBuffers_.end())
		return false;
	return it->second.Latest(out);
}

bool NetCoordinator::SampleVehicleSnapshot(uint16_t entityId, uint32_t renderServerTimeMs,
                                           NetVehicleSnapshot &out, uint32_t interpDelayMs) const
{
	auto it = vehicleSnapBuffers_.find(entityId);
	if(it == vehicleSnapBuffers_.end())
		return false;
	return it->second.Sample(renderServerTimeMs, out, interpDelayMs);
}

bool NetCoordinator::GetLatestAmbientPedSnapshot(uint16_t entityId, NetAmbientPedSnapshot &out) const
{
	auto it = ambientPedSnapBuffers_.find(entityId);
	if(it == ambientPedSnapBuffers_.end())
		return false;
	return it->second.Latest(out);
}

bool NetCoordinator::SampleAmbientPedSnapshot(uint16_t entityId, uint32_t renderServerTimeMs,
                                              NetAmbientPedSnapshot &out, uint32_t interpDelayMs) const
{
	auto it = ambientPedSnapBuffers_.find(entityId);
	if(it == ambientPedSnapBuffers_.end())
		return false;
	return it->second.Sample(renderServerTimeMs, out, interpDelayMs);
}

uint16_t NetCoordinator::ServerSpawnWorldEntity(NetEntityKind kind, uint16_t modelId,
                                                const Vec3 &pos, OwnershipTier tier,
                                                uint8_t colour1, uint8_t colour2,
                                                int8_t extra0, int8_t extra1)
{
	const uint16_t eid = ownership_.SpawnEntity(kind, modelId, kServerWorldOwnerId, pos, tier);
	ownership_.SetEntityVisualAppearance(eid, colour1, colour2, extra0, extra1);
	if(ManagedNetEntity *mut = ownership_.FindMutable(eid)){
		if(kind == NetEntityKind::Vehicle && (IsPoliceVehicleModelId(modelId) || IsEmergencyServiceVehicleModelId(modelId)))
			mut->health = InitialHealthForServiceVehicle(modelId);
	}
	if(const ManagedNetEntity *ent = ownership_.Find(eid))
		BroadcastEntitySpawn(*ent);
	return eid;
}

bool NetCoordinator::ServerDespawnWorldEntity(uint16_t entityId)
{
	pendingDeadDespawns_.erase(entityId);
	tempPromotedUntilMs_.erase(entityId);
	waveEnemyIds_.erase(entityId);
	if(!ownership_.RemoveEntity(entityId))
		return false;
	vehicleSnapBuffers_.erase(entityId);
	ambientPedSnapBuffers_.erase(entityId);
	BroadcastEntityDespawn(entityId);
	return true;
}

void NetCoordinator::ServerStreamWorldEntities(uint32_t nowMs,
                                               const std::vector<NetAmbientPedSnapshot> &peds,
                                               const std::vector<NetVehicleSnapshot> &cars)
{
	std::vector<NetAmbientPedSnapshot> validPeds;
	std::vector<NetVehicleSnapshot> validCars;
	validPeds.reserve(peds.size());
	validCars.reserve(cars.size());

	for(const auto &ps : peds){
		const ManagedNetEntity *ent = ownership_.Find(ps.entityId);
		if(!ent)
			continue;
		if(ownership_.AcceptOwnerUpdate(ps.entityId, kServerWorldOwnerId, ent->leaseEpoch, ps.position)){
			NetAmbientPedSnapshot copy = ps;
			copy.leaseEpoch = ent->leaseEpoch;
			copy.health = ent->destroyed ? 0u : static_cast<uint8_t>(std::min<uint16_t>(255u, ent->health));
			ambientPedSnapBuffers_[copy.entityId].Push(nowMs, copy);
			validPeds.push_back(copy);
		}
	}
	for(const auto &vs : cars){
		const ManagedNetEntity *ent = ownership_.Find(vs.entityId);
		if(!ent)
			continue;
		if(ownership_.AcceptOwnerUpdate(vs.entityId, kServerWorldOwnerId, ent->leaseEpoch, vs.position)){
			NetVehicleSnapshot copy = vs;
			copy.leaseEpoch = ent->leaseEpoch;
			copy.health = ent->destroyed ? 0u : ent->health;
			vehicleSnapBuffers_[copy.entityId].Push(nowMs, copy);
			validCars.push_back(copy);
		}
	}
	if(validPeds.empty() && validCars.empty())
		return;

	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		PeerSession &dst = *kv.second;
		const HostTier dstTier = dst.clientManifest.hostTier;
		std::vector<NetAmbientPedSnapshot> dstPeds;
		std::vector<NetVehicleSnapshot> dstCars;
		for(const auto &ps : validPeds){
			if(dst.knownEntities.find(ps.entityId) == dst.knownEntities.end())
				continue;
			if(dst.hasSnapshot){
				const float dx = ps.position.x - dst.latestSnap.rootPos.x;
				const float dy = ps.position.y - dst.latestSnap.rootPos.y;
				const float d2 = dx * dx + dy * dy;
				const ManagedNetEntity *ent = ownership_.Find(ps.entityId);
				const bool urgent = (ps.health == 0u) || (ent && ent->destroyed);
				const bool boosted = urgent || (ent && IsHighPriorityEntityForPeer(*ent, dst)) ||
					IsEntityTemporarilyPromoted(ps.entityId, nowMs);
				const uint32_t minInt = ComputeAoiSnapshotIntervalMs(dstTier, d2, boosted);
				auto lsIt = dst.lastEntitySentMs.find(ps.entityId);
				if(!urgent && lsIt != dst.lastEntitySentMs.end() && nowMs >= lsIt->second &&
				   (nowMs - lsIt->second) < minInt)
					continue;
				dst.lastEntitySentMs[ps.entityId] = nowMs;
			}
			dstPeds.push_back(ps);
		}
		for(const auto &vs : validCars){
			if(dst.knownEntities.find(vs.entityId) == dst.knownEntities.end())
				continue;
			if(dst.hasSnapshot){
				const float dx = vs.position.x - dst.latestSnap.rootPos.x;
				const float dy = vs.position.y - dst.latestSnap.rootPos.y;
				const float d2 = dx * dx + dy * dy;
				const ManagedNetEntity *ent = ownership_.Find(vs.entityId);
				const bool urgent = (vs.health == 0u) || (ent && ent->destroyed);
				const bool boosted = urgent || (ent && IsHighPriorityEntityForPeer(*ent, dst)) ||
					IsEntityTemporarilyPromoted(vs.entityId, nowMs);
				const uint32_t minInt = ComputeAoiSnapshotIntervalMs(dstTier, d2, boosted);
				auto lsIt = dst.lastEntitySentMs.find(vs.entityId);
				if(!urgent && lsIt != dst.lastEntitySentMs.end() && nowMs >= lsIt->second &&
				   (nowMs - lsIt->second) < minInt)
					continue;
				dst.lastEntitySentMs[vs.entityId] = nowMs;
			}
			dstCars.push_back(vs);
		}
		constexpr size_t kMaxPlainChunkBytes = kMaxSafeMtu - 100u;
		size_t pi = 0, ci = 0;
		while(pi < dstPeds.size() || ci < dstCars.size()){
			size_t chunkBytes = 7u;
			size_t pChunk = 0, cChunk = 0;
			while(pi + pChunk < dstPeds.size() && pChunk < 255u &&
			      (pChunk == 0 || chunkBytes + dstPeds[pi + pChunk].WireBytes() <= kMaxPlainChunkBytes)){
				chunkBytes += dstPeds[pi + pChunk].WireBytes();
				++pChunk;
			}
			while(ci + cChunk < dstCars.size() && cChunk < 255u &&
			      (chunkBytes + kVehicleSnapshotWireBytes <= kMaxPlainChunkBytes || (pChunk == 0 && cChunk == 0))){
				chunkBytes += kVehicleSnapshotWireBytes;
				++cChunk;
			}
			ByteWriter out(chunkBytes);
			out.WriteU8(static_cast<uint8_t>(PacketType::AmbientBatchSnapshot));
			out.WriteU32(nowMs);
			out.WriteU8(static_cast<uint8_t>(pChunk));
			out.WriteU8(static_cast<uint8_t>(cChunk));
			for(size_t i = 0; i < pChunk; ++i) dstPeds[pi + i].Encode(out);
			for(size_t i = 0; i < cChunk; ++i) dstCars[ci + i].Encode(out);
			SendEncrypted(dst, Channel::AmbientVoice, out.Buffer());
			pi += pChunk;
			ci += cChunk;
		}
	}
}

bool NetCoordinator::ServerApplyWorldEntityDamage(uint16_t entityId, uint16_t damageAmount, uint8_t weaponType,
                                                  uint8_t attackerPlayerId, uint32_t nowMs)
{
	if(!running_ || damageAmount == 0)
		return false;
	ManagedNetEntity *ent = ownership_.FindMutable(entityId);
	if(!ent || ent->destroyed)
		return false;
	ent->health = (damageAmount >= ent->health) ? 0u : static_cast<uint16_t>(ent->health - damageAmount);
	if(ent->health == 0u){
		ent->destroyed = true;
		if(waveEnemyIds_.find(entityId) != waveEnemyIds_.end()){
			ReportWaveEnemyEliminated(entityId, nowMs, attackerPlayerId);
		}else{
			const uint32_t deadLifetimeMs = (ent->ownerPlayerId == kServerWorldOwnerId) ? 60000u : 65000u;
			pendingDeadDespawns_[entityId] = nowMs + deadLifetimeMs;
		}
	}
	if(cfg_.manifest.wanted != WantedPolicy::Disabled &&
	   attackerPlayerId != kServerWorldOwnerId && attackerPlayerId != kInvalidPlayerId){
		if(ent->kind == NetEntityKind::AmbientPed){
			if(IsPolicePedModelId(ent->modelId))
				ServerRecordCrime(attackerPlayerId, ent->destroyed ? CrimeKind::PoliceKilled : CrimeKind::PoliceAssaulted, nowMs);
			else if(ent->destroyed)
				ServerRecordCrime(attackerPlayerId, CrimeKind::CivilianKilled, nowMs);
		}else if(ent->kind == NetEntityKind::Vehicle){
			if(ent->destroyed)
				ServerRecordCrime(attackerPlayerId, CrimeKind::VehicleDestroyed, nowMs);
			else if(IsPoliceVehicleModelId(ent->modelId))
				ServerRecordCrime(attackerPlayerId, CrimeKind::PoliceAssaulted, nowMs);
		}
	}
	if(attackerPlayerId != kServerWorldOwnerId && serverEntityDamageQueue_.size() < 256u){
		WorldEntityDamageEvent ev{};
		ev.entityId = entityId;
		ev.remainingHealth = ent->health;
		ev.attackerPlayerId = attackerPlayerId;
		ev.weaponType = weaponType;
		ev.destroyed = ent->destroyed;
		serverEntityDamageQueue_.push_back(ev);
	}
	ByteWriter dw(12);
	dw.WriteU8(static_cast<uint8_t>(PacketType::WorldEntityDamage));
	dw.WriteU16(entityId);
	dw.WriteU16(ent->health);
	dw.WriteU8(attackerPlayerId);
	dw.WriteU8(weaponType);
	dw.WriteU8(ent->destroyed ? 1u : 0u);
	BroadcastEncrypted(Channel::Events, dw.Buffer());
	return true;
}

bool NetCoordinator::PopServerEntityDamageEvent(WorldEntityDamageEvent &out)
{
	if(serverEntityDamageQueue_.empty())
		return false;
	out = serverEntityDamageQueue_.front();
	serverEntityDamageQueue_.pop_front();
	return true;
}

bool NetCoordinator::PopServerWeaponFireEvent(WeaponFireNotification &out)
{
	if(serverWeaponFireQueue_.empty())
		return false;
	out = serverWeaponFireQueue_.front();
	serverWeaponFireQueue_.pop_front();
	return true;
}

bool NetCoordinator::PopServerEntityInteractionEvent(EntityInteractionNotification &out)
{
	if(serverEntityInteractionQueue_.empty())
		return false;
	out = serverEntityInteractionQueue_.front();
	serverEntityInteractionQueue_.pop_front();
	return true;
}

bool NetCoordinator::IsEntityTemporarilyPromoted(uint16_t entityId, uint32_t nowMs) const
{
	auto it = tempPromotedUntilMs_.find(entityId);
	return it != tempPromotedUntilMs_.end() && nowMs < it->second;
}

bool NetCoordinator::IsEntityNearAnyPlayer(const Vec3 &pos, float radiusMeters) const
{
	const float r2 = radiusMeters * radiusMeters;
	for(const auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated || !kv.second->hasSnapshot)
			continue;
		const float dx = pos.x - kv.second->latestSnap.rootPos.x;
		const float dy = pos.y - kv.second->latestSnap.rootPos.y;
		if(dx * dx + dy * dy <= r2)
			return true;
	}
	return false;
}

size_t NetCoordinator::GetPlayerAoiEntityCount(uint8_t playerId) const
{
	auto phIt = playerToPeer_.find(playerId);
	if(phIt == playerToPeer_.end())
		return 0u;
	auto it = peers_.find(phIt->second);
	if(it == peers_.end() || !it->second)
		return 0u;
	return it->second->knownEntities.size();
}

void NetCoordinator::ServerUpdateWorldEnvironment(const NetWorldEnvironmentSnapshot &env, uint32_t nowMs)
{
	worldEnv_ = env;
	worldEnv_.serverTimeMs = nowMs;
	if(worldEnv_.worldCyclePhaseMs == 0xFFFFFFFFu){
		if(worldEnv_.trafficLightPhaseMs != 0u){
			worldEnv_.worldCyclePhaseMs =
				((nowMs & ~0x3FFFu) | (static_cast<uint32_t>(worldEnv_.trafficLightPhaseMs) & 0x3FFFu)) & 0x3FFFFu;
		}else{
			worldEnv_.worldCyclePhaseMs = nowMs & 0x3FFFFu;
			worldEnv_.trafficLightPhaseMs = static_cast<uint16_t>(worldEnv_.worldCyclePhaseMs & 0x3FFFu);
		}
	}
	if(worldEnv_.bridgePhaseMs == 0xFFFFu && cfg_.manifest.unlockAllIslands){
		worldEnv_.bridgePhaseMs = static_cast<uint16_t>(std::min<uint32_t>(nowMs & 0xFFFFu, 65534u));
		ComputeBridgeStateAndLiftFromPhase(worldEnv_.bridgePhaseMs, worldEnv_.bridgeState, worldEnv_.bridgeLiftQ);
	}
	hasWorldEnv_ = true;

	ByteWriter w(48);
	w.WriteU8(static_cast<uint8_t>(PacketType::WorldEnvironmentSync));
	worldEnv_.Encode(w);
	BroadcastEncrypted(Channel::Control, w.Buffer());
}

void NetCoordinator::ServerBroadcastWorldEffect(const WorldEffectNotification &evIn)
{
	WorldEffectNotification ev = evIn;
	ev.instigatorPlayerId = kServerWorldOwnerId;
	ev.direction = NormalizeDir(ev.direction);

	ByteWriter out(48);
	out.WriteU8(static_cast<uint8_t>(PacketType::WorldEffectEvent));
	ev.Encode(out);

	const float relayRadiusSq = (ev.kind == WorldEffectKind::PedSpeech)
		? (65.0f * 65.0f)
		: (260.0f * 260.0f);
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		PeerSession &dst = *kv.second;
		if(dst.hasSnapshot){
			const float dx = dst.latestSnap.rootPos.x - ev.position.x;
			const float dy = dst.latestSnap.rootPos.y - ev.position.y;
			if(dx * dx + dy * dy > relayRadiusSq)
				continue;
		}
		SendEncrypted(dst, Channel::Events, out.Buffer());
	}
}

bool NetCoordinator::PopServerWorldEffectEvent(WorldEffectNotification &out)
{
	if(serverWorldEffectQueue_.empty())
		return false;
	out = serverWorldEffectQueue_.front();
	serverWorldEffectQueue_.pop_front();
	return true;
}

bool NetCoordinator::PopServerProjectileEvent(NetProjectileEvent &out)
{
	if(serverProjectileQueue_.empty())
		return false;
	out = serverProjectileQueue_.front();
	serverProjectileQueue_.pop_front();
	return true;
}

void NetCoordinator::ServerSetPlayerWantedStars(uint8_t playerId, uint8_t stars, uint32_t nowMs)
{
	if(cfg_.manifest.wanted == WantedPolicy::Disabled)
		return;
	const uint8_t capStars = std::clamp<uint8_t>(cfg_.manifest.maxWantedStars, 1u, 6u);
	stars = std::min<uint8_t>(capStars, stars);
	if(cfg_.manifest.wanted == WantedPolicy::SharedCoop){
		sharedWantedStars_ = stars;
		for(auto &kv : peers_){
			if(kv.second && kv.second->authState == PeerAuthState::Authenticated){
				kv.second->wantedStars = sharedWantedStars_;
				wantedCrimeTracker_.SyncStarsPreserveHeat(kv.second->playerId, sharedWantedStars_, nowMs);
			}
		}
		ByteWriter ww(8);
		ww.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
		ww.WriteU8(playerId);
		ww.WriteU8(sharedWantedStars_);
		ww.WriteU8(1u);
		BroadcastEncrypted(Channel::Control, ww.Buffer());
	}else{
		auto phIt = playerToPeer_.find(playerId);
		if(phIt == playerToPeer_.end())
			return;
		auto pIt = peers_.find(phIt->second);
		if(pIt == peers_.end() || !pIt->second || pIt->second->authState != PeerAuthState::Authenticated)
			return;
		pIt->second->wantedStars = stars;
		wantedCrimeTracker_.SyncStarsPreserveHeat(playerId, stars, nowMs);
		ByteWriter ww(8);
		ww.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
		ww.WriteU8(playerId);
		ww.WriteU8(stars);
		ww.WriteU8(0u);
		SendEncrypted(*pIt->second, Channel::Control, ww.Buffer());
	}
}

void NetCoordinator::ServerRecordCrime(uint8_t playerId, CrimeKind kind, uint32_t nowMs)
{
	if(cfg_.manifest.wanted == WantedPolicy::Disabled ||
	   playerId == kInvalidPlayerId || playerId == kServerWorldOwnerId)
		return;
	const uint8_t capStars = std::clamp<uint8_t>(cfg_.manifest.maxWantedStars, 1u, 6u);
	uint8_t nextStars = 0;
	if(wantedCrimeTracker_.RecordCrime(playerId, kind, capStars, nowMs, nextStars)){
		if(cfg_.manifest.wanted == WantedPolicy::SharedCoop){
			if(nextStars > sharedWantedStars_)
				ServerSetPlayerWantedStars(playerId, nextStars, nowMs);
		}else{
			ServerSetPlayerWantedStars(playerId, nextStars, nowMs);
		}
	}
}

void NetCoordinator::ServerMarkPoliceSight(uint8_t playerId, uint32_t nowMs)
{
	wantedCrimeTracker_.MarkPoliceSight(playerId, nowMs);
}

void NetCoordinator::ServerBroadcastPoliceHeli(const NetPoliceHeliState &state, bool reliable)
{
	const uint8_t slot = (state.heliSlot < kMaxPoliceHeliSlots) ? state.heliSlot : 0u;
	NetPoliceHeliState norm = state;
	norm.heliSlot = slot;
	const bool phaseChanged = (norm.phase != policeHeliStates_[slot].phase) || (norm.heliId != policeHeliStates_[slot].heliId);
	policeHeliStates_[slot] = norm;
	ByteWriter hw(80);
	hw.WriteU8(static_cast<uint8_t>(PacketType::PoliceHeliUpdate));
	policeHeliStates_[slot].Encode(hw);
	BroadcastEncrypted((reliable || phaseChanged) ? Channel::Control : Channel::Snapshots, hw.Buffer());
}

bool NetCoordinator::PopServerPoliceHeliDamageEvent(PoliceHeliDamageEvent &out)
{
	if(serverPoliceHeliDamageQueue_.empty())
		return false;
	out = serverPoliceHeliDamageQueue_.front();
	serverPoliceHeliDamageQueue_.pop_front();
	return true;
}

void NetCoordinator::ServerBroadcastNpcWeaponFire(uint8_t weaponType, const Vec3 &muzzlePos, const Vec3 &aimDir,
                                                 const Vec3 &impactPos, bool hasImpact, uint32_t nowMs,
                                                 uint16_t shooterEntityId, uint8_t hitKind)
{
	const Vec3 normDir = NormalizeDir(aimDir);
	const uint16_t seq = ++npcShotSeq_;
	const uint16_t seed = static_cast<uint16_t>((seq * 131u) ^ (nowMs & 0xFFFFu));
	ByteWriter fw(72);
	fw.WriteU8(static_cast<uint8_t>(PacketType::WeaponFireEvent));
	fw.WriteU8(kServerWorldOwnerId);
	fw.WriteU16(shooterEntityId);
	fw.WriteU8(weaponType);
	fw.WriteU8(1u); // right hand
	fw.WriteU8(hasImpact ? 1u : 0u); // flags (bit 0 = hasImpact)
	fw.WriteU16(seq);
	fw.WriteU32(nowMs);
	fw.WriteU16(seed);
	fw.WriteU8(hitKind <= WEAPON_HIT_PLAYER ? hitKind : static_cast<uint8_t>(WEAPON_HIT_WORLD));
	fw.WriteU16(kInvalidEntityId);
	fw.WriteF32(muzzlePos.x);
	fw.WriteF32(muzzlePos.y);
	fw.WriteF32(muzzlePos.z);
	fw.WriteF32(normDir.x);
	fw.WriteF32(normDir.y);
	fw.WriteF32(normDir.z);
	fw.WriteF32(impactPos.x);
	fw.WriteF32(impactPos.y);
	fw.WriteF32(impactPos.z);

	constexpr float kNpcFireRadiusSq = 140.0f * 140.0f;
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		PeerSession &dst = *kv.second;
		if(dst.hasSnapshot){
			const float dx = dst.latestSnap.rootPos.x - muzzlePos.x;
			const float dy = dst.latestSnap.rootPos.y - muzzlePos.y;
			if(dx * dx + dy * dy > kNpcFireRadiusSq)
				continue;
		}
		SendEncrypted(dst, Channel::Events, fw.Buffer());
	}
}

void NetCoordinator::ServerExtendEntityDespawn(uint16_t entityId, uint32_t despawnAtMs)
{
	auto it = pendingDeadDespawns_.find(entityId);
	if(it != pendingDeadDespawns_.end() && despawnAtMs > it->second)
		it->second = despawnAtMs;
}

bool NetCoordinator::ServerRevivePedEntity(uint16_t entityId, uint16_t restoredHealth)
{
	ManagedNetEntity *ent = ownership_.FindMutable(entityId);
	if(!ent || ent->kind != NetEntityKind::AmbientPed)
		return false;
	ent->destroyed = false;
	ent->health = std::clamp<uint16_t>(restoredHealth, 1u, 255u);
	pendingDeadDespawns_.erase(entityId);
	ByteWriter dw(12);
	dw.WriteU8(static_cast<uint8_t>(PacketType::WorldEntityDamage));
	dw.WriteU16(entityId);
	dw.WriteU16(ent->health);
	dw.WriteU8(kServerWorldOwnerId);
	dw.WriteU8(0u);
	dw.WriteU8(0u); // destroyed = false (revived!)
	BroadcastEncrypted(Channel::Events, dw.Buffer());
	return true;
}

void NetCoordinator::RelayProjectileEvent(const NetProjectileEvent &ev, uint8_t excludePlayerId)
{
	ByteWriter out(48);
	out.WriteU8(static_cast<uint8_t>(PacketType::ProjectileEvent));
	ev.Encode(out);

	constexpr float kProjectileRelayRadiusSq = 260.0f * 260.0f;
	for(auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		PeerSession &dst = *kv.second;
		if(dst.playerId == excludePlayerId)
			continue;
		if(dst.hasSnapshot){
			const float dx = dst.latestSnap.rootPos.x - ev.position.x;
			const float dy = dst.latestSnap.rootPos.y - ev.position.y;
			if(dx * dx + dy * dy > kProjectileRelayRadiusSq)
				continue;
		}
		SendEncrypted(dst, Channel::Events, out.Buffer());
	}
}

void NetCoordinator::HandleProjectileEvent(PeerSession &peer, const NetProjectileEvent &inEv, uint32_t nowMs)
{
	if(!std::isfinite(inEv.position.x) || !std::isfinite(inEv.position.y) || !std::isfinite(inEv.position.z) ||
	   !std::isfinite(inEv.velocity.x) || !std::isfinite(inEv.velocity.y) || !std::isfinite(inEv.velocity.z))
		return;
	NetProjectileEvent ev = inEv;
	ev.instigatorPlayerId = peer.playerId;

	if(ev.op == NetProjectileOp::Launch){
		if(peer.hasSnapshot){
			const float dx = ev.position.x - peer.latestSnap.rootPos.x;
			const float dy = ev.position.y - peer.latestSnap.rootPos.y;
			const float dz = ev.position.z - peer.latestSnap.rootPos.z;
			if(dx * dx + dy * dy + dz * dz > 6.5f * 6.5f)
				return;
		}
		const ProjectileSpec spec = GetProjectileSpec(ev.type);
		uint16_t assignedId = nextProjectileId_++;
		if(assignedId == 0u)
			assignedId = nextProjectileId_++;
		ev.projectileId = assignedId;
		if(ev.fuseRemainingMs == 0u)
			ev.fuseRemainingMs = spec.defaultFuseMs;

		// Cap active tracked projectiles to prevent spam/pool exhaustion.
		if(activeProjectiles_.size() >= 64u){
			auto oldest = activeProjectiles_.begin();
			for(auto it = activeProjectiles_.begin(); it != activeProjectiles_.end(); ++it){
				if(it->second.fuseEndMs < oldest->second.fuseEndMs)
					oldest = it;
			}
			if(oldest != activeProjectiles_.end())
				activeProjectiles_.erase(oldest);
		}

		ActiveServerProjectile ap{};
		ap.projectileId = assignedId;
		ap.clientSeq = ev.clientSeq;
		ap.instigatorPlayerId = peer.playerId;
		ap.type = ev.type;
		ap.position = ev.position;
		ap.velocity = ev.velocity;
		ap.lastStepMs = nowMs;
		// Safety grace (+450 ms) lets the launching client report exact collision detonation first.
		ap.fuseEndMs = nowMs + static_cast<uint32_t>(std::clamp<uint16_t>(ev.fuseRemainingMs, 150u, 5000u)) + 450u;
		activeProjectiles_[assignedId] = ap;

		if(serverProjectileQueue_.size() < 128u)
			serverProjectileQueue_.push_back(ev);
		RelayProjectileEvent(ev, peer.playerId);
		return;
	}

	// Match existing active projectile by server ID or (instigator, clientSeq).
	auto findActive = [&]() -> std::unordered_map<uint16_t, ActiveServerProjectile>::iterator {
		if(ev.projectileId != 0u){
			auto it = activeProjectiles_.find(ev.projectileId);
			if(it != activeProjectiles_.end() && it->second.instigatorPlayerId == peer.playerId)
				return it;
		}
		if(ev.clientSeq != 0u){
			for(auto it = activeProjectiles_.begin(); it != activeProjectiles_.end(); ++it){
				if(it->second.instigatorPlayerId == peer.playerId && it->second.clientSeq == ev.clientSeq)
					return it;
			}
		}
		return activeProjectiles_.end();
	};

	if(ev.op == NetProjectileOp::StateSync){
		auto it = findActive();
		if(it == activeProjectiles_.end())
			return;
		ev.projectileId = it->second.projectileId;
		ev.type = it->second.type;
		it->second.position = ev.position;
		it->second.velocity = ev.velocity;
		it->second.lastStepMs = nowMs;
		if(ev.fuseRemainingMs > 0u)
			it->second.fuseEndMs = nowMs + static_cast<uint32_t>(std::clamp<uint16_t>(ev.fuseRemainingMs, 100u, 5000u)) + 450u;

		if(serverProjectileQueue_.size() < 128u)
			serverProjectileQueue_.push_back(ev);
		RelayProjectileEvent(ev, peer.playerId);
		return;
	}

	if(ev.op == NetProjectileOp::Detonate){
		auto it = findActive();
		if(it != activeProjectiles_.end()){
			ev.projectileId = it->second.projectileId;
			ev.type = it->second.type;
			activeProjectiles_.erase(it);
		}else if(ev.projectileId != 0u){
			// Already detonated by timeout or duplicate client packet -> deduplicate cleanly.
			return;
		}else{
			// Immediate close-range detonation (e.g. RPG fired against a close wall without flight slot).
			// Anti-cheat bound: reject spoofed map-wide remote detonations without a tracked Launch.
			if(peer.hasSnapshot){
				const float dx = ev.position.x - peer.latestSnap.rootPos.x;
				const float dy = ev.position.y - peer.latestSnap.rootPos.y;
				const float dz = ev.position.z - peer.latestSnap.rootPos.z;
				if(dx * dx + dy * dy + dz * dz > 25.0f * 25.0f)
					return;
			}
			uint16_t assignedId = nextProjectileId_++;
			if(assignedId == 0u)
				assignedId = nextProjectileId_++;
			ev.projectileId = assignedId;
		}
		ev.fuseRemainingMs = 0u;

		if(serverProjectileQueue_.size() < 128u)
			serverProjectileQueue_.push_back(ev);
		RelayProjectileEvent(ev, peer.playerId);
		ApplyServerExplosionBlast(peer.playerId, ev.type, ev.position, ev.projectileId, nowMs);
	}
}

void NetCoordinator::StepActiveProjectiles(uint32_t nowMs)
{
	if(activeProjectiles_.empty())
		return;
	std::vector<ActiveServerProjectile> expired;
	for(auto it = activeProjectiles_.begin(); it != activeProjectiles_.end(); ){
		ActiveServerProjectile &ap = it->second;
		const float dtSec = (nowMs > ap.lastStepMs)
			? std::min(0.1f, static_cast<float>(nowMs - ap.lastStepMs) * 0.001f)
			: 0.0f;
		if(dtSec > 0.0f){
			StepBallisticProjectile(ap.type, ap.position, ap.velocity, dtSec);
			ap.lastStepMs = nowMs;
		}
		if(nowMs >= ap.fuseEndMs){
			expired.push_back(ap);
			it = activeProjectiles_.erase(it);
		}else{
			++it;
		}
	}
	for(const auto &ap : expired){
		NetProjectileEvent det{};
		det.op = NetProjectileOp::Detonate;
		det.type = ap.type;
		det.instigatorPlayerId = ap.instigatorPlayerId;
		det.projectileId = ap.projectileId;
		det.clientSeq = ap.clientSeq;
		det.fuseRemainingMs = 0u;
		det.position = ap.position;
		det.velocity = ap.velocity;
		if(serverProjectileQueue_.size() < 128u)
			serverProjectileQueue_.push_back(det);
		RelayProjectileEvent(det, kInvalidPlayerId);
		ApplyServerExplosionBlast(ap.instigatorPlayerId, ap.type, ap.position, ap.projectileId, nowMs);
	}
}

void NetCoordinator::ApplyServerExplosionBlast(uint8_t instigatorPlayerId, NetProjectileType type,
                                               const Vec3 &blastPos, uint16_t projectileId, uint32_t nowMs)
{
	const ProjectileSpec spec = GetProjectileSpec(type);

	// 1. Authoritative blast damage to synced ambient peds and vehicles within blast radius.
	struct PendingBlastHit {
		uint16_t entityId = kInvalidEntityId;
		uint16_t damage = 0;
	};
	std::vector<PendingBlastHit> entityHits;
	for(const auto &ekv : ownership_.Entities()){
		const ManagedNetEntity &ent = ekv.second;
		if(ent.destroyed)
			continue;
		Vec3 pos = ent.position;
		if(ent.kind == NetEntityKind::AmbientPed){
			NetAmbientPedSnapshot latest{};
			if(GetLatestAmbientPedSnapshot(ent.entityId, latest))
				pos = latest.position;
		}else if(ent.kind == NetEntityKind::Vehicle){
			NetVehicleSnapshot latest{};
			if(GetLatestVehicleSnapshot(ent.entityId, latest))
				pos = latest.position;
		}else{
			continue;
		}
		const BlastEvaluation eval = EvaluateBlastFalloff(
			type, blastPos, pos, ent.kind == NetEntityKind::Vehicle, /*isPlayer=*/false);
		if(eval.inRange && eval.damage > 0u)
			entityHits.push_back({ ent.entityId, eval.damage });
	}
	for(const auto &h : entityHits){
		ownership_.PromoteEntity(h.entityId);
		tempPromotedUntilMs_[h.entityId] = nowMs + 4500u;
		ServerApplyWorldEntityDamage(h.entityId, h.damage, spec.weaponType, instigatorPlayerId, nowMs);
	}

	// 2. Authoritative PvP player blast damage (respecting mode, staging phase & friendly-fire rules).
	const bool pvpAllowed = IsPvpDamageAllowed(cfg_.manifest.mode, cfg_.manifest.friendlyFire) &&
		matchState_.phase != MatchPhase::WaitingForTeams &&
		matchState_.phase != MatchPhase::Countdown &&
		matchState_.phase != MatchPhase::PostMatch;
	uint8_t shooterTeam = 0xFFu;
	PeerSession *shooterPeer = nullptr;
	if(auto sHandle = playerToPeer_.find(instigatorPlayerId); sHandle != playerToPeer_.end()){
		if(auto sIt = peers_.find(sHandle->second); sIt != peers_.end() && sIt->second){
			shooterPeer = sIt->second.get();
			shooterTeam = shooterPeer->teamId;
		}
	}
	if(pvpAllowed){
		bool scoreboardDirty = false;
		for(auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			PeerSession &target = *kv.second;
			if(!target.alive || !target.hasSnapshot)
				continue;
			if(nowMs < target.spawnProtectedUntilMs)
				continue;
			if(cfg_.manifest.allowCheats && target.latestSnap.Invulnerable())
				continue;
			if(target.playerId == instigatorPlayerId)
				continue;
			const bool blockTeamFf = IsTeamGameMode(cfg_.manifest.mode) &&
				!(IsFreeRoamMode(cfg_.manifest.mode) && cfg_.manifest.friendlyFire);
			if(blockTeamFf && shooterTeam == target.teamId)
				continue;
			const BlastEvaluation eval = EvaluateBlastFalloff(
				type, blastPos, target.latestSnap.rootPos, /*isVehicle=*/false, /*isPlayer=*/true);
			if(!eval.inRange || eval.damage == 0u)
				continue;
			const uint8_t dmg = static_cast<uint8_t>(std::min<uint16_t>(100u, eval.damage));
			DamageOutcome res{};
			res.accepted = true;
			res.shooterId = instigatorPlayerId;
			res.targetId = target.playerId;
			res.damageApplied = ApplyPvpDamageWithArmour(target.health, target.armour, dmg, false);
			if(target.health == 0u){
				target.deaths += 1;
				if(shooterPeer != nullptr){
					shooterPeer->kills += 1;
					shooterPeer->score += 100;
				}
				res.killed = true;
				res.remainingHealth = 0;
				res.remainingArmour = 0;
				res.deathPos = target.latestSnap.rootPos;
				res.respawnPos = ChooseDistributedRespawn(target.playerId);
				target.health = 100;
				target.armour = 0;
				target.alive = true;
				target.spawnProtectedUntilMs = nowMs + 7000u;
				BroadcastPlayerShieldState(target, nowMs);
				target.latestSnap.rootPos = res.respawnPos;
				playerGrid_.Upsert(target.playerId, res.respawnPos);
				scoreboardDirty = true;
			}else{
				res.remainingHealth = target.health;
				res.remainingArmour = target.armour;
			}

			target.lastPvpDamageMs = nowMs;
			ByteWriter dmgMsg(48);
			dmgMsg.WriteU8(static_cast<uint8_t>(PacketType::DamageAppliedEvent));
			dmgMsg.WriteU8(res.shooterId);
			dmgMsg.WriteU8(res.targetId);
			dmgMsg.WriteU8(res.damageApplied);
			dmgMsg.WriteU8(res.remainingHealth);
			dmgMsg.WriteU8(static_cast<uint8_t>((res.headshot ? 1u : 0u) | (res.killed ? 2u : 0u)));
			dmgMsg.WriteF32(res.respawnPos.x);
			dmgMsg.WriteF32(res.respawnPos.y);
			dmgMsg.WriteF32(res.respawnPos.z);
			dmgMsg.WriteU8(target.armour);
			for(auto &dkv : peers_){
				if(dkv.second && dkv.second->authState == PeerAuthState::Authenticated)
					SendEncrypted(*dkv.second, Channel::Events, dmgMsg.Buffer());
			}
			if(res.killed && IsObjectiveGameMode(cfg_.manifest.mode)){
				std::vector<ObjectiveScoreAward> killAwards;
				if(objectiveController_.OnPlayerKilled(res.targetId, instigatorPlayerId, res.deathPos, nowMs, killAwards))
					BroadcastObjectiveState();
			}
		}
		if(scoreboardDirty)
			BroadcastScoreboard();
	}

	// 3. Synchronized ground fire cluster for Molotov cocktails.
	if(spec.groundFireCount > 0u){
		const auto fireSpots = ComputeMolotovFireSpots(blastPos, projectileId);
		for(const Vec3 &spot : fireSpots){
			WorldEffectNotification fireEv{};
			fireEv.instigatorPlayerId = instigatorPlayerId;
			fireEv.kind = WorldEffectKind::Fire;
			fireEv.subType = 16u;
			fireEv.modelId = projectileId;
			fireEv.position = spot;
			fireEv.direction = { 0.0f, 0.0f, 1.0f };
			fireEv.magnitude = 1.6f;
			if(serverWorldEffectQueue_.size() < 128u)
				serverWorldEffectQueue_.push_back(fireEv);
			ServerBroadcastWorldEffect(fireEv);
		}
	}
}

bool NetCoordinator::ServerApplyNpcDamageToPlayer(uint8_t targetPlayerId, uint8_t damageAmount, uint32_t nowMs)
{
	if(damageAmount == 0)
		return false;
	auto tHandle = playerToPeer_.find(targetPlayerId);
	if(tHandle == playerToPeer_.end())
		return false;
	auto tIt = peers_.find(tHandle->second);
	if(tIt == peers_.end() || !tIt->second || tIt->second->authState != PeerAuthState::Authenticated)
		return false;

	PeerSession &target = *tIt->second;
	if(!target.alive)
		return false;

	const uint8_t dmg = std::min<uint8_t>(100u, damageAmount);
	DamageOutcome res{};
	res.accepted = true;
	res.shooterId = kServerWorldOwnerId;
	res.targetId = targetPlayerId;
	res.damageApplied = dmg;
	if(dmg >= target.health){
		target.health = 0;
		target.deaths += 1;
		res.killed = true;
		res.remainingHealth = 0;
		res.deathPos = target.latestSnap.rootPos;
		res.respawnPos = ChooseDistributedRespawn(target.playerId);
		target.health = 100;
		target.alive = true;
		target.spawnProtectedUntilMs = nowMs + 7000u;
		BroadcastPlayerShieldState(target, nowMs);
		target.latestSnap.rootPos = res.respawnPos;
		playerGrid_.Upsert(target.playerId, res.respawnPos);
	}else{
		target.health = static_cast<uint8_t>(target.health - dmg);
		res.remainingHealth = target.health;
	}

	ByteWriter dmgMsg(48);
	dmgMsg.WriteU8(static_cast<uint8_t>(PacketType::DamageAppliedEvent));
	dmgMsg.WriteU8(res.shooterId);
	dmgMsg.WriteU8(res.targetId);
	dmgMsg.WriteU8(res.damageApplied);
	dmgMsg.WriteU8(res.remainingHealth);
	dmgMsg.WriteU8(static_cast<uint8_t>((res.headshot ? 1u : 0u) | (res.killed ? 2u : 0u)));
	dmgMsg.WriteF32(res.respawnPos.x);
	dmgMsg.WriteF32(res.respawnPos.y);
	dmgMsg.WriteF32(res.respawnPos.z);

	for(auto &kv : peers_){
		if(kv.second && kv.second->authState == PeerAuthState::Authenticated)
			SendEncrypted(*kv.second, Channel::Events, dmgMsg.Buffer());
	}
	if(res.killed){
		if(cfg_.manifest.wanted == WantedPolicy::PerPlayer){
			ServerSetPlayerWantedStars(res.targetId, 0u, nowMs);
		}else if(cfg_.manifest.wanted == WantedPolicy::SharedCoop && ConnectedPlayerCount() <= 1u){
			ServerSetPlayerWantedStars(res.targetId, 0u, nowMs);
		}
		if(IsObjectiveGameMode(cfg_.manifest.mode)){
			std::vector<ObjectiveScoreAward> killAwards;
			if(objectiveController_.OnPlayerKilled(res.targetId, kServerWorldOwnerId, res.deathPos, nowMs, killAwards))
				BroadcastObjectiveState();
		}
		BroadcastScoreboard();
	}
	return true;
}

bool NetCoordinator::ServerNpcReclaimVehicle(uint16_t vehicleId, uint8_t driverPlayerId)
{
	ManagedNetEntity *ent = ownership_.FindMutable(vehicleId);
	if(!ent || ent->kind != NetEntityKind::Vehicle || ent->destroyed)
		return false;
	if(ent->seatOccupants[0] != driverPlayerId)
		return false;

	ent->seatOccupants[0] = kInvalidPlayerId;
	ent->ownerPlayerId = kServerWorldOwnerId;
	ent->tier = OwnershipTier::CruiseOwned;
	++ent->leaseEpoch;

	ByteWriter res(16);
	res.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimResult));
	res.WriteU16(vehicleId);
	res.WriteU8(kServerWorldOwnerId);
	res.WriteU8(1u);
	res.WriteU8(0u);
	res.WriteU8(driverPlayerId);
	res.WriteU16(ent->leaseEpoch);
	BroadcastEncrypted(Channel::Control, res.Buffer());
	return true;
}

bool NetCoordinator::SendEncrypted(PeerSession &peer, Channel ch, const std::vector<uint8_t> &plain)
{
	if(!transport_ || !peer.crypto.IsReady())
		return false;
	std::vector<uint8_t> env;
	if(!peer.crypto.SealPacket(plain.data(), plain.size(), static_cast<uint8_t>(ch), env))
		return false;
	return transport_->Send(peer.handle, ch, env.data(), env.size());
}

void NetCoordinator::SendReject(PeerHandle handle, RejectReason reason)
{
	if(!transport_)
		return;
	ByteWriter w(16);
	w.WriteU32(kProtocolMagic);
	w.WriteU8(static_cast<uint8_t>(PacketType::ServerReject));
	w.WriteU8(static_cast<uint8_t>(reason));
	transport_->Send(handle, Channel::Control, w.Buffer().data(), w.Size());
	transport_->Disconnect(handle);
}

uint8_t NetCoordinator::AllocatePlayerId() const
{
	for(uint8_t id = 0; id < cfg_.manifest.maxPlayers; ++id){
		if(playerToPeer_.find(id) == playerToPeer_.end())
			return id;
	}
	return kInvalidPlayerId;
}

Vec3 NetCoordinator::ChooseDistributedRespawn(uint8_t victimId) const
{
	uint8_t victimTeam = 0u;
	if(auto hIt = playerToPeer_.find(victimId); hIt != playerToPeer_.end()){
		if(auto pIt = peers_.find(hIt->second); pIt != peers_.end() && pIt->second)
			victimTeam = pIt->second->teamId;
	}

	// Cops 'n' Crooks mid-round respawn: randomized on-foot street position ~250 m away from death
	// (no car, never back at original round start, and never right on top of the Boss Getaway).
	if(cfg_.manifest.mode == GameModeId::CopsAndCrooks){
		const auto &os = objectiveController_.State();
		const ArenaBounds b = GetArenaBounds(cfg_.manifest.arena);
		Vec3 deathOrigin = ((victimTeam % 2u) == 0u) ? os.crooksSpawnPos : os.copsSpawnPos;
		uint16_t deathCount = 0u;
		if(auto hIt = playerToPeer_.find(victimId); hIt != playerToPeer_.end()){
			if(auto pIt = peers_.find(hIt->second); pIt != peers_.end() && pIt->second){
				if(pIt->second->hasSnapshot)
					deathOrigin = pIt->second->latestSnap.rootPos;
				deathCount = pIt->second->deaths;
			}
		}
		const bool fullMap = b.openWorld || b.useBox;
		const float targetDist = fullMap ? 250.0f : std::clamp(b.radiusMeters * 0.85f, 75.0f, 250.0f);
		const float minGetawayClearSq = fullMap ? (110.0f * 110.0f) : (45.0f * 45.0f);
		const uint32_t seed =
			static_cast<uint32_t>(tickCounter_) * 2654435761u ^
			(static_cast<uint32_t>(victimId) * 7919u) ^
			(static_cast<uint32_t>(deathCount) * 3571u) ^
			(static_cast<uint32_t>(os.roundNumber) * 997u);
		const float baseAngle = static_cast<float>(seed % 360u) * (3.14159265f / 180.0f);

		Vec3 bestCand = deathOrigin;
		float bestScore = -1e9f;
		for(int attempt = 0; attempt < 16; ++attempt){
			const float ang = baseAngle + static_cast<float>(attempt) * (6.2831853f / 16.0f);
			const float jitter = 0.92f + static_cast<float>((seed + static_cast<uint32_t>(attempt * 37)) % 17u) * 0.01f;
			const float r = targetDist * jitter;
			const float cx = deathOrigin.x + std::cos(ang) * r;
			const float cy = deathOrigin.y + std::sin(ang) * r;
			if(!b.openWorld && !b.ContainsXY(cx, cy, 24.0f))
				continue;
			if(cx < -1900.0f || cx > 1840.0f || cy < -1720.0f || cy > 640.0f)
				continue;
			const float gx = cx - os.getawayPos.x;
			const float gy = cy - os.getawayPos.y;
			const float gSq = gx * gx + gy * gy;
			float score = std::min(gSq, minGetawayClearSq * 2.0f);
			if(gSq >= minGetawayClearSq){
				return { cx, cy, b.streetZ + 1.02f };
			}
			if(score > bestScore){
				bestScore = score;
				bestCand = { cx, cy, b.streetZ + 1.02f };
			}
		}
		return bestCand;
	}

	// Wave Survival: respawn near alive squadmates (never far away at a hospital).
	if(cfg_.manifest.mode == GameModeId::WaveSurvival){
		std::vector<Vec3> aliveTeammates;
		for(const auto &kv : peers_){
			if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
				continue;
			if(kv.second->playerId == victimId || !kv.second->alive || !kv.second->hasSnapshot)
				continue;
			aliveTeammates.push_back(kv.second->latestSnap.rootPos);
		}
		const uint32_t entropy = static_cast<uint32_t>(tickCounter_) * 2654435761u ^ (static_cast<uint32_t>(victimId) * 7919u);
		const Vec3 squadPos = SelectWaveSurvivalSquadSpawn(cfg_.manifest.arena, victimId, aliveTeammates, entropy);
		return { squadPos.x, squadPos.y, squadPos.z + 1.02f };
	}

	uint16_t victimDeaths = 0u;
	if(auto hIt = playerToPeer_.find(victimId); hIt != playerToPeer_.end()){
		if(auto pIt = peers_.find(hIt->second); pIt != peers_.end() && pIt->second)
			victimDeaths = pIt->second->deaths;
	}
	const uint32_t respawnEntropy =
		static_cast<uint32_t>(tickCounter_) * 2654435761u ^
		(static_cast<uint32_t>(victimId) * 7919u) ^
		(static_cast<uint32_t>(victimDeaths) * 3571u) ^
		(static_cast<uint32_t>(matchState_.roundNumber) * 997u);

	std::vector<Vec3> allAliveOthers;
	std::vector<Vec3> aliveEnemies;
	for(const auto &kv : peers_){
		if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
			continue;
		if(kv.second->playerId == victimId || !kv.second->alive || !kv.second->hasSnapshot)
			continue;
		allAliveOthers.push_back(kv.second->latestSnap.rootPos);
		if(!IsTeamGameMode(cfg_.manifest.mode) || kv.second->teamId != victimTeam)
			aliveEnemies.push_back(kv.second->latestSnap.rootPos);
	}

	// Team base objective modes (CTF / Domination): prefer team base if clear of enemies (>= 35 m),
	// otherwise fall back to a randomized safe street spawn >= 35 m from enemies.
	if(cfg_.manifest.mode == GameModeId::FenTy5_CaptureTheFlag ||
	   cfg_.manifest.mode == GameModeId::FenTy7_Domination){
		const auto baseSeeds = GetArenaTeamBaseSeeds(cfg_.manifest.arena, victimTeam);
		const Vec3 chosen = baseSeeds[(victimId + victimDeaths) % baseSeeds.size()];
		bool baseSafe = true;
		for(const Vec3 &ep : aliveEnemies){
			const float dx = chosen.x - ep.x;
			const float dy = chosen.y - ep.y;
			if(dx * dx + dy * dy < 35.0f * 35.0f){ baseSafe = false; break; }
		}
		if(baseSafe)
			return { chosen.x, chosen.y, chosen.z + 1.02f };
		const Vec3 fallback = SelectBestFreeForAllSpawnSeed(
			cfg_.manifest.arena, victimId, aliveEnemies, respawnEntropy, 35.0f);
		return { fallback.x, fallback.y, fallback.z + 1.02f };
	}

	// GTA Race respawns racers at their last passed checkpoint.
	if(cfg_.manifest.mode == GameModeId::GtaRace){
		const auto &os = objectiveController_.State();
		if(os.checkpointCount > 0u){
			uint8_t cpIdx = 0u;
			for(const auto &rp : os.raceProgress){
				if(rp.playerId == victimId){
					cpIdx = static_cast<uint8_t>((rp.nextCheckpoint + os.checkpointCount - 1u) % os.checkpointCount);
					break;
				}
			}
			const Vec3 cp = os.checkpoints[cpIdx];
			return { cp.x, cp.y, cp.z + 1.02f };
		}
	}

	// DM, TDM (all subsequent respawns!), Stash the Cash, and Rat Race:
	// Heavily randomized street spawns guaranteed >= 35 m (30-40 m buffer) from all other alive players!
	const Vec3 best = SelectBestFreeForAllSpawnSeed(
		cfg_.manifest.arena, victimId, allAliveOthers, respawnEntropy, 35.0f);
	return { best.x, best.y, best.z + 1.02f };
}

bool NetCoordinator::SampleHistoricalRig(const PeerSession &target, uint32_t targetTimeMs, NetVrRigSnapshot &out) const
{
	const PoseHistorySlot *best = nullptr;
	uint32_t bestDiff = UINT32_MAX;
	for(const auto &slot : target.history){
		if(!slot.valid) continue;
		const uint32_t diff = slot.serverTimeMs >= targetTimeMs
			? (slot.serverTimeMs - targetTimeMs)
			: (targetTimeMs - slot.serverTimeMs);
		if(diff < bestDiff){
			bestDiff = diff;
			best = &slot;
		}
	}
	if(best != nullptr){
		out = best->snap;
		return true;
	}
	if(target.hasSnapshot){
		out = target.latestSnap;
		return true;
	}
	return false;
}

DamageOutcome NetCoordinator::EvaluateLagCompensatedHit(uint8_t shooterId, const DamageClaim &claim, uint32_t nowMs)
{
	DamageOutcome out{};
	if(shooterId == claim.targetPlayerId)
		return out;

	auto sHandle = playerToPeer_.find(shooterId);
	auto tHandle = playerToPeer_.find(claim.targetPlayerId);
	if(sHandle == playerToPeer_.end() || tHandle == playerToPeer_.end())
		return out;
	auto sIt = peers_.find(sHandle->second);
	auto tIt = peers_.find(tHandle->second);
	if(sIt == peers_.end() || tIt == peers_.end() || !sIt->second || !tIt->second)
		return out;

	PeerSession &shooter = *sIt->second;
	PeerSession &target = *tIt->second;
	if(!shooter.alive || !target.alive)
		return out;
	if(matchState_.phase == MatchPhase::PostMatch ||
	   matchState_.phase == MatchPhase::Countdown ||
	   matchState_.phase == MatchPhase::WaitingForTeams)
		return out;
	if(nowMs < target.spawnProtectedUntilMs)
		return out;
	if(cfg_.manifest.allowCheats && target.latestSnap.Invulnerable())
		return out;

	// Respect team-mode friendly-fire suppression (unless Co-op Sandbox explicitly enabled Friendly Fire).
	if(!IsPvpDamageAllowed(cfg_.manifest.mode, cfg_.manifest.friendlyFire))
		return out;
	const bool blockTeamFf = IsTeamGameMode(cfg_.manifest.mode) &&
		!(IsFreeRoamMode(cfg_.manifest.mode) && cfg_.manifest.friendlyFire);
	if(blockTeamFf && shooter.teamId == target.teamId)
		return out;

	// Clamp lag-compensation rewind strictly within [nowMs - 250 ms, nowMs].
	const uint32_t minRewind = nowMs > kMaxLagCompRewindMs ? (nowMs - kMaxLagCompRewindMs) : 0u;
	const uint32_t evalTime = std::clamp(claim.clientShotServerTimeMs, minRewind, nowMs);

	NetVrRigSnapshot rewound{};
	if(!SampleHistoricalRig(target, evalTime, rewound))
		return out;

	if(!std::isfinite(claim.rayOrigin.x) || !std::isfinite(claim.rayOrigin.y) || !std::isfinite(claim.rayOrigin.z) ||
	   !std::isfinite(claim.rayDir.x) || !std::isfinite(claim.rayDir.y) || !std::isfinite(claim.rayDir.z))
		return out;

	// Anti-cheat bound: shooter's weapon rayOrigin must originate near the shooter's live or rewound pose.
	if(shooter.hasSnapshot){
		auto distSq3 = [](const Vec3 &a, const Vec3 &b) {
			const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
			return dx * dx + dy * dy + dz * dz;
		};
		constexpr float kMaxOriginOffsetSq = 4.5f * 4.5f;
		bool originPlausible = (distSq3(claim.rayOrigin, shooter.latestSnap.rootPos) <= kMaxOriginOffsetSq);
		if(!originPlausible){
			NetVrRigSnapshot shooterRewound{};
			if(SampleHistoricalRig(shooter, evalTime, shooterRewound))
				originPlausible = (distSq3(claim.rayOrigin, shooterRewound.rootPos) <= kMaxOriginOffsetSq);
		}
		if(!originPlausible)
			return out;
	}

	const Vec3 dir = NormalizeDir(claim.rayDir);
	const bool isMeleeWeapon = (claim.weaponType <= 1u);
	const float maxRange = isMeleeWeapon
		? ClampF(claim.maxRangeMeters, 0.5f, 3.6f)
		: ClampF(claim.maxRangeMeters, 1.0f, 150.0f);

	const Vec3 headCenter = rewound.WorldHeadCenter();
	const Vec3 torsoCenter{ rewound.rootPos.x, rewound.rootPos.y, rewound.rootPos.z + 0.14f - rewound.crouchFraction * 0.22f };
	const Vec3 legsCenter{ rewound.rootPos.x, rewound.rootPos.y, rewound.rootPos.z - 0.38f };
	const float torsoRadius = rewound.inVehicle ? 0.68f : 0.52f;

	float headDist = 0.0f, torsoDist = 0.0f, legsDist = 0.0f;
	const bool hitHead = RaySphereIntersect(claim.rayOrigin, dir, maxRange, headCenter, 0.30f, headDist);
	const bool hitTorso = RaySphereIntersect(claim.rayOrigin, dir, maxRange, torsoCenter, torsoRadius, torsoDist);
	const bool hitLegs = !rewound.inVehicle && RaySphereIntersect(claim.rayOrigin, dir, maxRange, legsCenter, 0.44f, legsDist);
	if(!hitHead && !hitTorso && !hitLegs)
		return out;

	const bool isHeadshot = hitHead && (!hitTorso || headDist <= torsoDist + 0.15f);
	bool isStealthMeleeTakedown = false;
	if(IsStealthRadarMode(cfg_.manifest.mode) && claim.weaponType == 1u){
		// Silent 1-hit Stealth Bat takedown from behind (same facing dot > 0.25) or crouched ambush!
		const float sFwdX = -std::sin(shooter.latestSnap.bodyYawRad);
		const float sFwdY =  std::cos(shooter.latestSnap.bodyYawRad);
		const float tFwdX = -std::sin(rewound.bodyYawRad);
		const float tFwdY =  std::cos(rewound.bodyYawRad);
		const float facingDot = sFwdX * tFwdX + sFwdY * tFwdY;
		isStealthMeleeTakedown = (!shooter.hasSnapshot) || (facingDot > 0.25f) ||
			(shooter.latestSnap.crouchFraction >= 0.45f);
	}
	// Authoritative server weapon damage table (ignores spoofed client claim.baseDamage).
	const uint8_t rawDmg = isStealthMeleeTakedown
		? 100u
		: PvpWeaponBaseDamage(claim.weaponType, isHeadshot);

	out.accepted = true;
	out.headshot = isHeadshot || isStealthMeleeTakedown;
	out.shooterId = shooterId;
	out.targetId = claim.targetPlayerId;
	out.damageApplied = ApplyPvpDamageWithArmour(target.health, target.armour, rawDmg, out.headshot);
	target.lastPvpDamageMs = nowMs;

	if(target.health == 0u){
		target.deaths += 1;
		shooter.kills += 1;
		shooter.score += isStealthMeleeTakedown ? 125u : (isHeadshot ? 150u : 100u);
		out.killed = true;
		out.remainingHealth = 0;
		out.remainingArmour = 0;
		out.deathPos = rewound.rootPos;
		out.respawnPos = ChooseDistributedRespawn(target.playerId);
		// Immediate respawn state update with 3 s spawn protection against spawn-camping.
		target.health = 100;
		target.armour = 0;
		target.alive = true;
		target.spawnProtectedUntilMs = nowMs + 7000u;
		BroadcastPlayerShieldState(target, nowMs);
		target.latestSnap.rootPos = out.respawnPos;
		playerGrid_.Upsert(target.playerId, out.respawnPos);
	}else{
		out.remainingHealth = target.health;
		out.remainingArmour = target.armour;
	}
	return out;
}

void NetCoordinator::ValidateWeaponFireWorldRewind(PeerSession &shooter,
                                                   WeaponFireNotification &ev,
                                                   uint32_t nowMs)
{
	// Handle continuous Flamethrower cone rewind validation & synchronized ground fires.
	if(ev.weaponType == kWeaponTypeFlamethrower){
		if(shooter.lastFlameDamageMs != 0u && nowMs < shooter.lastFlameDamageMs + 55u)
			return;
		shooter.lastFlameDamageMs = nowMs;

		const uint32_t minRewind = nowMs > kMaxLagCompRewindMs ? (nowMs - kMaxLagCompRewindMs) : 0u;
		const uint32_t evalTime = (ev.clientShotServerTimeMs != 0u)
			? std::clamp(ev.clientShotServerTimeMs, minRewind, nowMs)
			: nowMs;

		float coneRange = 7.2f;
		if(ev.hasImpact && ev.hitKind == WEAPON_HIT_WORLD){
			const float dx = ev.impactPos.x - ev.muzzlePos.x;
			const float dy = ev.impactPos.y - ev.muzzlePos.y;
			const float dz = ev.impactPos.z - ev.muzzlePos.z;
			const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
			if(std::isfinite(d) && d > 0.35f)
				coneRange = std::min(coneRange, d + 0.35f);
		}

		const uint16_t ignoreShooterVeh =
			(shooter.hasSnapshot && shooter.latestSnap.inVehicle) ? shooter.latestSnap.vehicleNetId : kInvalidEntityId;

		struct FlameHitTarget {
			uint16_t entityId = kInvalidEntityId;
			uint16_t damage = 0;
		};
		std::vector<FlameHitTarget> hits;
		for(const auto &ekv : ownership_.Entities()){
			const ManagedNetEntity &ent = ekv.second;
			if(ent.destroyed)
				continue;
			if(ent.kind == NetEntityKind::AmbientPed){
				Vec3 pedPos = ent.position;
				auto bufIt = ambientPedSnapBuffers_.find(ent.entityId);
				if(bufIt != ambientPedSnapBuffers_.end()){
					NetAmbientPedSnapshot rewound{};
					if(bufIt->second.Sample(evalTime, rewound, /*interpDelayMs=*/0u)){
						if(rewound.health == 0u)
							continue;
						pedPos = rewound.position;
					}
				}
				const FlameConeHit fh = EvaluateFlamethrowerCone(
					ev.muzzlePos, ev.aimDir, coneRange, { pedPos.x, pedPos.y, pedPos.z + 0.15f }, 0.45f);
				if(fh.hit){
					const uint16_t dmg = static_cast<uint16_t>(std::max<long>(10L, std::lround(26.0f * fh.intensity)));
					hits.push_back({ ent.entityId, dmg });
				}
			}else if(ent.kind == NetEntityKind::Vehicle){
				if(ent.entityId == ignoreShooterVeh)
					continue;
				Vec3 vehPos = ent.position;
				auto bufIt = vehicleSnapBuffers_.find(ent.entityId);
				if(bufIt != vehicleSnapBuffers_.end()){
					NetVehicleSnapshot rewound{};
					if(bufIt->second.Sample(evalTime, rewound, /*interpDelayMs=*/0u)){
						if(rewound.health == 0u)
							continue;
						vehPos = rewound.position;
					}
				}
				const FlameConeHit fh = EvaluateFlamethrowerCone(
					ev.muzzlePos, ev.aimDir, coneRange, vehPos, 1.75f);
				if(fh.hit){
					const uint16_t dmg = static_cast<uint16_t>(std::max<long>(14L, std::lround(36.0f * fh.intensity)));
					hits.push_back({ ent.entityId, dmg });
				}
			}
		}
		for(const auto &h : hits){
			ownership_.PromoteEntity(h.entityId);
			tempPromotedUntilMs_[h.entityId] = nowMs + 4000u;
			ServerApplyWorldEntityDamage(h.entityId, h.damage, kWeaponTypeFlamethrower, shooter.playerId, nowMs);
		}

		// Authoritative PvP flamethrower cone damage against other players.
		if(IsPvpDamageAllowed(cfg_.manifest.mode, cfg_.manifest.friendlyFire) &&
		   matchState_.phase != MatchPhase::WaitingForTeams &&
		   matchState_.phase != MatchPhase::Countdown &&
		   matchState_.phase != MatchPhase::PostMatch){
			bool scoreboardDirty = false;
			for(auto &kv : peers_){
				if(!kv.second || kv.second->authState != PeerAuthState::Authenticated)
					continue;
				PeerSession &target = *kv.second;
				if(target.playerId == shooter.playerId || !target.alive || !target.hasSnapshot)
					continue;
				if(nowMs < target.spawnProtectedUntilMs)
					continue;
				if(cfg_.manifest.allowCheats && target.latestSnap.Invulnerable())
					continue;
				const bool blockTeamFf = IsTeamGameMode(cfg_.manifest.mode) &&
					!(IsFreeRoamMode(cfg_.manifest.mode) && cfg_.manifest.friendlyFire);
				if(blockTeamFf && shooter.teamId == target.teamId)
					continue;
				NetVrRigSnapshot targetRig = target.latestSnap;
				SampleHistoricalRig(target, evalTime, targetRig);
				const FlameConeHit fh = EvaluateFlamethrowerCone(
					ev.muzzlePos, ev.aimDir, coneRange,
					{ targetRig.rootPos.x, targetRig.rootPos.y, targetRig.rootPos.z + 0.15f }, 0.45f);
				if(!fh.hit)
					continue;
				const uint8_t dmg = static_cast<uint8_t>(std::max<long>(6L, std::lround(14.0f * fh.intensity)));
				DamageOutcome res{};
				res.accepted = true;
				res.shooterId = shooter.playerId;
				res.targetId = target.playerId;
				res.damageApplied = ApplyPvpDamageWithArmour(target.health, target.armour, dmg, false);
				if(target.health == 0u){
					target.armour = 0;
					target.deaths += 1;
					shooter.kills += 1;
					shooter.score += 100;
					res.killed = true;
					res.remainingHealth = 0;
					res.deathPos = target.latestSnap.rootPos;
					res.respawnPos = ChooseDistributedRespawn(target.playerId);
					target.health = 100;
					target.alive = true;
					target.spawnProtectedUntilMs = nowMs + 7000u;
					BroadcastPlayerShieldState(target, nowMs);
					target.latestSnap.rootPos = res.respawnPos;
					playerGrid_.Upsert(target.playerId, res.respawnPos);
					scoreboardDirty = true;
					if(IsObjectiveGameMode(cfg_.manifest.mode)){
						std::vector<ObjectiveScoreAward> objAwards;
						if(objectiveController_.OnPlayerKilled(target.playerId, shooter.playerId, res.deathPos, nowMs, objAwards)){
							for(const auto &a : objAwards){
								auto phIt = playerToPeer_.find(a.playerId);
								if(phIt != playerToPeer_.end()){
									auto pIt = peers_.find(phIt->second);
									if(pIt != peers_.end() && pIt->second)
										pIt->second->score += a.points;
								}
							}
							BroadcastObjectiveState();
						}
					}
				}else{
					res.remainingHealth = target.health;
				}
				target.lastPvpDamageMs = nowMs;
				ByteWriter dmgMsg(48);
				dmgMsg.WriteU8(static_cast<uint8_t>(PacketType::DamageAppliedEvent));
				dmgMsg.WriteU8(res.shooterId);
				dmgMsg.WriteU8(res.targetId);
				dmgMsg.WriteU8(res.damageApplied);
				dmgMsg.WriteU8(res.remainingHealth);
				dmgMsg.WriteU8(static_cast<uint8_t>((res.headshot ? 1u : 0u) | (res.killed ? 2u : 0u)));
				dmgMsg.WriteF32(res.respawnPos.x);
				dmgMsg.WriteF32(res.respawnPos.y);
				dmgMsg.WriteF32(res.respawnPos.z);
				dmgMsg.WriteU8(target.armour);
				for(auto &dkv : peers_){
					if(dkv.second && dkv.second->authState == PeerAuthState::Authenticated)
						SendEncrypted(*dkv.second, Channel::Events, dmgMsg.Buffer());
				}
			}
			if(scoreboardDirty){
				BroadcastScoreboard();
				StepMatchLifecycle(nowMs);
			}
		}

		// Ignite synchronized ground fire where the flamethrower stream hits ground/objects (throttled every 380 ms).
		if(ev.hasImpact && (shooter.lastFlameGroundFireMs == 0u || nowMs >= shooter.lastFlameGroundFireMs + 380u)){
			const float dx = ev.impactPos.x - ev.muzzlePos.x;
			const float dy = ev.impactPos.y - ev.muzzlePos.y;
			const float dz = ev.impactPos.z - ev.muzzlePos.z;
			if(dx * dx + dy * dy + dz * dz <= 7.8f * 7.8f){
				shooter.lastFlameGroundFireMs = nowMs;
				WorldEffectNotification fireEv{};
				fireEv.instigatorPlayerId = shooter.playerId;
				fireEv.kind = WorldEffectKind::Fire;
				fireEv.subType = 12u;
				fireEv.modelId = 0u;
				fireEv.position = ev.impactPos;
				fireEv.direction = { 0.0f, 0.0f, 1.0f };
				fireEv.magnitude = 1.25f;
				if(serverWorldEffectQueue_.size() < 128u)
					serverWorldEffectQueue_.push_back(fireEv);
				ServerBroadcastWorldEffect(fireEv);
			}
		}
		return;
	}

	// Authoritative lag-compensated rewind hitscan for GTA III firearms (Colt45..SniperRifle).
	// Melee and explosive projectiles use dedicated interaction/projectile paths.
	if(ev.weaponType < 2u || ev.weaponType > 7u)
		return;

	float baseRange = 55.0f;
	uint16_t baseDamage = 25u;
	uint8_t pelletCount = 1u;
	switch(ev.weaponType){
	case 2u: baseRange = 48.0f;  baseDamage = 25u; pelletCount = 1u; break; // Colt45
	case 3u: baseRange = 48.0f;  baseDamage = 20u; pelletCount = 1u; break; // Uzi
	case 4u: baseRange = 32.0f;  baseDamage = 20u; pelletCount = 6u; break; // Shotgun
	case 5u: baseRange = 75.0f;  baseDamage = 34u; pelletCount = 1u; break; // AK47
	case 6u: baseRange = 95.0f;  baseDamage = 38u; pelletCount = 1u; break; // M16
	case 7u: baseRange = 160.0f; baseDamage = 100u; pelletCount = 1u; break; // SniperRifle
	default: return;
	}

	const uint32_t minRewind = nowMs > kMaxLagCompRewindMs ? (nowMs - kMaxLagCompRewindMs) : 0u;
	const uint32_t evalTime = (ev.clientShotServerTimeMs != 0u)
		? std::clamp(ev.clientShotServerTimeMs, minRewind, nowMs)
		: nowMs;

	// Never allow rewound hits beyond a closer solid wall/world or player impact reported by the shooter.
	float rayMaxDist = baseRange;
	if(ev.hasImpact && (ev.hitKind == WEAPON_HIT_WORLD || ev.hitKind == WEAPON_HIT_PLAYER)){
		const float dx = ev.impactPos.x - ev.muzzlePos.x;
		const float dy = ev.impactPos.y - ev.muzzlePos.y;
		const float dz = ev.impactPos.z - ev.muzzlePos.z;
		const float clientImpactDist = std::sqrt(dx * dx + dy * dy + dz * dz);
		if(std::isfinite(clientImpactDist) && clientImpactDist > 0.25f)
			rayMaxDist = std::min(rayMaxDist, clientImpactDist + 0.45f);
	}

	const uint16_t ignoreShooterVeh =
		(shooter.hasSnapshot && shooter.latestSnap.inVehicle) ? shooter.latestSnap.vehicleNetId : kInvalidEntityId;

	struct RewoundHitAccum {
		NetEntityKind kind = NetEntityKind::AmbientPed;
		uint16_t totalDamage = 0;
		bool headshot = false;
	};
	std::unordered_map<uint16_t, RewoundHitAccum> hitAccums;
	float bestOverallDist = rayMaxDist;
	uint16_t bestOverallEntity = kInvalidEntityId;
	uint8_t bestOverallKind = ev.hitKind;
	Vec3 bestOverallPoint = ev.impactPos;

	for(uint8_t p = 0; p < pelletCount; ++p){
		const Vec3 rayDir = (pelletCount > 1u)
			? ComputeShotgunPelletDir(ev.aimDir, ev.spreadSeed, p)
			: ev.aimDir;
		float bestDist = rayMaxDist;
		uint16_t bestEntity = kInvalidEntityId;
		NetEntityKind bestKind = NetEntityKind::AmbientPed;
		bool bestHeadshot = false;
		uint16_t bestDmg = baseDamage;

		for(const auto &ekv : ownership_.Entities()){
			const ManagedNetEntity &ent = ekv.second;
			if(ent.destroyed)
				continue;
			if(ent.kind == NetEntityKind::AmbientPed){
				Vec3 pedPos = ent.position;
				auto bufIt = ambientPedSnapBuffers_.find(ent.entityId);
				if(bufIt != ambientPedSnapBuffers_.end()){
					NetAmbientPedSnapshot rewound{};
					if(bufIt->second.Sample(evalTime, rewound, /*interpDelayMs=*/0u)){
						if(rewound.health == 0u)
							continue;
						pedPos = rewound.position;
					}
				}
				const Vec3 headC{ pedPos.x, pedPos.y, pedPos.z + 0.62f };
				const Vec3 torsoC{ pedPos.x, pedPos.y, pedPos.z + 0.14f };
				const Vec3 legsC{ pedPos.x, pedPos.y, pedPos.z - 0.38f };
				float dHead = 0.0f, dTorso = 0.0f, dLegs = 0.0f;
				const bool hHead = RaySphereIntersect(ev.muzzlePos, rayDir, bestDist, headC, 0.27f, dHead);
				const bool hTorso = RaySphereIntersect(ev.muzzlePos, rayDir, bestDist, torsoC, 0.42f, dTorso);
				const bool hLegs = RaySphereIntersect(ev.muzzlePos, rayDir, bestDist, legsC, 0.38f, dLegs);
				if(!hHead && !hTorso && !hLegs)
					continue;
				float dMin = bestDist;
				bool isHead = false;
				if(hHead && dHead < dMin){ dMin = dHead; isHead = true; }
				if(hTorso && dTorso < dMin){ dMin = dTorso; isHead = false; }
				if(hLegs && dLegs < dMin){ dMin = dLegs; isHead = false; }
				if(hHead && dHead <= dMin + 0.18f)
					isHead = true;
				if(dMin < bestDist){
					bestDist = dMin;
					bestEntity = ent.entityId;
					bestKind = NetEntityKind::AmbientPed;
					bestHeadshot = isHead;
					bestDmg = isHead
						? static_cast<uint16_t>(std::min<uint32_t>(200u, static_cast<uint32_t>(baseDamage) * 3u))
						: baseDamage;
				}
			}else if(ent.kind == NetEntityKind::Vehicle){
				if(ent.entityId == ignoreShooterVeh)
					continue;
				Vec3 vehPos = ent.position;
				Quat vehRot{ 0.0f, 0.0f, 0.0f, 1.0f };
				auto bufIt = vehicleSnapBuffers_.find(ent.entityId);
				if(bufIt != vehicleSnapBuffers_.end()){
					NetVehicleSnapshot rewound{};
					if(bufIt->second.Sample(evalTime, rewound, /*interpDelayMs=*/0u)){
						if(rewound.health == 0u)
							continue;
						vehPos = rewound.position;
						vehRot = NormalizeQuat(rewound.orientation);
					}
				}
				// 3-sphere chassis volume along the vehicle's forward (+Y) axis covers full ~5 m sedans/vans/trucks.
				const float xx = vehRot.x * vehRot.x, zz = vehRot.z * vehRot.z;
				const float xy = vehRot.x * vehRot.y, yz = vehRot.y * vehRot.z;
				const float wx = vehRot.w * vehRot.x, wz = vehRot.w * vehRot.z;
				const Vec3 vFwd{ 2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx) };
				const Vec3 centers[3] = {
					{ vehPos.x, vehPos.y, vehPos.z + 0.15f },
					{ vehPos.x + vFwd.x * 1.45f, vehPos.y + vFwd.y * 1.45f, vehPos.z + vFwd.z * 1.45f + 0.15f },
					{ vehPos.x - vFwd.x * 1.45f, vehPos.y - vFwd.y * 1.45f, vehPos.z - vFwd.z * 1.45f + 0.15f }
				};
				float dCar = bestDist;
				bool hitCar = false;
				for(int s = 0; s < 3; ++s){
					float ds = 0.0f;
					if(RaySphereIntersect(ev.muzzlePos, rayDir, dCar, centers[s], 1.75f, ds) && ds < dCar){
						dCar = ds;
						hitCar = true;
					}
				}
				if(hitCar && dCar < bestDist){
					bestDist = dCar;
					bestEntity = ent.entityId;
					bestKind = NetEntityKind::Vehicle;
					bestHeadshot = false;
					bestDmg = static_cast<uint16_t>(std::min<uint32_t>(260u, static_cast<uint32_t>(baseDamage) * 2u));
				}
			}
		}

		if(bestEntity != kInvalidEntityId){
			auto &acc = hitAccums[bestEntity];
			acc.kind = bestKind;
			acc.totalDamage = static_cast<uint16_t>(std::min<uint32_t>(1000u, static_cast<uint32_t>(acc.totalDamage) + bestDmg));
			acc.headshot = acc.headshot || bestHeadshot;
			if(bestDist < bestOverallDist){
				bestOverallDist = bestDist;
				bestOverallEntity = bestEntity;
				bestOverallKind = (bestKind == NetEntityKind::AmbientPed) ? WEAPON_HIT_PED : WEAPON_HIT_VEHICLE;
				bestOverallPoint = {
					ev.muzzlePos.x + rayDir.x * bestDist,
					ev.muzzlePos.y + rayDir.y * bestDist,
					ev.muzzlePos.z + rayDir.z * bestDist
				};
			}
		}
	}

	if(bestOverallEntity != kInvalidEntityId){
		ev.hasImpact = true;
		ev.impactPos = bestOverallPoint;
		ev.hitKind = bestOverallKind;
		ev.hitEntityId = bestOverallEntity;
	}

	for(const auto &hkv : hitAccums){
		const uint16_t eid = hkv.first;
		const RewoundHitAccum &acc = hkv.second;
		if(acc.totalDamage == 0u)
			continue;
		ServerApplyWorldEntityDamage(eid, acc.totalDamage, ev.weaponType, shooter.playerId, nowMs);
		tempPromotedUntilMs_[eid] = nowMs + 5000u;
		if(acc.kind == NetEntityKind::AmbientPed){
			EntityInteractionNotification inter{};
			inter.entityId = eid;
			inter.instigatorPlayerId = shooter.playerId;
			inter.kind = EntityInteractionKind::BulletHit;
			inter.sourcePos = ev.muzzlePos;
			inter.impulseDir = ev.aimDir;
			inter.intensity = static_cast<float>(acc.totalDamage);
			if(serverEntityInteractionQueue_.size() < 256u)
				serverEntityInteractionQueue_.push_back(inter);
		}
	}
}

// ===========================================================================
// NetClientSession
// ===========================================================================

NetClientSession::NetClientSession(SessionManifest clientManifest,
                                   std::string playerName,
                                   std::unique_ptr<INetTransport> transport,
                                   uint64_t deterministicCryptoSeed)
	: clientManifest_(clientManifest),
	  playerName_(std::move(playerName)),
	  transport_(std::move(transport)),
	  deterministicSeed_(deterministicCryptoSeed)
{
	uint8_t keySeed[32]{};
	FillSecureRandom(keySeed, sizeof(keySeed), deterministicSeed_);
	crypto_.GenerateKeyPairFromSeed(keySeed);
	FillSecureRandom(clientNonce_.data(), clientNonce_.size(),
		deterministicSeed_ ? (deterministicSeed_ ^ 0x5555u) : 0u);
}

NetClientSession::~NetClientSession()
{
	Disconnect();
}

bool NetClientSession::Connect(const std::string &host, uint16_t port)
{
	if(!transport_)
		return false;
	state_ = State::Connecting;
	rejectReason_ = RejectReason::None;
	connectedServerKeyFingerprint_ = 0u;
	lastServerRecvMs_ = 0;
	connectStartMs_ = 0;
	everConnected_ = false;
	unexpectedDisconnect_ = false;
	hasReceivedCoopMissionState_ = false;
	if(!transport_->ConnectClient(host, port)){
		state_ = State::Disconnected;
		return false;
	}
	return true;
}

void NetClientSession::Disconnect()
{
	if(transport_ && serverPeer_ != kInvalidPeerHandle)
		transport_->Disconnect(serverPeer_);
	if(transport_)
		transport_->Shutdown();
	serverPeer_ = kInvalidPeerHandle;
	state_ = State::Disconnected;
	connectedServerKeyFingerprint_ = 0u;
	hasServerClock_ = false;
	serverClockOffsetMs_ = 0;
	hasWorldEnv_ = false;
	worldEnvSeq_ = 0;
	hasObjectiveState_ = false;
	localTeamChanged_ = false;
	pendingWorldEffects_.clear();
	pendingProjectiles_.clear();
	pendingTempClaims_.clear();
	pendingAssignedIds_.clear();
	pendingAdopts_.clear();
	pendingCustodies_.clear();
	pendingCarPromotions_.clear();
	pendingPedSpeeches_.clear();
	pendingResprays_.clear();
	pendingVehicleRadios_.clear();
	pendingVehicleBombs_.clear();
	pendingGarageDoors_.clear();
	pendingPickups_.clear();
	pendingPlayerHealths_.clear();
	pendingPoliceHeliDamages_.clear();
	coopActivityState_ = {};
	hasReceivedCoopMissionState_ = false;
}

void NetClientSession::ClearTransientWorldStateForCoopReload()
{
	knownEntities_.clear();
	remoteVehicles_.clear();
	remoteAmbientPeds_.clear();
	localVehicleId_ = kInvalidEntityId;
	localVehicleSeat_ = 7u;
	effectiveWantedStars_ = 0u;
	pendingWorldEffects_.clear();
	pendingProjectiles_.clear();
	pendingTempClaims_.clear();
	pendingAssignedIds_.clear();
	pendingAdopts_.clear();
	pendingCustodies_.clear();
	pendingCarPromotions_.clear();
	pendingPedSpeeches_.clear();
	pendingResprays_.clear();
	pendingVehicleRadios_.clear();
	pendingVehicleBombs_.clear();
	pendingGarageDoors_.clear();
	pendingPickups_.clear();
	pendingCoopCutscenes_.clear();
	pendingCoopTriggers_.clear();
	storyCoopBlips_ = {};
	storyCoopScriptedCam_ = {};
	storyCoopDowned_.clear();
	storyCoopTeamWiped_ = false;
}

void NetClientSession::UpdateServerClock(uint32_t serverTimeMs, uint32_t localNowMs, bool hardReset)
{
	const int64_t sampleOffset = static_cast<int64_t>(serverTimeMs) - static_cast<int64_t>(localNowMs);
	if(!hasServerClock_ || hardReset){
		serverClockOffsetMs_ = sampleOffset;
		hasServerClock_ = true;
		return;
	}
	const int64_t err = sampleOffset - serverClockOffsetMs_;
	if(err > 750 || err < -750){
		serverClockOffsetMs_ = sampleOffset;
	}else{
		const int64_t step = (err >= 0) ? ((err + 4) / 8) : ((err - 4) / 8);
		serverClockOffsetMs_ += step;
	}
}

uint32_t NetClientSession::EstimatedServerTimeMs(uint32_t localNowMs) const
{
	if(!hasServerClock_)
		return localNowMs;
	const int64_t est = static_cast<int64_t>(localNowMs) + serverClockOffsetMs_;
	return est > 0 ? static_cast<uint32_t>(est) : 0u;
}

void NetClientSession::Step(uint32_t nowMs)
{
	if(!transport_)
		return;
	std::vector<TransportEvent> events;
	transport_->Poll(nowMs, events);
	for(const auto &ev : events)
		HandleEvent(ev, nowMs);

	if(state_ == State::Connected){
		if(lastServerRecvMs_ == 0u)
			lastServerRecvMs_ = nowMs;
		else if(nowMs >= lastServerRecvMs_ && (nowMs - lastServerRecvMs_) >= kServerResponseTimeoutMs){
			std::fprintf(stderr, "[NetClient] Disconnecting '%s': server response timeout (%u ms)\n",
				playerName_.c_str(), unsigned(nowMs - lastServerRecvMs_));
			unexpectedDisconnect_ = true;
			Disconnect();
		}
	}else if(state_ == State::Connecting || state_ == State::Handshaking){
		if(connectStartMs_ == 0u)
			connectStartMs_ = nowMs;
		else if(nowMs >= connectStartMs_ && (nowMs - connectStartMs_) >= kServerResponseTimeoutMs){
			std::fprintf(stderr, "[NetClient] Disconnecting '%s': handshake timeout (%u ms, state=%d)\n",
				playerName_.c_str(), unsigned(nowMs - connectStartMs_), int(state_));
			unexpectedDisconnect_ = true;
			Disconnect();
		}
	}
	if(transport_)
		transport_->Flush();
}

void NetClientSession::HandleEvent(const TransportEvent &ev, uint32_t nowMs)
{
	if(ev.type == TransportEvent::Type::Connected){
		serverPeer_ = ev.peer;
		state_ = State::Handshaking;

		ByteWriter hello(64);
		hello.WriteU32(kProtocolMagic);
		hello.WriteU8(static_cast<uint8_t>(PacketType::ClientHello));
		hello.WriteU16(clientManifest_.protocolVersion);
		hello.WriteBytes(crypto_.PublicKey().data(), 32);
		hello.WriteBytes(clientNonce_.data(), 16);
		transport_->Send(serverPeer_, Channel::Control, hello.Buffer().data(), hello.Size());
		return;
	}

	if(ev.type == TransportEvent::Type::Disconnected){
		if(everConnected_ && state_ != State::Rejected){
			std::fprintf(stderr, "[NetClient] Transport disconnected '%s' (state=%d)\n",
				playerName_.c_str(), int(state_));
			unexpectedDisconnect_ = true;
		}
		if(state_ != State::Rejected)
			state_ = State::Disconnected;
		serverPeer_ = kInvalidPeerHandle;
		return;
	}

	if(ev.type == TransportEvent::Type::Packet){
		if(state_ == State::Handshaking && !crypto_.IsReady()){
			ByteReader r(ev.payload.data(), ev.payload.size());
			uint32_t magic = 0;
			uint8_t ptype = 0;
			if(!r.ReadU32(magic) || magic != kProtocolMagic || !r.ReadU8(ptype))
				return;
			if(ptype == static_cast<uint8_t>(PacketType::ServerReject)){
				uint8_t reason = 0;
				if(r.ReadU8(reason))
					rejectReason_ = static_cast<RejectReason>(reason);
				state_ = State::Rejected;
				return;
			}
			if(ptype != static_cast<uint8_t>(PacketType::ServerChallenge))
				return;
			uint8_t serverPub[32]{};
			uint8_t serverNonce[16]{};
			if(!r.ReadBytes(serverPub, 32) || !r.ReadBytes(serverNonce, 16) ||
			   !serverManifest_.Deserialize(r))
				return;
			const uint64_t srvFp = ComputeServerKeyFingerprint(serverPub);
			if(expectedServerKeyFingerprint_ != 0u && srvFp != expectedServerKeyFingerprint_){
				std::fprintf(stderr,
					"[NetClient] Server public-key fingerprint mismatch (expected=%016llX got=%016llX) - aborting before auth!\n",
					static_cast<unsigned long long>(expectedServerKeyFingerprint_),
					static_cast<unsigned long long>(srvFp));
				rejectReason_ = RejectReason::CryptoAuthFailed;
				state_ = State::Rejected;
				if(transport_ && serverPeer_ != kInvalidPeerHandle)
					transport_->Disconnect(serverPeer_);
				serverPeer_ = kInvalidPeerHandle;
				return;
			}
			connectedServerKeyFingerprint_ = srvFp;
			if(!crypto_.DeriveSessionKeys(/*isServer=*/false, serverPub,
			                              clientNonce_.data(), serverNonce))
				return;

			ByteWriter auth(132);
			auth.WriteU8(static_cast<uint8_t>(PacketType::ClientAuth));
			clientManifest_.Serialize(auth);
			auth.WriteString(playerName_, 32);
			auth.WriteString(lobbyPassword_, 32);
			SendEncrypted(Channel::Control, auth.Buffer());
			return;
		}

		// Plaintext ServerReject can arrive before ServerWelcome on manifest failure.
		if(state_ == State::Handshaking && ev.payload.size() >= 6){
			ByteReader check(ev.payload.data(), ev.payload.size());
			uint32_t magic = 0;
			uint8_t ptype = 0, reason = 0;
			if(check.ReadU32(magic) && magic == kProtocolMagic &&
			   check.ReadU8(ptype) && ptype == static_cast<uint8_t>(PacketType::ServerReject) &&
			   check.ReadU8(reason)){
				rejectReason_ = static_cast<RejectReason>(reason);
				state_ = State::Rejected;
				return;
			}
		}

		std::vector<uint8_t> plain;
		if(!crypto_.OpenPacket(ev.payload.data(), ev.payload.size(),
		                       static_cast<uint8_t>(ev.channel), plain))
			return;

		ByteReader r(plain.data(), plain.size());
		uint8_t ptypeRaw = 0;
		if(!r.ReadU8(ptypeRaw))
			return;
		lastServerRecvMs_ = nowMs;
		switch(static_cast<PacketType>(ptypeRaw)){
		case PacketType::Disconnect: {
			uint8_t reasonRaw = 0u;
			if(r.Remaining() >= 1u && r.ReadU8(reasonRaw) && reasonRaw != 0u)
				rejectReason_ = static_cast<RejectReason>(reasonRaw);
			std::fprintf(stderr, "[NetClient] Received server Disconnect for '%s' (reason=%s)\n",
				playerName_.c_str(), RejectReasonName(rejectReason_));
			if(everConnected_)
				unexpectedDisconnect_ = true;
			Disconnect();
			break;
		}
		case PacketType::ServerKeepalive: {
			uint32_t srvNow = 0;
			if(r.ReadU32(srvNow))
				UpdateServerClock(srvNow, nowMs, false);
			break;
		}
		case PacketType::ServerWelcome: {
			uint32_t serverNowMs = 0;
			if(!r.ReadU8(localPlayerId_) || !r.ReadU8(localTeamId_) ||
			   !r.ReadU32(serverNowMs) || !r.ReadString(serverRoomCode_, 16) ||
			   !serverManifest_.Deserialize(r))
				return;
			UpdateServerClock(serverNowMs, nowMs, /*hardReset=*/true);
			everConnected_ = true;
			lastServerRecvMs_ = nowMs;
			state_ = State::Connected;
			break;
		}
		case PacketType::VrRigSnapshot: {
			uint32_t snapServerTimeMs = 0;
			NetVrRigSnapshot snap{};
			if(!r.ReadU32(snapServerTimeMs) || !snap.Decode(r))
				return;
			UpdateServerClock(snapServerTimeMs, nowMs, false);
			remoteRigs_[snap.playerId].Push(snapServerTimeMs, snap);
			break;
		}
		case PacketType::WeaponFireEvent: {
			WeaponFireNotification ev{};
			uint8_t flags = 0;
			if(!r.ReadU8(ev.shooterPlayerId) || !r.ReadU16(ev.shooterEntityId) || !r.ReadU8(ev.weaponType) ||
			   !r.ReadU8(ev.handIndex) || !r.ReadU8(flags) ||
			   !r.ReadU16(ev.shotSeq) || !r.ReadU32(ev.clientShotServerTimeMs) ||
			   !r.ReadU16(ev.spreadSeed) || !r.ReadU8(ev.hitKind) || !r.ReadU16(ev.hitEntityId) ||
			   !r.ReadF32(ev.muzzlePos.x) || !r.ReadF32(ev.muzzlePos.y) || !r.ReadF32(ev.muzzlePos.z) ||
			   !r.ReadF32(ev.aimDir.x) || !r.ReadF32(ev.aimDir.y) || !r.ReadF32(ev.aimDir.z) ||
			   !r.ReadF32(ev.impactPos.x) || !r.ReadF32(ev.impactPos.y) || !r.ReadF32(ev.impactPos.z))
				return;
			ev.hasImpact = (flags & 1u) != 0u;
			if(ev.hitKind > WEAPON_HIT_PLAYER)
				ev.hitKind = WEAPON_HIT_WORLD;
			if(pendingWeaponFires_.size() < 128u)
				pendingWeaponFires_.push_back(ev);
			break;
		}
		case PacketType::DamageAppliedEvent: {
			DamageOutcome d{};
			uint8_t flags = 0;
			if(!r.ReadU8(d.shooterId) || !r.ReadU8(d.targetId) ||
			   !r.ReadU8(d.damageApplied) || !r.ReadU8(d.remainingHealth) ||
			   !r.ReadU8(flags) ||
			   !r.ReadF32(d.respawnPos.x) || !r.ReadF32(d.respawnPos.y) || !r.ReadF32(d.respawnPos.z))
				return;
			if(r.Remaining() >= 1u)
				r.ReadU8(d.remainingArmour);
			d.accepted = true;
			d.headshot = (flags & 1u) != 0;
			d.killed = (flags & 2u) != 0;
			damageEvents_.push_back(d);
			break;
		}
		case PacketType::MatchScoreUpdate: {
			uint8_t count = 0;
			if(!r.ReadU8(count)) return;
			scoreboard_.clear();
			for(uint8_t i = 0; i < count; ++i){
				PlayerScoreEntry row{};
				if(!r.ReadU8(row.playerId) || !r.ReadU8(row.teamId) ||
				   !r.ReadU16(row.kills) || !r.ReadU16(row.deaths) ||
				   !r.ReadU32(row.score) || !r.ReadString(row.name, 32))
					break;
				scoreboard_.push_back(std::move(row));
			}
			// Drop stale remote rig buffers for players no longer in the authoritative scoreboard.
			for(auto it = remoteRigs_.begin(); it != remoteRigs_.end(); ){
				bool stillConnected = false;
				for(const auto &se : scoreboard_){
					if(se.playerId == it->first){
						stillConnected = true;
						break;
					}
				}
				if(!stillConnected)
					it = remoteRigs_.erase(it);
				else
					++it;
			}
			break;
		}
		case PacketType::EntitySpawn: {
			ManagedNetEntity e{};
			uint8_t kindRaw = 0, tierRaw = 0, metaFlags = 0;
			if(!r.ReadU16(e.entityId) || !r.ReadU8(kindRaw) || !r.ReadU16(e.modelId) ||
			   !r.ReadU8(e.ownerPlayerId) || !r.ReadU16(e.leaseEpoch) || !r.ReadU8(tierRaw) ||
			   !r.ReadF32(e.position.x) || !r.ReadF32(e.position.y) || !r.ReadF32(e.position.z) ||
			   !r.ReadU8(e.colour1) || !r.ReadU8(e.colour2) || !r.ReadI8(e.extra0) || !r.ReadI8(e.extra1) ||
			   !r.ReadU8(e.pedType) || !r.ReadU8(e.custodianPlayerId) || !r.ReadU8(metaFlags) ||
			   !r.ReadU16(e.health) || !r.ReadU16(e.deathAnimId))
				return;
			e.kind = static_cast<NetEntityKind>(kindRaw);
			e.tier = static_cast<OwnershipTier>(tierRaw);
			e.isSessionVehicle = (metaFlags & 1u) != 0u;
			e.destroyed = (metaFlags & 2u) != 0u;
			e.isMissionEntity = (metaFlags & 4u) != 0u || (e.tier == OwnershipTier::MissionAuthoritative);
			knownEntities_[e.entityId] = e;
			break;
		}
		case PacketType::EntityDespawn: {
			uint16_t entityId = kInvalidEntityId;
			if(!r.ReadU16(entityId)) return;
			knownEntities_.erase(entityId);
			remoteVehicles_.erase(entityId);
			remoteAmbientPeds_.erase(entityId);
			if(localVehicleId_ == entityId){
				localVehicleId_ = kInvalidEntityId;
				localVehicleSeat_ = 7;
			}
			break;
		}
		case PacketType::LeaseUpdate: {
			uint16_t entityId = kInvalidEntityId, newEpoch = 0;
			uint8_t newOwner = kInvalidPlayerId, tierRaw = 0;
			if(!r.ReadU16(entityId) || !r.ReadU8(newOwner) || !r.ReadU16(newEpoch) || !r.ReadU8(tierRaw))
				return;
			auto it = knownEntities_.find(entityId);
			if(it != knownEntities_.end()){
				it->second.ownerPlayerId = newOwner;
				it->second.leaseEpoch = newEpoch;
				it->second.tier = static_cast<OwnershipTier>(tierRaw);
			}
			break;
		}
		case PacketType::VehicleSnapshot: {
			uint32_t snapTimeMs = 0;
			NetVehicleSnapshot snap{};
			if(!r.ReadU32(snapTimeMs) || !snap.Decode(r))
				return;
			UpdateServerClock(snapTimeMs, nowMs, false);
			remoteVehicles_[snap.entityId].Push(snapTimeMs, snap);
			auto it = knownEntities_.find(snap.entityId);
			if(it != knownEntities_.end()){
				it->second.position = snap.position;
				it->second.leaseEpoch = snap.leaseEpoch;
			}
			break;
		}
		case PacketType::AmbientBatchSnapshot: {
			uint32_t batchServerTimeMs = 0;
			uint8_t pedCount = 0, vehCount = 0;
			if(!r.ReadU32(batchServerTimeMs) || !r.ReadU8(pedCount) || !r.ReadU8(vehCount))
				return;
			UpdateServerClock(batchServerTimeMs, nowMs, false);
			for(uint8_t i = 0; i < pedCount; ++i){
				NetAmbientPedSnapshot ps{};
				if(!ps.Decode(r)) return;
				remoteAmbientPeds_[ps.entityId].Push(batchServerTimeMs, ps);
				auto it = knownEntities_.find(ps.entityId);
				if(it != knownEntities_.end())
					it->second.position = ps.position;
			}
			for(uint8_t i = 0; i < vehCount; ++i){
				NetVehicleSnapshot vs{};
				if(!vs.Decode(r)) return;
				remoteVehicles_[vs.entityId].Push(batchServerTimeMs, vs);
				auto it = knownEntities_.find(vs.entityId);
				if(it != knownEntities_.end())
					it->second.position = vs.position;
			}
			break;
		}
		case PacketType::SeatClaimResult: {
			SeatTransitionEvent ev{};
			uint8_t grantedRaw = 0;
			if(!r.ReadU16(ev.vehicleId) || !r.ReadU8(ev.claimantPlayerId) ||
			   !r.ReadU8(grantedRaw) || !r.ReadU8(ev.assignedSeat) ||
			   !r.ReadU8(ev.ejectedPlayerId) || !r.ReadU16(ev.newLeaseEpoch))
				return;
			ev.granted = (grantedRaw != 0);
			seatEvents_.push_back(ev);

			auto eIt = knownEntities_.find(ev.vehicleId);
			if(ev.granted && eIt != knownEntities_.end()){
				auto &ent = eIt->second;
				ent.leaseEpoch = ev.newLeaseEpoch;
				for(uint8_t s = 0; s < 4; ++s){
					if(ent.seatOccupants[s] == ev.claimantPlayerId)
						ent.seatOccupants[s] = kInvalidPlayerId;
				}
				if(ev.assignedSeat < 4){
					if(ev.claimantPlayerId == kServerWorldOwnerId){
						ent.seatOccupants[ev.assignedSeat] = kInvalidPlayerId;
						ent.tier = OwnershipTier::CruiseOwned;
						if(ev.assignedSeat == 0)
							ent.ownerPlayerId = kServerWorldOwnerId;
					}else{
						ent.seatOccupants[ev.assignedSeat] = ev.claimantPlayerId;
						ent.tier = OwnershipTier::PromotedActive;
						if(ev.assignedSeat == 0)
							ent.ownerPlayerId = ev.claimantPlayerId;
					}
				}
			}

			if(ev.granted && ev.claimantPlayerId == localPlayerId_){
				if(ev.assignedSeat < 4){
					localVehicleId_ = ev.vehicleId;
					localVehicleSeat_ = ev.assignedSeat;
				}else{
					localVehicleId_ = kInvalidEntityId;
					localVehicleSeat_ = 7;
				}
			}
			if(ev.granted && ev.ejectedPlayerId == localPlayerId_){
				localVehicleId_ = kInvalidEntityId;
				localVehicleSeat_ = 7;
				pendingEjects_.push_back(ev);
			}
			break;
		}
		case PacketType::WantedLevelUpdate: {
			uint8_t sourcePid = kInvalidPlayerId, stars = 0, shared = 0;
			if(!r.ReadU8(sourcePid) || !r.ReadU8(stars) || !r.ReadU8(shared))
				return;
			if(shared != 0 || sourcePid == localPlayerId_)
				effectiveWantedStars_ = std::min<uint8_t>(6u, stars);
			break;
		}
		case PacketType::PoliceHeliUpdate: {
			NetPoliceHeliState hs{};
			if(!hs.Decode(r))
				return;
			const uint8_t slot = (hs.heliSlot < kMaxPoliceHeliSlots) ? hs.heliSlot : 0u;
			policeHeliStates_[slot] = hs;
			hasPoliceHeliState_[slot] = true;
			policeHeliLastUpdateMs_[slot] = nowMs;
			break;
		}
		case PacketType::PoliceHeliDamage: {
			PoliceHeliDamageEvent hd{};
			if(!r.ReadU8(hd.attackerPlayerId) || !r.ReadU16(hd.heliId) ||
			   !r.ReadU16(hd.damageAmount) || !r.ReadU8(hd.weaponType))
				return;
			if(pendingPoliceHeliDamages_.size() < 64u)
				pendingPoliceHeliDamages_.push_back(hd);
			break;
		}
		case PacketType::WaveStateUpdate: {
			WaveState ws{};
			if(!ws.Decode(r)) return;
			waveState_ = ws;
			break;
		}
		case PacketType::ObjectiveStateUpdate: {
			ObjectiveStateSnapshot os{};
			if(!os.Decode(r)) return;
			objectiveState_ = std::move(os);
			hasObjectiveState_ = true;
			break;
		}
		case PacketType::MatchLifecycleUpdate: {
			MatchLifecycleState ms{};
			if(!ms.Decode(r)) return;
			matchState_ = ms;
			break;
		}
		case PacketType::MapVoteUpdate: {
			MapVoteState mv{};
			if(!mv.Decode(r)) return;
			mapVoteState_ = mv;
			if(mv.appliedRotation){
				serverManifest_.mode = mv.appliedMode;
				serverManifest_.arena = mv.appliedArena;
				++mapVoteRotationSeq_;
			}
			break;
		}
		case PacketType::TeamAssignmentUpdate: {
			uint8_t pid = kInvalidPlayerId, newTeam = 0;
			if(!r.ReadU8(pid) || !r.ReadU8(newTeam)) return;
			if(pid == localPlayerId_ && localTeamId_ != newTeam){
				localTeamId_ = newTeam;
				localTeamChanged_ = true;
			}
			for(auto &row : scoreboard_){
				if(row.playerId == pid)
					row.teamId = newTeam;
			}
			break;
		}
		case PacketType::Ping3dEvent: {
			Ping3dNotification pn{};
			if(!r.ReadU8(pn.senderPlayerId) || !r.ReadU8(pn.senderTeamId) || !r.ReadU8(pn.pingKind) ||
			   !r.ReadF32(pn.worldPos.x) || !r.ReadF32(pn.worldPos.y) || !r.ReadF32(pn.worldPos.z) ||
			   !r.ReadU32(pn.serverTimeMs))
				return;
			if(pendingPings_.size() < 32u)
				pendingPings_.push_back(pn);
			break;
		}
		case PacketType::VoiceFrame: {
			VoiceWirePacket vp{};
			if(!vp.Decode(r)) return;
			if(pendingVoice_.size() < 64u)
				pendingVoice_.push_back(std::move(vp));
			break;
		}
		case PacketType::WorldEntityDamage: {
			WorldEntityDamageEvent ev{};
			uint8_t destRaw = 0;
			if(!r.ReadU16(ev.entityId) || !r.ReadU16(ev.remainingHealth) ||
			   !r.ReadU8(ev.attackerPlayerId) || !r.ReadU8(ev.weaponType) || !r.ReadU8(destRaw))
				return;
			ev.destroyed = (destRaw != 0);
			auto it = knownEntities_.find(ev.entityId);
			if(it != knownEntities_.end()){
				it->second.health = ev.remainingHealth;
				it->second.destroyed = ev.destroyed;
			}
			if(!ev.destroyed && ev.remainingHealth > 0u){
				// Drop any stale pre-revive health==0 snapshots so the freshly revived ped
				// is never re-killed before the owner's next alive snapshot arrives.
				remoteAmbientPeds_.erase(ev.entityId);
			}
			if(pendingEntityDamages_.size() < 128u)
				pendingEntityDamages_.push_back(ev);
			break;
		}
		case PacketType::EntityInteractionEvent: {
			EntityInteractionNotification ev{};
			uint8_t kindRaw = 0;
			if(!r.ReadU16(ev.entityId) || !r.ReadU8(ev.instigatorPlayerId) || !r.ReadU8(kindRaw) ||
			   !r.ReadF32(ev.sourcePos.x) || !r.ReadF32(ev.sourcePos.y) || !r.ReadF32(ev.sourcePos.z) ||
			   !r.ReadF32(ev.impulseDir.x) || !r.ReadF32(ev.impulseDir.y) || !r.ReadF32(ev.impulseDir.z) ||
			   !r.ReadF32(ev.intensity))
				return;
			if(kindRaw > static_cast<uint8_t>(EntityInteractionKind::VehicleRam))
				return;
			ev.kind = static_cast<EntityInteractionKind>(kindRaw);
			if(pendingEntityInteractions_.size() < 128u)
				pendingEntityInteractions_.push_back(ev);
			break;
		}
		case PacketType::WorldEnvironmentSync: {
			NetWorldEnvironmentSnapshot env{};
			if(!env.Decode(r))
				return;
			UpdateServerClock(env.serverTimeMs, nowMs, false);
			worldEnv_ = env;
			hasWorldEnv_ = true;
			++worldEnvSeq_;
			break;
		}
		case PacketType::WorldEffectEvent: {
			WorldEffectNotification ev{};
			if(!ev.Decode(r))
				return;
			if(pendingWorldEffects_.size() < 128u)
				pendingWorldEffects_.push_back(ev);
			break;
		}
		case PacketType::ProjectileEvent: {
			NetProjectileEvent pev{};
			if(!pev.Decode(r))
				return;
			if(pendingProjectiles_.size() < 128u)
				pendingProjectiles_.push_back(pev);
			break;
		}
		case PacketType::EntityAssignNetId: {
			EntityAssignNetIdEvent ev{};
			if(!r.ReadU32(ev.tempId) || !r.ReadU16(ev.entityId) || !r.ReadU16(ev.leaseEpoch))
				return;
			auto tcIt = pendingTempClaims_.find(ev.tempId);
			if(tcIt != pendingTempClaims_.end()){
				ManagedNetEntity owned = tcIt->second;
				owned.entityId = ev.entityId;
				owned.ownerPlayerId = localPlayerId_;
				owned.leaseEpoch = ev.leaseEpoch;
				knownEntities_[ev.entityId] = owned;
				pendingTempClaims_.erase(tcIt);
			}
			if(pendingAssignedIds_.size() < 256u)
				pendingAssignedIds_.push_back(ev);
			break;
		}
		case PacketType::EntityAdopt: {
			EntityAdoptEvent ev{};
			uint8_t pursuit = 0;
			if(!r.ReadU16(ev.entityId) || !r.ReadU8(ev.newOwnerPlayerId) ||
			   !r.ReadU16(ev.newLeaseEpoch) || !r.ReadU8(pursuit))
				return;
			ev.pursuitHandover = (pursuit != 0u);
			auto it = knownEntities_.find(ev.entityId);
			if(it != knownEntities_.end()){
				it->second.ownerPlayerId = ev.newOwnerPlayerId;
				it->second.leaseEpoch = ev.newLeaseEpoch;
			}
			if(pendingAdopts_.size() < 256u)
				pendingAdopts_.push_back(ev);
			break;
		}
		case PacketType::VehicleCustody: {
			VehicleCustodyEvent ev{};
			if(!r.ReadU16(ev.vehicleId) || !r.ReadU8(ev.custodianPlayerId) || !r.ReadU16(ev.leaseEpoch))
				return;
			auto it = knownEntities_.find(ev.vehicleId);
			if(it != knownEntities_.end()){
				it->second.custodianPlayerId = ev.custodianPlayerId;
				it->second.leaseEpoch = ev.leaseEpoch;
				if(ev.custodianPlayerId != kInvalidPlayerId)
					it->second.ownerPlayerId = ev.custodianPlayerId;
			}
			if(pendingCustodies_.size() < 128u)
				pendingCustodies_.push_back(ev);
			break;
		}
		case PacketType::CarPromoted: {
			CarPromotedEvent ev{};
			if(!r.ReadU16(ev.vehicleId) || !r.ReadU8(ev.driverPlayerId) || !r.ReadU16(ev.newLeaseEpoch))
				return;
			auto it = knownEntities_.find(ev.vehicleId);
			if(it != knownEntities_.end()){
				it->second.isSessionVehicle = true;
				it->second.custodianPlayerId = kInvalidPlayerId;
				it->second.ownerPlayerId = ev.driverPlayerId;
				it->second.leaseEpoch = ev.newLeaseEpoch;
				it->second.tier = OwnershipTier::PromotedActive;
			}
			if(pendingCarPromotions_.size() < 128u)
				pendingCarPromotions_.push_back(ev);
			break;
		}
		case PacketType::PedSpeechEvent: {
			PedSpeechNotification ev{};
			if(!r.ReadU8(ev.speakerPlayerId) || !r.ReadU16(ev.entityId) || !r.ReadU16(ev.soundId))
				return;
			if(pendingPedSpeeches_.size() < 128u)
				pendingPedSpeeches_.push_back(ev);
			break;
		}
		case PacketType::ResprayEvent: {
			ResprayNotification ev{};
			if(!r.ReadU8(ev.payerPlayerId) || !r.ReadU16(ev.vehicleId) ||
			   !r.ReadU8(ev.colour1) || !r.ReadU8(ev.colour2))
				return;
			auto it = knownEntities_.find(ev.vehicleId);
			if(it != knownEntities_.end()){
				it->second.colour1 = ev.colour1;
				it->second.colour2 = ev.colour2;
				it->second.health = 1000u;
			}
			if(pendingResprays_.size() < 64u)
				pendingResprays_.push_back(ev);
			break;
		}
		case PacketType::PickupTakenEvent: {
			PickupTakenNotification ev{};
			uint8_t kindRaw = 0;
			if(!r.ReadU8(ev.collectorPlayerId) || !r.ReadU8(kindRaw) || !r.ReadU8(ev.pickupId) ||
			   !r.ReadF32(ev.position.x) || !r.ReadF32(ev.position.y) || !r.ReadF32(ev.position.z))
				return;
			if(r.Remaining() >= 4){
				(void)r.ReadU16(ev.modelIndex);
				(void)r.ReadU16(ev.quantity);
			}
			ev.kind = static_cast<SharedPickupKind>(std::min<uint8_t>(kindRaw, 5u));
			if(pendingPickups_.size() < 64u)
				pendingPickups_.push_back(ev);
			break;
		}
		case PacketType::PlayerHealthSync: {
			PlayerHealthNotification ev{};
			uint8_t flags = 0;
			if(!r.ReadU8(ev.playerId) || !r.ReadU8(ev.health) || !r.ReadU8(ev.armour) ||
			   !r.ReadU8(flags) || !r.ReadU16(ev.deathAnimId) || !r.ReadU8(ev.shieldRemainingSec))
				return;
			ev.alive = (flags & 1u) != 0u;
			ev.invulnerable = (flags & 2u) != 0u;
			ev.spawnProtected = ((flags & 4u) != 0u) && (ev.shieldRemainingSec > 0u);
			if(pendingPlayerHealths_.size() < 64u)
				pendingPlayerHealths_.push_back(ev);
			break;
		}
		case PacketType::PlayerAvatarSync: {
			uint8_t pid = kInvalidPlayerId;
			uint16_t avatarId = 0u;
			if(!r.ReadU8(pid) || !r.ReadU16(avatarId))
				return;
			playerAvatars_[pid] = avatarId;
			break;
		}
		case PacketType::VehicleRadioSync: {
			VehicleRadioNotification ev{};
			if(!r.ReadU8(ev.driverPlayerId) || !r.ReadU16(ev.vehicleId) || !r.ReadU8(ev.radioStation))
				return;
			if(r.Remaining() >= 12){
				(void)r.ReadU32(ev.trackPosMs);
				(void)r.ReadU32(ev.sentServerTimeMs);
				(void)r.ReadU32(ev.customTrackHash);
			}
			if(pendingVehicleRadios_.size() < 32u)
				pendingVehicleRadios_.push_back(ev);
			break;
		}
		case PacketType::VehicleBombSync: {
			VehicleBombNotification ev{};
			uint8_t flags = 0u;
			if(!r.ReadU8(ev.instigatorPlayerId) || !r.ReadU16(ev.vehicleId) ||
			   !r.ReadU8(ev.bombType) || !r.ReadU8(flags))
				return;
			ev.detonating = (flags & 1u) != 0u;
			if(pendingVehicleBombs_.size() < 32u)
				pendingVehicleBombs_.push_back(ev);
			break;
		}
		case PacketType::GarageDoorSync: {
			GarageDoorNotification ev{};
			if(!r.ReadU8(ev.instigatorPlayerId) || !r.ReadU8(ev.garageIndex) ||
			   !r.ReadU8(ev.garageState) || !r.ReadU8(ev.doorRatioQ))
				return;
			if(pendingGarageDoors_.size() < 64u)
				pendingGarageDoors_.push_back(ev);
			break;
		}
		case PacketType::CoopActivityUpdate: {
			CoopActivityState cs{};
			if(!cs.Decode(r)) return;
			coopActivityState_ = cs;
			break;
		}
		case PacketType::CoopLeadAssign: {
			CoopLeadAssignEvent ev{};
			if(!ev.Decode(r)) return;
			scriptLeadPlayerId_ = ev.leadPlayerId;
			if(pendingCoopLeadAssigns_.size() < 16u)
				pendingCoopLeadAssigns_.push_back(ev);
			break;
		}
		case PacketType::CoopMissionStateSync: {
			CoopMissionStateSnapshot snap{};
			if(!snap.Decode(r)) return;
			hasReceivedCoopMissionState_ = true;
			storyCoopMissionState_ = std::move(snap);
			if(storyCoopMissionState_.phase != CoopMissionPhase::MissionActive){
				storyCoopTeamWiped_ = false;
				storyCoopDowned_.clear();
			}
			break;
		}
		case PacketType::CoopMissionBlipSync: {
			CoopMissionBlipBatch batch{};
			if(!batch.Decode(r)) return;
			storyCoopBlips_ = std::move(batch);
			break;
		}
		case PacketType::CoopCutsceneSync: {
			CoopCutsceneSyncEvent ev{};
			if(!ev.Decode(r)) return;
			if(pendingCoopCutscenes_.size() < 32u)
				pendingCoopCutscenes_.push_back(std::move(ev));
			break;
		}
		case PacketType::VehicleNpcPassengers: {
			VehicleNpcPassengersPacket pkt{};
			if(!pkt.Decode(r)) return;
			if(auto it = knownEntities_.find(pkt.vehicleNetId); it != knownEntities_.end()){
				it->second.npcPassengerModels = pkt.passengerModels;
				it->second.npcPassengerDeadMask = pkt.deadMask;
				it->second.npcPassengerMissionMask = pkt.missionMask;
			}
			break;
		}
		case PacketType::CoopScriptedCameraSync: {
			CoopScriptedCameraState cam{};
			if(!cam.Decode(r)) return;
			storyCoopScriptedCam_ = cam;
			++storyCoopScriptedCamSeq_;
			break;
		}
		case PacketType::CoopPlayerDownedSync: {
			uint8_t sharedLives = 0u, wipedFlag = 0u, count = 0u;
			if(!r.ReadU8(sharedLives) || !r.ReadU8(wipedFlag) || !r.ReadU8(count))
				return;
			storyCoopMissionState_.sharedLivesRemaining = sharedLives;
			storyCoopTeamWiped_ = (wipedFlag != 0u);
			storyCoopDowned_.clear();
			for(uint8_t i = 0; i < count && i < 8u; ++i){
				CoopPlayerDownedState st{};
				if(!st.Decode(r)) break;
				storyCoopDowned_[st.playerId] = st;
			}
			break;
		}
		case PacketType::CoopObjectiveTrigger: {
			CoopObjectiveTriggerEvent ev{};
			if(!ev.Decode(r)) return;
			if(pendingCoopTriggers_.size() < 64u)
				pendingCoopTriggers_.push_back(ev);
			break;
		}
		case PacketType::CoopMoneyEvent: {
			CoopMoneyNotification ev{};
			if(!ev.Decode(r)) return;
			if(pendingCoopMoney_.size() < 64u)
				pendingCoopMoney_.push_back(std::move(ev));
			break;
		}
		case PacketType::CoopHideoutGarageSync: {
			CoopHideoutGarageSnapshot snap{};
			if(!snap.Decode(r)) return;
			storyCoopGarages_ = snap;
			if(pendingCoopGarages_.size() < 16u)
				pendingCoopGarages_.push_back(std::move(snap));
			break;
		}
		case PacketType::CoopSaveChunkMeta: {
			CoopSaveChunkMetaPacket meta{};
			if(!meta.Decode(r)) return;
			if(pendingCoopSaveMetas_.size() < 8u)
				pendingCoopSaveMetas_.push_back(std::move(meta));
			break;
		}
		case PacketType::CoopSaveChunkData: {
			CoopSaveChunkDataPacket chunk{};
			if(!chunk.Decode(r)) return;
			if(pendingCoopSaveChunks_.size() < 1200u)
				pendingCoopSaveChunks_.push_back(std::move(chunk));
			break;
		}
		case PacketType::CoopSaveChunkAck: {
			CoopSaveChunkAckPacket ack{};
			if(!ack.Decode(r)) return;
			if(pendingCoopSaveAcks_.size() < 32u)
				pendingCoopSaveAcks_.push_back(ack);
			break;
		}
		default:
			break;
		}
	}
}

bool NetClientSession::SendEncrypted(Channel ch, const std::vector<uint8_t> &plain)
{
	if(!transport_ || serverPeer_ == kInvalidPeerHandle || !crypto_.IsReady())
		return false;
	std::vector<uint8_t> env;
	if(!crypto_.SealPacket(plain.data(), plain.size(), static_cast<uint8_t>(ch), env))
		return false;
	return transport_->Send(serverPeer_, ch, env.data(), env.size());
}

bool NetClientSession::SendVrRigSnapshot(const NetVrRigSnapshot &snap)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(64);
	w.WriteU8(static_cast<uint8_t>(PacketType::VrRigSnapshot));
	snap.Encode(w);
	return SendEncrypted(Channel::Snapshots, w.Buffer());
}

bool NetClientSession::SendWeaponFire(uint8_t weaponType, uint8_t handIndex,
                                      const Vec3 &muzzlePos, const Vec3 &aimDir,
                                      const Vec3 &impactPos, bool hasImpact,
                                      uint32_t clientShotServerTimeMs,
                                      uint16_t spreadSeed,
                                      uint8_t hitKind,
                                      uint16_t hitEntityId)
{
	if(state_ != State::Connected)
		return false;
	const uint16_t seq = ++localShotSeq_;
	const uint16_t seed = (spreadSeed != 0u)
		? spreadSeed
		: static_cast<uint16_t>((seq * 25173u + (clientShotServerTimeMs & 0xFFFFu)) ^ 0x5A3Cu);
	ByteWriter w(64);
	w.WriteU8(static_cast<uint8_t>(PacketType::WeaponFireEvent));
	w.WriteU8(weaponType);
	w.WriteU8(handIndex == 0u ? 0u : 1u);
	w.WriteU8(hasImpact ? 1u : 0u);
	w.WriteU16(seq);
	w.WriteU32(clientShotServerTimeMs);
	w.WriteU16(seed);
	w.WriteU8(hitKind);
	w.WriteU16(hitEntityId);
	w.WriteF32(muzzlePos.x);
	w.WriteF32(muzzlePos.y);
	w.WriteF32(muzzlePos.z);
	w.WriteF32(aimDir.x);
	w.WriteF32(aimDir.y);
	w.WriteF32(aimDir.z);
	w.WriteF32(impactPos.x);
	w.WriteF32(impactPos.y);
	w.WriteF32(impactPos.z);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendDamageClaim(const DamageClaim &claim)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(64);
	w.WriteU8(static_cast<uint8_t>(PacketType::DamageClaimEvent));
	w.WriteU8(claim.targetPlayerId);
	w.WriteU32(claim.clientShotServerTimeMs);
	w.WriteF32(claim.rayOrigin.x);
	w.WriteF32(claim.rayOrigin.y);
	w.WriteF32(claim.rayOrigin.z);
	w.WriteF32(claim.rayDir.x);
	w.WriteF32(claim.rayDir.y);
	w.WriteF32(claim.rayDir.z);
	w.WriteF32(claim.maxRangeMeters);
	w.WriteU8(claim.weaponType);
	w.WriteU8(claim.baseDamage);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::RequestEntitySpawn(NetEntityKind kind, uint16_t modelId, const Vec3 &pos,
                                          OwnershipTier initialTier,
                                          uint8_t colour1, uint8_t colour2,
                                          int8_t extra0, int8_t extra1)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(28);
	w.WriteU8(static_cast<uint8_t>(PacketType::EntitySpawn));
	w.WriteU8(static_cast<uint8_t>(kind));
	w.WriteU16(modelId);
	w.WriteU8(static_cast<uint8_t>(initialTier));
	w.WriteF32(pos.x);
	w.WriteF32(pos.y);
	w.WriteF32(pos.z);
	w.WriteU8(colour1);
	w.WriteU8(colour2);
	w.WriteI8(extra0);
	w.WriteI8(extra1);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendVehicleSnapshot(const NetVehicleSnapshot &snap)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(40);
	w.WriteU8(static_cast<uint8_t>(PacketType::VehicleSnapshot));
	snap.Encode(w);
	return SendEncrypted(Channel::Snapshots, w.Buffer());
}

bool NetClientSession::SendAmbientBatch(const std::vector<NetAmbientPedSnapshot> &peds,
                                        const std::vector<NetVehicleSnapshot> &cruiseCars)
{
	if(state_ != State::Connected)
		return false;
	if(peds.empty() && cruiseCars.empty())
		return true;

	// Chunk batches strictly below kMaxSafeMtu - 100 bytes so ENet never fragments unreliable ambient updates.
	constexpr size_t kMaxPlainChunkBytes = kMaxSafeMtu - 100u;
	size_t pIdx = 0;
	size_t vIdx = 0;
	bool allOk = true;
	while(pIdx < peds.size() || vIdx < cruiseCars.size()){
		size_t chunkBytes = 3u; // ptype + pedCount + vehCount
		size_t pTake = 0;
		size_t vTake = 0;
		while(pIdx + pTake < peds.size() && pTake < 255u &&
		      (pTake == 0 || chunkBytes + peds[pIdx + pTake].WireBytes() <= kMaxPlainChunkBytes)){
			chunkBytes += peds[pIdx + pTake].WireBytes();
			++pTake;
		}
		while(vIdx + vTake < cruiseCars.size() && vTake < 255u &&
		      chunkBytes + kVehicleSnapshotWireBytes <= kMaxPlainChunkBytes){
			chunkBytes += kVehicleSnapshotWireBytes;
			++vTake;
		}
		ByteWriter w(chunkBytes);
		w.WriteU8(static_cast<uint8_t>(PacketType::AmbientBatchSnapshot));
		w.WriteU8(static_cast<uint8_t>(pTake));
		w.WriteU8(static_cast<uint8_t>(vTake));
		for(size_t i = 0; i < pTake; ++i) peds[pIdx + i].Encode(w);
		for(size_t i = 0; i < vTake; ++i) cruiseCars[vIdx + i].Encode(w);
		if(!SendEncrypted(Channel::AmbientVoice, w.Buffer()))
			allOk = false;
		pIdx += pTake;
		vIdx += vTake;
	}
	return allOk;
}

bool NetClientSession::RequestVehicleSeat(uint16_t vehicleNetId, uint8_t requestedSeat, uint8_t maxSeats)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::SeatClaimRequest));
	w.WriteU16(vehicleNetId);
	w.WriteU8(requestedSeat);
	w.WriteU8(std::clamp<uint8_t>(maxSeats, 1u, 4u));
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::RequestLeaveVehicleSeat(uint16_t vehicleNetId)
{
	if(state_ != State::Connected)
		return false;
	// Clear local seat occupancy immediately so client-side VR passenger anchor
	// and physics exit in 0 ms without snapping back while SeatLeaveRequest is in flight.
	if(localVehicleId_ == vehicleNetId){
		localVehicleId_ = kInvalidEntityId;
		localVehicleSeat_ = 7;
	}
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::SeatLeaveRequest));
	w.WriteU16(vehicleNetId);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::ReportLocalWantedLevel(uint8_t stars)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(4);
	w.WriteU8(static_cast<uint8_t>(PacketType::WantedLevelUpdate));
	w.WriteU8(std::min<uint8_t>(6u, stars));
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::ReportWaveEnemyKilled(uint16_t entityId)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(4);
	w.WriteU8(static_cast<uint8_t>(PacketType::EntityDespawn));
	w.WriteU16(entityId);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendWorldEntityDamage(uint16_t entityId, uint16_t damageAmount, uint8_t weaponType)
{
	if(state_ != State::Connected || entityId == kInvalidEntityId || damageAmount == 0)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::WorldEntityDamage));
	w.WriteU16(entityId);
	w.WriteU16(damageAmount);
	w.WriteU8(weaponType);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendPedRevived(uint16_t entityId, uint8_t restoredHealth)
{
	if(state_ != State::Connected || entityId == kInvalidEntityId || restoredHealth == 0u)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::WorldEntityDamage));
	w.WriteU16(entityId);
	w.WriteU16(0u); // damageAmount == 0 signals authoritative Paramedic CPR revive
	w.WriteU8(restoredHealth);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendEntityInteraction(uint16_t entityId, EntityInteractionKind kind,
                                             const Vec3 &sourcePos, const Vec3 &impulseDir,
                                             float intensity)
{
	if(state_ != State::Connected || entityId == kInvalidEntityId)
		return false;
	ByteWriter w(40);
	w.WriteU8(static_cast<uint8_t>(PacketType::EntityInteractionEvent));
	w.WriteU16(entityId);
	w.WriteU8(static_cast<uint8_t>(kind));
	w.WriteF32(sourcePos.x);
	w.WriteF32(sourcePos.y);
	w.WriteF32(sourcePos.z);
	w.WriteF32(impulseDir.x);
	w.WriteF32(impulseDir.y);
	w.WriteF32(impulseDir.z);
	w.WriteF32(intensity);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendWorldEffect(WorldEffectKind kind, uint8_t subType, uint16_t modelId,
                                       const Vec3 &position, const Vec3 &direction, float magnitude)
{
	if(state_ != State::Connected)
		return false;
	WorldEffectNotification ev{};
	ev.instigatorPlayerId = localPlayerId_;
	ev.kind = kind;
	ev.subType = subType;
	ev.modelId = modelId;
	ev.position = position;
	ev.direction = direction;
	ev.magnitude = magnitude;
	ByteWriter w(48);
	w.WriteU8(static_cast<uint8_t>(PacketType::WorldEffectEvent));
	ev.Encode(w);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendProjectileEvent(const NetProjectileEvent &evIn)
{
	if(state_ != State::Connected)
		return false;
	NetProjectileEvent ev = evIn;
	ev.instigatorPlayerId = localPlayerId_;
	ByteWriter w(48);
	w.WriteU8(static_cast<uint8_t>(PacketType::ProjectileEvent));
	ev.Encode(w);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendPoliceHeliDamage(uint16_t heliId, uint16_t damageAmount, uint8_t weaponType)
{
	if(state_ != State::Connected || heliId == 0u || damageAmount == 0u)
		return false;
	ByteWriter w(10);
	w.WriteU8(static_cast<uint8_t>(PacketType::PoliceHeliDamage));
	w.WriteU16(heliId);
	w.WriteU16(damageAmount);
	w.WriteU8(weaponType);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendPing3d(const Vec3 &worldPos, uint8_t pingKind)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(20);
	w.WriteU8(static_cast<uint8_t>(PacketType::Ping3dEvent));
	w.WriteU8(pingKind);
	w.WriteF32(worldPos.x);
	w.WriteF32(worldPos.y);
	w.WriteF32(worldPos.z);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendVoiceFrame(VoiceChannelMode mode, VoiceCodecId codec, uint16_t seq,
                                      const uint8_t *encoded, size_t len)
{
	if(state_ != State::Connected || mode == VoiceChannelMode::Off ||
	   encoded == nullptr || len == 0 || len > kMaxVoicePayloadBytes)
		return false;
	VoiceWirePacket vp{};
	vp.speakerPlayerId = localPlayerId_;
	vp.mode = mode;
	vp.codec = codec;
	vp.seq = seq;
	vp.encoded.assign(encoded, encoded + len);
	ByteWriter w(256);
	w.WriteU8(static_cast<uint8_t>(PacketType::VoiceFrame));
	vp.Encode(w);
	return SendEncrypted(Channel::AmbientVoice, w.Buffer());
}

const ManagedNetEntity *NetClientSession::FindEntity(uint16_t entityId) const
{
	auto it = knownEntities_.find(entityId);
	return it != knownEntities_.end() ? &it->second : nullptr;
}

bool NetClientSession::GetVehicleSnapshot(uint16_t entityId, NetVehicleSnapshot &out) const
{
	auto it = remoteVehicles_.find(entityId);
	if(it == remoteVehicles_.end())
		return false;
	return it->second.Latest(out);
}

bool NetClientSession::SampleVehicleSnapshot(uint16_t entityId, uint32_t renderServerTimeMs,
                                             NetVehicleSnapshot &out, uint32_t interpDelayMs) const
{
	auto it = remoteVehicles_.find(entityId);
	if(it == remoteVehicles_.end())
		return false;
	return it->second.Sample(renderServerTimeMs, out, interpDelayMs);
}

bool NetClientSession::GetAmbientPedSnapshot(uint16_t entityId, NetAmbientPedSnapshot &out) const
{
	auto it = remoteAmbientPeds_.find(entityId);
	if(it == remoteAmbientPeds_.end())
		return false;
	return it->second.Latest(out);
}

bool NetClientSession::SampleAmbientPedSnapshot(uint16_t entityId, uint32_t renderServerTimeMs,
                                                NetAmbientPedSnapshot &out, uint32_t interpDelayMs) const
{
	auto it = remoteAmbientPeds_.find(entityId);
	if(it == remoteAmbientPeds_.end())
		return false;
	return it->second.Sample(renderServerTimeMs, out, interpDelayMs);
}

bool NetClientSession::PopPendingEjectEvent(SeatTransitionEvent &out)
{
	if(pendingEjects_.empty())
		return false;
	out = pendingEjects_.front();
	pendingEjects_.erase(pendingEjects_.begin());
	return true;
}

bool NetClientSession::PopWorldEntityDamageEvent(WorldEntityDamageEvent &out)
{
	if(pendingEntityDamages_.empty())
		return false;
	out = pendingEntityDamages_.front();
	pendingEntityDamages_.pop_front();
	return true;
}

bool NetClientSession::PopEntityInteractionEvent(EntityInteractionNotification &out)
{
	if(pendingEntityInteractions_.empty())
		return false;
	out = pendingEntityInteractions_.front();
	pendingEntityInteractions_.pop_front();
	return true;
}

bool NetClientSession::PopWeaponFireEvent(WeaponFireNotification &out)
{
	if(pendingWeaponFires_.empty())
		return false;
	out = pendingWeaponFires_.front();
	pendingWeaponFires_.pop_front();
	return true;
}

bool NetClientSession::PopWorldEffectEvent(WorldEffectNotification &out)
{
	if(pendingWorldEffects_.empty())
		return false;
	out = pendingWorldEffects_.front();
	pendingWorldEffects_.pop_front();
	return true;
}

bool NetClientSession::PopProjectileEvent(NetProjectileEvent &out)
{
	if(pendingProjectiles_.empty())
		return false;
	out = pendingProjectiles_.front();
	pendingProjectiles_.pop_front();
	return true;
}

bool NetClientSession::PopPingEvent(Ping3dNotification &out)
{
	if(pendingPings_.empty())
		return false;
	out = pendingPings_.front();
	pendingPings_.pop_front();
	return true;
}

bool NetClientSession::PopVoicePacket(VoiceWirePacket &out)
{
	if(pendingVoice_.empty())
		return false;
	out = std::move(pendingVoice_.front());
	pendingVoice_.pop_front();
	return true;
}

bool NetClientSession::ClaimLocalAmbientEntity(uint32_t tempId, NetEntityKind kind, uint16_t modelId,
                                               const Vec3 &pos, uint8_t pedType,
                                               uint8_t colour1, uint8_t colour2,
                                               int8_t extra0, int8_t extra1,
                                               bool isMissionEntity)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(36);
	w.WriteU8(static_cast<uint8_t>(PacketType::EntityTempClaim));
	w.WriteU32(tempId);
	w.WriteU8(static_cast<uint8_t>(kind));
	w.WriteU16(modelId);
	w.WriteU8(pedType);
	w.WriteF32(pos.x);
	w.WriteF32(pos.y);
	w.WriteF32(pos.z);
	w.WriteU8(colour1);
	w.WriteU8(colour2);
	w.WriteI8(extra0);
	w.WriteI8(extra1);
	w.WriteU8(isMissionEntity ? 1u : 0u);
	if(!SendEncrypted(Channel::Control, w.Buffer()))
		return false;
	ManagedNetEntity pending{};
	pending.entityId = kInvalidEntityId;
	pending.kind = kind;
	pending.modelId = modelId;
	pending.ownerPlayerId = localPlayerId_;
	pending.leaseEpoch = 1;
	pending.tier = isMissionEntity ? OwnershipTier::MissionAuthoritative : OwnershipTier::CruiseOwned;
	pending.isMissionEntity = isMissionEntity;
	pending.position = pos;
	pending.colour1 = colour1;
	pending.colour2 = colour2;
	pending.extra0 = extra0;
	pending.extra1 = extra1;
	pending.pedType = pedType;
	pending.health = (kind == NetEntityKind::Vehicle) ? 1000u : 100u;
	pendingTempClaims_[tempId] = pending;
	return true;
}

bool NetClientSession::ReleaseAmbientEntity(uint16_t entityId)
{
	if(entityId == kInvalidEntityId)
		return false;
	knownEntities_.erase(entityId);
	remoteVehicles_.erase(entityId);
	remoteAmbientPeds_.erase(entityId);
	if(state_ != State::Connected)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::EntityReleaseRequest));
	w.WriteU16(entityId);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendVehicleSettled(uint16_t vehicleId)
{
	if(state_ != State::Connected || vehicleId == kInvalidEntityId)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::VehicleSettled));
	w.WriteU16(vehicleId);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCopHandover(uint16_t copEntityId, uint16_t cruiserEntityId, uint8_t targetPlayerId)
{
	if(state_ != State::Connected || copEntityId == kInvalidEntityId || targetPlayerId == kInvalidPlayerId)
		return false;
	ByteWriter w(12);
	w.WriteU8(static_cast<uint8_t>(PacketType::CopHandover));
	w.WriteU16(copEntityId);
	w.WriteU16(cruiserEntityId);
	w.WriteU8(targetPlayerId);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendPedSpeech(uint16_t entityId, uint16_t soundId)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::PedSpeechEvent));
	w.WriteU16(entityId);
	w.WriteU16(soundId);
	return SendEncrypted(Channel::AmbientVoice, w.Buffer());
}

bool NetClientSession::SendRespray(uint16_t vehicleId, uint8_t colour1, uint8_t colour2)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::ResprayEvent));
	w.WriteU16(vehicleId);
	w.WriteU8(colour1);
	w.WriteU8(colour2);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendVehicleRadioSync(uint16_t vehicleId, uint8_t radioStation,
                                            uint32_t trackPosMs, uint32_t customTrackHash)
{
	if(state_ != State::Connected || vehicleId == kInvalidEntityId)
		return false;
	ByteWriter w(16);
	w.WriteU8(static_cast<uint8_t>(PacketType::VehicleRadioSync));
	w.WriteU16(vehicleId);
	w.WriteU8(radioStation);
	w.WriteU32(trackPosMs);
	w.WriteU32(customTrackHash);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendVehicleBombSync(uint16_t vehicleId, uint8_t bombType, bool detonating)
{
	if(state_ != State::Connected || vehicleId == kInvalidEntityId)
		return false;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::VehicleBombSync));
	w.WriteU16(vehicleId);
	w.WriteU8(bombType);
	w.WriteU8(detonating ? 1u : 0u);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendGarageDoorSync(uint8_t garageIndex, uint8_t garageState, uint8_t doorPosQ)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(6);
	w.WriteU8(static_cast<uint8_t>(PacketType::GarageDoorSync));
	w.WriteU8(garageIndex);
	w.WriteU8(garageState);
	w.WriteU8(doorPosQ);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendCoopActivityAction(uint8_t action, CoopActivityKind kind, const Vec3 &pos)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(20);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopActivityAction));
	w.WriteU8(action);
	w.WriteU8(static_cast<uint8_t>(kind));
	w.WriteF32(pos.x);
	w.WriteF32(pos.y);
	w.WriteF32(pos.z);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendPickupTaken(SharedPickupKind kind, const Vec3 &position, uint8_t pickupId,
                                       uint16_t modelIndex, uint16_t quantity)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(26);
	w.WriteU8(static_cast<uint8_t>(PacketType::PickupTakenEvent));
	w.WriteU8(static_cast<uint8_t>(kind));
	w.WriteU8(pickupId);
	w.WriteF32(position.x);
	w.WriteF32(position.y);
	w.WriteF32(position.z);
	w.WriteU16(modelIndex);
	w.WriteU16(quantity);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendPlayerHealthSync(uint8_t health, uint8_t armour, bool alive,
                                            bool invulnerable, uint16_t deathAnimId)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(12);
	w.WriteU8(static_cast<uint8_t>(PacketType::PlayerHealthSync));
	w.WriteU8(health);
	w.WriteU8(armour);
	w.WriteU8(static_cast<uint8_t>((alive ? 1u : 0u) | (invulnerable ? 2u : 0u)));
	w.WriteU16(deathAnimId);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendPlayerAvatarSync(uint16_t avatarId)
{
	if(state_ != State::Connected)
		return false;
	playerAvatars_[localPlayerId_] = avatarId;
	ByteWriter w(8);
	w.WriteU8(static_cast<uint8_t>(PacketType::PlayerAvatarSync));
	w.WriteU16(avatarId);
	return SendEncrypted(Channel::Control, w.Buffer());
}

uint16_t NetClientSession::GetPlayerAvatarId(uint8_t playerId) const
{
	auto it = playerAvatars_.find(playerId);
	return (it != playerAvatars_.end()) ? it->second : 0u;
}

bool NetClientSession::SendPoliceHeliUpdate(const NetPoliceHeliState &state, bool reliable)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(64);
	w.WriteU8(static_cast<uint8_t>(PacketType::PoliceHeliUpdate));
	state.Encode(w);
	return SendEncrypted(reliable ? Channel::Events : Channel::Snapshots, w.Buffer());
}

bool NetClientSession::SendMapVote(uint8_t optionIndex)
{
	if(state_ != State::Connected || optionIndex >= MapVoteState::kMaxOptions)
		return false;
	ByteWriter w(4);
	w.WriteU8(static_cast<uint8_t>(PacketType::MapVoteCast));
	w.WriteU8(optionIndex);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::PopAssignedEntityNetId(EntityAssignNetIdEvent &out)
{
	if(pendingAssignedIds_.empty()) return false;
	out = pendingAssignedIds_.front();
	pendingAssignedIds_.pop_front();
	return true;
}

bool NetClientSession::PopEntityAdoptEvent(EntityAdoptEvent &out)
{
	if(pendingAdopts_.empty()) return false;
	out = pendingAdopts_.front();
	pendingAdopts_.pop_front();
	return true;
}

bool NetClientSession::PopVehicleCustodyEvent(VehicleCustodyEvent &out)
{
	if(pendingCustodies_.empty()) return false;
	out = pendingCustodies_.front();
	pendingCustodies_.pop_front();
	return true;
}

bool NetClientSession::PopCarPromotedEvent(CarPromotedEvent &out)
{
	if(pendingCarPromotions_.empty()) return false;
	out = pendingCarPromotions_.front();
	pendingCarPromotions_.pop_front();
	return true;
}

bool NetClientSession::PopPedSpeechEvent(PedSpeechNotification &out)
{
	if(pendingPedSpeeches_.empty()) return false;
	out = pendingPedSpeeches_.front();
	pendingPedSpeeches_.pop_front();
	return true;
}

bool NetClientSession::PopResprayEvent(ResprayNotification &out)
{
	if(pendingResprays_.empty()) return false;
	out = pendingResprays_.front();
	pendingResprays_.pop_front();
	return true;
}

bool NetClientSession::PopVehicleRadioEvent(VehicleRadioNotification &out)
{
	if(pendingVehicleRadios_.empty()) return false;
	out = pendingVehicleRadios_.front();
	pendingVehicleRadios_.pop_front();
	return true;
}

bool NetClientSession::PopVehicleBombEvent(VehicleBombNotification &out)
{
	if(pendingVehicleBombs_.empty()) return false;
	out = pendingVehicleBombs_.front();
	pendingVehicleBombs_.pop_front();
	return true;
}

bool NetClientSession::PopGarageDoorEvent(GarageDoorNotification &out)
{
	if(pendingGarageDoors_.empty()) return false;
	out = pendingGarageDoors_.front();
	pendingGarageDoors_.pop_front();
	return true;
}

bool NetClientSession::PopPickupTakenEvent(PickupTakenNotification &out)
{
	if(pendingPickups_.empty()) return false;
	out = pendingPickups_.front();
	pendingPickups_.pop_front();
	return true;
}

bool NetClientSession::PopPlayerHealthEvent(PlayerHealthNotification &out)
{
	if(pendingPlayerHealths_.empty()) return false;
	out = pendingPlayerHealths_.front();
	pendingPlayerHealths_.pop_front();
	return true;
}

bool NetClientSession::PopLocalTeamChanged(uint8_t &newTeamOut)
{
	if(!localTeamChanged_) return false;
	localTeamChanged_ = false;
	newTeamOut = localTeamId_;
	return true;
}

bool NetClientSession::RequestTeamSelect(uint8_t teamOrAuto)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(4);
	w.WriteU8(static_cast<uint8_t>(PacketType::TeamSelectRequest));
	w.WriteU8(teamOrAuto);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopLeadTransferRequest(uint8_t newLeadPlayerId)
{
	if(state_ != State::Connected)
		return false;
	CoopLeadAssignEvent ev{};
	ev.leadPlayerId = newLeadPlayerId;
	ev.campaignId = serverManifest_.coopCampaignId;
	ev.reason = CoopLeadReason::ManualTransfer;
	ByteWriter w(16);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopLeadAssign));
	ev.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopMissionState(const CoopMissionStateSnapshot &snap)
{
	if(state_ != State::Connected)
		return false;
	storyCoopMissionState_ = snap;
	ByteWriter w(256);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopMissionStateSync));
	snap.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopMissionBlips(const CoopMissionBlipBatch &batch)
{
	if(state_ != State::Connected)
		return false;
	storyCoopBlips_ = batch;
	ByteWriter w(512);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopMissionBlipSync));
	batch.Encode(w);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendCoopCutsceneSync(const CoopCutsceneSyncEvent &ev)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(1024);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopCutsceneSync));
	ev.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendVehicleNpcPassengers(const VehicleNpcPassengersPacket &pkt)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(20);
	w.WriteU8(static_cast<uint8_t>(PacketType::VehicleNpcPassengers));
	pkt.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopScriptedCamera(const CoopScriptedCameraState &cam)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(48);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopScriptedCameraSync));
	cam.Encode(w);
	return SendEncrypted(cam.active ? Channel::Snapshots : Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopObjectiveTrigger(const CoopObjectiveTriggerEvent &ev)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(64);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopObjectiveTrigger));
	ev.Encode(w);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendCoopMoneyEvent(const CoopMoneyNotification &ev)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(72);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopMoneyEvent));
	ev.Encode(w);
	return SendEncrypted(Channel::Events, w.Buffer());
}

bool NetClientSession::SendCoopHideoutGarageSync(const CoopHideoutGarageSnapshot &snap)
{
	if(state_ != State::Connected)
		return false;
	storyCoopGarages_ = snap;
	ByteWriter w(256);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopHideoutGarageSync));
	snap.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopSaveChunkMeta(const CoopSaveChunkMetaPacket &meta)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(1100);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopSaveChunkMeta));
	meta.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopSaveChunkData(const CoopSaveChunkDataPacket &chunk)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(1024);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopSaveChunkData));
	chunk.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::SendCoopSaveChunkAck(const CoopSaveChunkAckPacket &ack)
{
	if(state_ != State::Connected)
		return false;
	ByteWriter w(16);
	w.WriteU8(static_cast<uint8_t>(PacketType::CoopSaveChunkAck));
	ack.Encode(w);
	return SendEncrypted(Channel::Control, w.Buffer());
}

bool NetClientSession::PopCoopLeadAssignEvent(CoopLeadAssignEvent &out)
{
	if(pendingCoopLeadAssigns_.empty()) return false;
	out = pendingCoopLeadAssigns_.front();
	pendingCoopLeadAssigns_.pop_front();
	return true;
}

bool NetClientSession::PopCoopCutsceneEvent(CoopCutsceneSyncEvent &out)
{
	if(pendingCoopCutscenes_.empty()) return false;
	out = std::move(pendingCoopCutscenes_.front());
	pendingCoopCutscenes_.pop_front();
	return true;
}

bool NetClientSession::PopCoopObjectiveTriggerEvent(CoopObjectiveTriggerEvent &out)
{
	if(pendingCoopTriggers_.empty()) return false;
	out = pendingCoopTriggers_.front();
	pendingCoopTriggers_.pop_front();
	return true;
}

bool NetClientSession::PopCoopMoneyEvent(CoopMoneyNotification &out)
{
	if(pendingCoopMoney_.empty()) return false;
	out = std::move(pendingCoopMoney_.front());
	pendingCoopMoney_.pop_front();
	return true;
}

bool NetClientSession::PopCoopHideoutGarageEvent(CoopHideoutGarageSnapshot &out)
{
	if(pendingCoopGarages_.empty()) return false;
	out = std::move(pendingCoopGarages_.front());
	pendingCoopGarages_.pop_front();
	return true;
}

bool NetClientSession::PopCoopSaveChunkMetaEvent(CoopSaveChunkMetaPacket &out)
{
	if(pendingCoopSaveMetas_.empty()) return false;
	out = std::move(pendingCoopSaveMetas_.front());
	pendingCoopSaveMetas_.pop_front();
	return true;
}

bool NetClientSession::PopCoopSaveChunkDataEvent(CoopSaveChunkDataPacket &out)
{
	if(pendingCoopSaveChunks_.empty()) return false;
	out = std::move(pendingCoopSaveChunks_.front());
	pendingCoopSaveChunks_.pop_front();
	return true;
}

bool NetClientSession::PopCoopSaveChunkAckEvent(CoopSaveChunkAckPacket &out)
{
	if(pendingCoopSaveAcks_.empty()) return false;
	out = pendingCoopSaveAcks_.front();
	pendingCoopSaveAcks_.pop_front();
	return true;
}

bool NetClientSession::PopPoliceHeliDamageEvent(PoliceHeliDamageEvent &out)
{
	if(pendingPoliceHeliDamages_.empty()) return false;
	out = pendingPoliceHeliDamages_.front();
	pendingPoliceHeliDamages_.pop_front();
	return true;
}

TransportStats NetClientSession::GetTransportStats() const
{
	return transport_ ? transport_->GetStats() : TransportStats{};
}

bool NetClientSession::SampleRemoteRig(uint8_t remotePlayerId, uint32_t renderServerTimeMs,
                                       NetVrRigSnapshot &out, uint32_t interpDelayMs) const
{
	auto it = remoteRigs_.find(remotePlayerId);
	if(it == remoteRigs_.end())
		return false;
	return it->second.Sample(renderServerTimeMs, out, interpDelayMs);
}

} // namespace lcvr::net
