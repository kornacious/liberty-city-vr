#pragma once
#ifndef LIBERTYVR_NET_COOP_DOWNED_H
#define LIBERTYVR_NET_COOP_DOWNED_H

#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace lcvr::net {

enum class CoopPlayerLifeState : uint8_t {
	Alive = 0,
	Downed = 1,      // Clamped at 1 HP, 30s bleedout, revivable by teammate in VR
	Respawning = 2,  // Consumed a shared life, short delay before teammate-vicinity respawn
	Spectating = 3   // 0 shared lives left or busted out; watches crew until mission ends or wipes
};

struct CoopPlayerDownedState {
	uint8_t playerId = kInvalidPlayerId;
	CoopPlayerLifeState lifeState = CoopPlayerLifeState::Alive;
	uint16_t bleedoutRemainingMs = 0;
	uint8_t reviveProgressPct = 0; // 0..100
	uint8_t reviverPlayerId = kInvalidPlayerId;
	uint16_t respawnDelayMs = 0;
	bool wasBusted = false;
	Vec3 downedPos{};

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(playerId);
		w.WriteU8(static_cast<uint8_t>(lifeState));
		w.WriteU16(bleedoutRemainingMs);
		w.WriteU8(reviveProgressPct);
		w.WriteU8(reviverPlayerId);
		w.WriteU16(respawnDelayMs);
		w.WriteU8(wasBusted ? 1u : 0u);
		w.WriteF32(downedPos.x);
		w.WriteF32(downedPos.y);
		w.WriteF32(downedPos.z);
	}

	bool Decode(ByteReader &r)
	{
		uint8_t st = 0, busted = 0;
		if(!r.ReadU8(playerId) || !r.ReadU8(st) || !r.ReadU16(bleedoutRemainingMs) ||
		   !r.ReadU8(reviveProgressPct) || !r.ReadU8(reviverPlayerId) ||
		   !r.ReadU16(respawnDelayMs) || !r.ReadU8(busted) ||
		   !r.ReadF32(downedPos.x) || !r.ReadF32(downedPos.y) || !r.ReadF32(downedPos.z))
			return false;
		if(st > static_cast<uint8_t>(CoopPlayerLifeState::Spectating))
			return false;
		lifeState = static_cast<CoopPlayerLifeState>(st);
		wasBusted = (busted != 0u);
		return true;
	}
};

struct CoopReviveActionInput {
	uint8_t helperPlayerId = kInvalidPlayerId;
	uint8_t targetPlayerId = kInvalidPlayerId;
	Vec3 helperPos{};
	bool holdingRevive = false;
};

struct CoopDownedStepEvents {
	std::vector<uint8_t> revivedPlayers;
	std::vector<uint8_t> respawnedPlayers;
	std::vector<uint8_t> enteredSpectatePlayers;
	bool teamWiped = false;
	bool stateChanged = false;
};

// Authoritative Story Co-op Downed / 30s Bleedout / VR Proximity Revive / Shared Lives / Team-Wipe controller.
class CoopDownedController {
public:
	static constexpr uint16_t kDefaultBleedoutMs = 30000u;
	static constexpr uint16_t kDefaultReviveHoldMs = 2500u;
	static constexpr uint16_t kDefaultRespawnDelayMs = 5000u;
	static constexpr float kReviveMaxDistanceMeters = 2.2f;
	static constexpr uint8_t kRevivedHealth = 50u;

	void Reset(uint8_t sharedLivesMax = 3u)
	{
		missionActive_ = false;
		sharedLivesMax_ = std::clamp<uint8_t>(sharedLivesMax, 0u, 10u);
		sharedLivesRemaining_ = sharedLivesMax_;
		teamWiped_ = false;
		players_.clear();
	}

	void BeginMission(const std::vector<uint8_t> &playerIds, uint8_t sharedLivesMax)
	{
		missionActive_ = true;
		sharedLivesMax_ = std::clamp<uint8_t>(sharedLivesMax, 0u, 10u);
		sharedLivesRemaining_ = sharedLivesMax_;
		teamWiped_ = false;
		players_.clear();
		for(uint8_t pid : playerIds){
			if(pid == kInvalidPlayerId) continue;
			CoopPlayerDownedState st{};
			st.playerId = pid;
			st.lifeState = CoopPlayerLifeState::Alive;
			players_[pid] = st;
		}
	}

	void EndMission()
	{
		missionActive_ = false;
		teamWiped_ = false;
		for(auto &kv : players_){
			kv.second.lifeState = CoopPlayerLifeState::Alive;
			kv.second.bleedoutRemainingMs = 0u;
			kv.second.reviveProgressPct = 0u;
			kv.second.reviverPlayerId = kInvalidPlayerId;
			kv.second.respawnDelayMs = 0u;
			kv.second.wasBusted = false;
		}
	}

