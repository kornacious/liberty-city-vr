#pragma once
#ifndef LIBERTYVR_NET_WAVE_SURVIVAL_H
#define LIBERTYVR_NET_WAVE_SURVIVAL_H

#include "NetOwnership.h"
#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lcvr::net {

enum class WaveFaction : uint8_t {
	LeoneMob = 0,
	Triads = 1,
	Diablos = 2,
	ColombianCartel = 3,
	SwatTactical = 4
};

inline const char *WaveFactionName(WaveFaction f)
{
	switch(f){
	case WaveFaction::LeoneMob:        return "LEONE MOB";
	case WaveFaction::Triads:          return "TRIADS";
	case WaveFaction::Diablos:         return "DIABLOS";
	case WaveFaction::ColombianCartel: return "CARTEL";
	case WaveFaction::SwatTactical:    return "SWAT TACTICAL";
	}
	return "LEONE MOB";
}

struct WaveState {
	uint16_t waveNumber = 0;
	WaveFaction faction = WaveFaction::LeoneMob;
	uint8_t totalEnemies = 0;
	uint8_t remainingAlive = 0;
	uint8_t activeSpawned = 0;
	bool intermission = false;
	uint32_t nextTransitionMs = 0;
	bool resupplyGranted = false;
	uint8_t teamLivesRemaining = 4;
	bool teamWiped = false;

	void Encode(ByteWriter &w) const
	{
		w.WriteU16(waveNumber);
		w.WriteU8(static_cast<uint8_t>(faction));
		w.WriteU8(totalEnemies);
		w.WriteU8(remainingAlive);
		w.WriteU8(activeSpawned);
		w.WriteU8(static_cast<uint8_t>((intermission ? 1u : 0u) |
		                               (resupplyGranted ? 2u : 0u) |
		                               (teamWiped ? 4u : 0u)));
		w.WriteU32(nextTransitionMs);
		w.WriteU8(teamLivesRemaining);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t fac = 0, flags = 0;
		if(!r.ReadU16(waveNumber) || !r.ReadU8(fac) ||
		   !r.ReadU8(totalEnemies) || !r.ReadU8(remainingAlive) ||
		   !r.ReadU8(activeSpawned) || !r.ReadU8(flags) ||
		   !r.ReadU32(nextTransitionMs))
			return false;
		if(fac > static_cast<uint8_t>(WaveFaction::SwatTactical))
			return false;
		faction = static_cast<WaveFaction>(fac);
		intermission = (flags & 1u) != 0;
		resupplyGranted = (flags & 2u) != 0;
		teamWiped = (flags & 4u) != 0;
		if(r.Remaining() >= 1u){
			if(!r.ReadU8(teamLivesRemaining))
				return false;
		}else{
			teamLivesRemaining = 4u;
		}
		return true;
	}
};

struct WaveEnemySpawnSpec {
	WaveFaction faction = WaveFaction::LeoneMob;
	uint16_t pedModelId = 10;
	uint8_t weaponType = 2; // GTA III eWeaponType (2=Colt45, 3=Uzi, 4=Shotgun, 5=AK47, 6=M16)
	uint8_t health = 100;
	Vec3 position{};
	uint8_t assignedOwnerPlayerId = kInvalidPlayerId;
};

// Co-op Gang / Police Wave Survival state machine (zero main.scm story script dependencies).
// Enforces device-tier ped caps so Quest/Pico hosts never exceed XR2 ped/ragdoll budgets.
class WaveSurvivalController {
public:
	static constexpr uint32_t kIntermissionMs = 8000u;
	static constexpr float kMinEnemyRingFromAnyPlayerM = 45.0f;

	void Reset()
	{
		state_ = WaveState{};
		started_ = false;
		spawnedThisWave_ = 0;
		ownerRoundRobin_ = 0;
		angleCursor_ = 0;
	}

	bool IsStarted() const { return started_; }
	const WaveState &State() const { return state_; }

	void Start(uint32_t nowMs, uint8_t activePlayers = 1)
	{
		Reset();
		started_ = true;
		BeginWave(1, nowMs, std::max<uint8_t>(1, activePlayers));
	}