	void AddPlayer(uint8_t playerId)
	{
		if(playerId == kInvalidPlayerId || players_.count(playerId))
			return;
		CoopPlayerDownedState st{};
		st.playerId = playerId;
		st.lifeState = CoopPlayerLifeState::Alive;
		players_[playerId] = st;
	}

	void RemovePlayer(uint8_t playerId)
	{
		players_.erase(playerId);
		if(missionActive_)
			EvaluateTeamWipe();
	}

	bool OnPlayerDowned(uint8_t playerId, const Vec3 &pos)
	{
		if(!missionActive_)
			return false;
		auto it = players_.find(playerId);
		if(it == players_.end())
			return false;
		auto &st = it->second;
		if(st.lifeState != CoopPlayerLifeState::Alive)
			return false;

		// Solo player with 0 shared lives or last player standing with nobody to revive:
		// if no other player is Alive, check shared lives immediately; if lives remain, enter Respawning.
		st.lifeState = CoopPlayerLifeState::Downed;
		st.bleedoutRemainingMs = kDefaultBleedoutMs;
		st.reviveProgressPct = 0u;
		st.reviverPlayerId = kInvalidPlayerId;
		st.respawnDelayMs = 0u;
		st.wasBusted = false;
		st.downedPos = pos;

		if(!AnyAlivePlayer()){
			// Nobody alive to perform a VR revive — fall back immediately to Shared Life or Team Wipe.
			if(sharedLivesRemaining_ > 0u){
				--sharedLivesRemaining_;
				st.lifeState = CoopPlayerLifeState::Respawning;
				st.bleedoutRemainingMs = 0u;
				st.respawnDelayMs = kDefaultRespawnDelayMs;
			}else{
				EvaluateTeamWipe();
			}
		}
		return true;
	}

	bool OnPlayerBusted(uint8_t playerId, const Vec3 &pos)
	{
		if(!missionActive_)
			return false;
		auto it = players_.find(playerId);
		if(it == players_.end())
			return false;
		auto &st = it->second;
		if(st.lifeState == CoopPlayerLifeState::Spectating || st.lifeState == CoopPlayerLifeState::Respawning)
			return false;
		st.wasBusted = true;
		st.downedPos = pos;
		st.bleedoutRemainingMs = 0u;
		st.reviveProgressPct = 0u;
		st.reviverPlayerId = kInvalidPlayerId;
		if(sharedLivesRemaining_ > 0u){
			--sharedLivesRemaining_;
			st.lifeState = CoopPlayerLifeState::Respawning;
			st.respawnDelayMs = kDefaultRespawnDelayMs;
		}else{
			st.lifeState = CoopPlayerLifeState::Spectating;
			EvaluateTeamWipe();
		}
		return true;
	}