	static WaveFaction FactionForWave(uint16_t waveNumber)
	{
		if(waveNumber <= 1) return WaveFaction::LeoneMob;
		if(waveNumber == 2) return WaveFaction::Triads;
		if(waveNumber == 3) return WaveFaction::Diablos;
		if(waveNumber == 4) return WaveFaction::ColombianCartel;
		return WaveFaction::SwatTactical;
	}

	// Advances wave intermission and generates anti-pop-in enemy spawns bounded by device tier.
	// Returns true when WaveState changed (triggering a WaveStateUpdate broadcast).
	bool StepAndGenerateSpawns(uint32_t nowMs,
	                           HostTier lowestTier,
	                           const std::vector<PlayerBubbleObserver> &players,
	                           std::vector<WaveEnemySpawnSpec> &outSpawns)
	{
		outSpawns.clear();
		if(players.empty())
			return false;

		if(!started_){
			Start(nowMs, static_cast<uint8_t>(std::min<size_t>(32, players.size())));
		}

		bool changed = false;
		if(state_.intermission){
			if(nowMs >= state_.nextTransitionMs){
				const uint16_t nextWave = state_.teamWiped ? 1u : static_cast<uint16_t>(state_.waveNumber + 1u);
				BeginWave(nextWave,
				          nowMs,
				          static_cast<uint8_t>(std::min<size_t>(32, players.size())));
				changed = true;
			}else{
				return false;
			}
		}

		const auto quota = ComputeClusterSpawnQuota(
			lowestTier,
			TrafficDensityMode::Normal,
			static_cast<uint8_t>(std::min<size_t>(32, players.size())));
		// Reserve headroom inside cluster ped quota for wave combatants (strictly <= 20 on Quest).
		const uint8_t maxConcurrent = static_cast<uint8_t>(
			std::max<int>(4, std::min<int>(quota.maxPeds, lowestTier == HostTier::StandaloneHeadset ? 20 : 32)));

		// Compute co-op team centroid.
		Vec3 centroid{};
		size_t activeN = 0;
		for(const auto &p : players){
			if(!p.active) continue;
			centroid.x += p.position.x;
			centroid.y += p.position.y;
			centroid.z += p.position.z;
			++activeN;
		}
		if(activeN == 0)
			return changed;
		centroid.x /= static_cast<float>(activeN);
		centroid.y /= static_cast<float>(activeN);
		centroid.z /= static_cast<float>(activeN);

		while(state_.activeSpawned < maxConcurrent && spawnedThisWave_ < state_.totalEnemies){
			Vec3 spawnPos{};
			if(!FindSafeRingSpawn(centroid, players, spawnPos))
				break;

			const PlayerBubbleObserver &owner = players[ownerRoundRobin_ % players.size()];
			++ownerRoundRobin_;

			WaveEnemySpawnSpec spec{};
			spec.faction = state_.faction;
			spec.assignedOwnerPlayerId = owner.playerId;
			spec.position = spawnPos;
			FillFactionLoadout(state_.faction, state_.waveNumber, spec);

			outSpawns.push_back(spec);
			++spawnedThisWave_;
			++state_.activeSpawned;
			changed = true;
		}

		return changed;
	}

	// Records elimination of one active wave enemy; starts intermission + resupply when wave clears.
	bool RecordWaveEnemyKilled(uint32_t nowMs)
	{
		if(!started_ || state_.intermission || state_.remainingAlive == 0)
			return false;
		--state_.remainingAlive;
		if(state_.activeSpawned > 0)
			--state_.activeSpawned;
		if(state_.remainingAlive == 0){
			state_.intermission = true;
			state_.resupplyGranted = true;
			state_.teamWiped = false;
			state_.nextTransitionMs = nowMs + kIntermissionMs;
		}
		return true;
	}

	// Accounts for an active wave enemy despawning without being killed (e.g. owner disconnected
	// or distance-reaped) so StepAndGenerateSpawns spawns a clean replacement on an active player
	// instead of permanently stranding remainingAlive > 0!
	bool RecordWaveEnemyDespawnedWithoutKill()
	{
		if(!started_ || state_.intermission)
			return false;
		bool changed = false;
		if(state_.activeSpawned > 0){
			--state_.activeSpawned;
			changed = true;
		}
		if(spawnedThisWave_ > 0){
			--spawnedThisWave_;
			changed = true;
		}
		return changed;
	}

	// Decrements shared team lives on player death; triggers a Wave Over team-wipe reset when 0.
	bool RecordPlayerDeath(uint32_t nowMs)
	{
		if(!started_ || state_.intermission)
			return false;
		if(state_.teamLivesRemaining > 0u)
			--state_.teamLivesRemaining;
		if(state_.teamLivesRemaining == 0u){
			state_.intermission = true;
			state_.resupplyGranted = true;
			state_.teamWiped = true;
			state_.nextTransitionMs = nowMs + kIntermissionMs;
		}
		return true;
	}

private:
	void BeginWave(uint16_t waveNum, uint32_t nowMs, uint8_t activePlayers)
	{
		state_.waveNumber = waveNum;
		state_.faction = FactionForWave(waveNum);
		state_.totalEnemies = static_cast<uint8_t>(std::min<int>(6 + waveNum * 3 + activePlayers * 2, 48));
		state_.remainingAlive = state_.totalEnemies;
		state_.activeSpawned = 0;
		state_.intermission = false;
		state_.resupplyGranted = false;
		state_.teamWiped = false;
		state_.teamLivesRemaining = static_cast<uint8_t>(std::clamp<int>(activePlayers * 2 + 1, 2, 16));
		state_.nextTransitionMs = nowMs;
		spawnedThisWave_ = 0;
	}

	static void FillFactionLoadout(WaveFaction f, uint16_t waveNum, WaveEnemySpawnSpec &spec)
	{
		switch(f){
		case WaveFaction::LeoneMob:
			spec.pedModelId = 10; // MI_GANG01
			spec.weaponType = 2;  // Colt 45
			spec.health = 100;
			break;
		case WaveFaction::Triads:
			spec.pedModelId = 12; // MI_GANG03
			spec.weaponType = 3;  // Uzi
			spec.health = 110;
			break;
		case WaveFaction::Diablos:
			spec.pedModelId = 14; // MI_GANG05
			spec.weaponType = 4;  // Shotgun
			spec.health = 125;
			break;
		case WaveFaction::ColombianCartel:
			spec.pedModelId = 18; // MI_GANG09
			spec.weaponType = 5;  // AK-47
			spec.health = 140;
			break;
		case WaveFaction::SwatTactical:
			spec.pedModelId = 2;  // MI_SWAT
			spec.weaponType = 6;  // M16
			spec.health = static_cast<uint8_t>(std::min<int>(150 + (waveNum > 5 ? (waveNum - 5) * 15 : 0), 250));
			break;
		}
	}

	bool FindSafeRingSpawn(const Vec3 &centroid,
	                       const std::vector<PlayerBubbleObserver> &players,
	                       Vec3 &outPos)
	{
		// Evaluate 16 angular sectors across rings (75 m, 105 m, 135 m) ensuring
		// no wave enemy ever pops in within kMinEnemyRingFromAnyPlayerM of any teammate.
		const float radii[3] = { 75.0f, 105.0f, 135.0f };
		for(float r : radii){
			for(int attempt = 0; attempt < 16; ++attempt){
				const uint32_t slot = (angleCursor_ + static_cast<uint32_t>(attempt)) % 16u;
				const float ang = (static_cast<float>(slot) / 16.0f) * kTwoPi;
				const Vec3 cand{
					centroid.x + std::cos(ang) * r,
					centroid.y + std::sin(ang) * r,
					centroid.z
				};
				bool safe = true;
				for(const auto &p : players){
					if(!p.active) continue;
					const float dx = cand.x - p.position.x;
					const float dy = cand.y - p.position.y;
					if(dx * dx + dy * dy < kMinEnemyRingFromAnyPlayerM * kMinEnemyRingFromAnyPlayerM){
						safe = false;
						break;
					}
				}
				if(safe){
					angleCursor_ = (slot + 3u) % 16u;
					outPos = cand;
					return true;
				}
			}
		}
		return false;
	}

	WaveState state_{};
	bool started_ = false;
	uint8_t spawnedThisWave_ = 0;
	uint32_t ownerRoundRobin_ = 0;
	uint32_t angleCursor_ = 0;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_WAVE_SURVIVAL_H