	CoopDownedStepEvents Step(uint32_t dtMs, const std::vector<CoopReviveActionInput> &reviveInputs)
	{
		CoopDownedStepEvents ev{};
		if(!missionActive_ || dtMs == 0u)
			return ev;

		// Map active valid revivers to downed targets.
		std::unordered_map<uint8_t, uint8_t> activeReviverForTarget;
		for(const auto &ri : reviveInputs){
			if(!ri.holdingRevive || ri.helperPlayerId == ri.targetPlayerId)
				continue;
			auto hIt = players_.find(ri.helperPlayerId);
			auto tIt = players_.find(ri.targetPlayerId);
			if(hIt == players_.end() || tIt == players_.end())
				continue;
			if(hIt->second.lifeState != CoopPlayerLifeState::Alive)
				continue;
			if(tIt->second.lifeState != CoopPlayerLifeState::Downed)
				continue;
			const float dx = ri.helperPos.x - tIt->second.downedPos.x;
			const float dy = ri.helperPos.y - tIt->second.downedPos.y;
			const float dz = ri.helperPos.z - tIt->second.downedPos.z;
			if(dx * dx + dy * dy + dz * dz <= kReviveMaxDistanceMeters * kReviveMaxDistanceMeters)
				activeReviverForTarget[ri.targetPlayerId] = ri.helperPlayerId;
		}

		for(auto &kv : players_){
			auto &st = kv.second;
			if(st.lifeState == CoopPlayerLifeState::Downed){
				auto rIt = activeReviverForTarget.find(st.playerId);
				if(rIt != activeReviverForTarget.end()){
					st.reviverPlayerId = rIt->second;
					// Pause bleedout while teammate is actively reviving.
					const uint32_t deltaPct = std::max<uint32_t>(1u, (dtMs * 100u) / kDefaultReviveHoldMs);
					const uint32_t nextPct = std::min<uint32_t>(100u, static_cast<uint32_t>(st.reviveProgressPct) + deltaPct);
					if(nextPct != st.reviveProgressPct){
						st.reviveProgressPct = static_cast<uint8_t>(nextPct);
						ev.stateChanged = true;
					}
					if(st.reviveProgressPct >= 100u){
						st.lifeState = CoopPlayerLifeState::Alive;
						st.bleedoutRemainingMs = 0u;
						st.reviveProgressPct = 0u;
						st.reviverPlayerId = kInvalidPlayerId;
						st.wasBusted = false;
						ev.revivedPlayers.push_back(st.playerId);
						ev.stateChanged = true;
					}
				}else{
					if(st.reviveProgressPct > 0u || st.reviverPlayerId != kInvalidPlayerId){
						st.reviveProgressPct = 0u;
						st.reviverPlayerId = kInvalidPlayerId;
						ev.stateChanged = true;
					}
					if(dtMs >= st.bleedoutRemainingMs){
						st.bleedoutRemainingMs = 0u;
						if(sharedLivesRemaining_ > 0u){
							--sharedLivesRemaining_;
							st.lifeState = CoopPlayerLifeState::Respawning;
							st.respawnDelayMs = kDefaultRespawnDelayMs;
						}else{
							st.lifeState = CoopPlayerLifeState::Spectating;
							ev.enteredSpectatePlayers.push_back(st.playerId);
						}
						ev.stateChanged = true;
					}else{
						st.bleedoutRemainingMs = static_cast<uint16_t>(st.bleedoutRemainingMs - dtMs);
					}
				}
			}else if(st.lifeState == CoopPlayerLifeState::Respawning){
				if(dtMs >= st.respawnDelayMs){
					st.respawnDelayMs = 0u;
					st.lifeState = CoopPlayerLifeState::Alive;
					st.wasBusted = false;
					ev.respawnedPlayers.push_back(st.playerId);
					ev.stateChanged = true;
				}else{
					st.respawnDelayMs = static_cast<uint16_t>(st.respawnDelayMs - dtMs);
				}
			}
		}

		const bool wasWiped = teamWiped_;
		EvaluateTeamWipe();
		if(teamWiped_ && !wasWiped){
			ev.teamWiped = true;
			ev.stateChanged = true;
		}
		return ev;
	}

	bool IsMissionActive() const { return missionActive_; }
	bool IsTeamWiped() const { return teamWiped_; }
	// While true, Lead's CTheScripts suppresses stock Player-0 deatharrest mission failure.
	bool ShouldSuppressMissionDeathArrest() const { return missionActive_ && !teamWiped_; }
	uint8_t SharedLivesRemaining() const { return sharedLivesRemaining_; }
	uint8_t SharedLivesMax() const { return sharedLivesMax_; }

	bool GetPlayerState(uint8_t playerId, CoopPlayerDownedState &out) const
	{
		auto it = players_.find(playerId);
		if(it == players_.end())
			return false;
		out = it->second;
		return true;
	}

	std::vector<CoopPlayerDownedState> AllStates() const
	{
		std::vector<CoopPlayerDownedState> out;
		out.reserve(players_.size());
		for(const auto &kv : players_)
			out.push_back(kv.second);
		std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
			return a.playerId < b.playerId;
		});
		return out;
	}

private:
	bool AnyAlivePlayer() const
	{
		for(const auto &kv : players_){
			if(kv.second.lifeState == CoopPlayerLifeState::Alive)
				return true;
		}
		return false;
	}

	bool AnyRespawningPlayer() const
	{
		for(const auto &kv : players_){
			if(kv.second.lifeState == CoopPlayerLifeState::Respawning)
				return true;
		}
		return false;
	}

	void EvaluateTeamWipe()
	{
		if(!missionActive_ || players_.empty()){
			teamWiped_ = false;
			return;
		}
		if(AnyAlivePlayer() || AnyRespawningPlayer()){
			teamWiped_ = false;
			return;
		}
		// Nobody is Alive or Respawning; if shared lives remain, immediately convert one Downed
		// or Spectating player into Respawning; otherwise full team wipe!
		if(sharedLivesRemaining_ > 0u){
			for(auto &kv : players_){
				--sharedLivesRemaining_;
				kv.second.lifeState = CoopPlayerLifeState::Respawning;
				kv.second.bleedoutRemainingMs = 0u;
				kv.second.respawnDelayMs = kDefaultRespawnDelayMs;
				teamWiped_ = false;
				return;
			}
		}
		teamWiped_ = true;
	}

	bool missionActive_ = false;
	uint8_t sharedLivesMax_ = 3u;
	uint8_t sharedLivesRemaining_ = 3u;
	bool teamWiped_ = false;
	std::unordered_map<uint8_t, CoopPlayerDownedState> players_;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_COOP_DOWNED_H
