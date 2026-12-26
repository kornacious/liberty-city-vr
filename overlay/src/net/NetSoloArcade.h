#pragma once
#ifndef LIBERTYVR_NET_SOLO_ARCADE_H
#define LIBERTYVR_NET_SOLO_ARCADE_H

#include "NetCoopActivities.h"
#include "NetManifest.h"
#include "NetObjectiveModes.h"
#include "NetProtocol.h"
#include "NetWaveSurvival.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace lcvr::net {

enum class SoloArcadeMode : uint8_t {
	None = 0,
	WaveSurvival = 1,
	SideActivity = 2,
	StreetRace = 3
};

inline const char *SoloArcadeModeName(SoloArcadeMode m)
{
	switch(m){
	case SoloArcadeMode::None:         return "OFF";
	case SoloArcadeMode::WaveSurvival: return "SOLO WAVE SURVIVAL";
	case SoloArcadeMode::SideActivity: return "SOLO SIDE-ACTIVITY";
	case SoloArcadeMode::StreetRace:   return "SOLO STREET RACE";
	}
	return "OFF";
}

inline const char *SoloWaveArenaDisplayName(ArenaMapId arena)
{
	if(arena == ArenaMapId::LibertyCity)
		return "HERE (CURRENT SPOT)";
	return ArenaDisplayName(arena);
}

struct SoloArcadeConfig {
	ArenaMapId waveArena = ArenaMapId::LibertyCity; // Default: fight right where you are!
	ArenaMapId raceArena = ArenaMapId::Portland;
	RaceVehicleClass raceVehicleClass = RaceVehicleClass::Sports;
	uint8_t raceLaps = 2u;
};

// Pure data-free offline Solo Arcade controller (zero sockets, zero main.scm mutations).
// Reuses the exact WaveSurvivalController, CoopActivityController, and ObjectiveModeController
// (GtaRace) state machines from Multiplayer V3 directly inside Singleplayer VR & Flatscreen.
class SoloArcadeController {
public:
	static constexpr uint8_t kSoloPlayerId = 0u;

	SoloArcadeMode ActiveMode() const { return activeMode_; }
	bool IsActive() const { return activeMode_ != SoloArcadeMode::None; }
	const SoloArcadeConfig &Config() const { return config_; }
	SoloArcadeConfig &MutableConfig() { return config_; }

	const WaveState &Wave() const { return waveCtrl_.State(); }
	const CoopActivityState &Activity() const { return activityCtrl_.State(); }
	const ObjectiveStateSnapshot &Race() const { return raceCtrl_.State(); }

	uint32_t TotalKills() const { return totalKills_; }
	uint32_t TotalCashEarned() const { return totalCashEarned_; }
	uint16_t BestWaveReached() const { return bestWaveReached_; }
	uint32_t LastRaceElapsedMs() const { return lastRaceElapsedMs_; }
	const std::string &LastNotice() const { return lastNotice_; }

	void Stop()
	{
		waveCtrl_.Reset();
		activityCtrl_.Reset();
		raceCtrl_.Reset(GameModeId::FreeRoamCoop, ArenaMapId::LibertyCity, 1u);
		activeMode_ = SoloArcadeMode::None;
		sessionStartMs_ = 0u;
		lastRaceLap_ = 0u;
		lastRaceCp_ = 1u;
		lastRaceFinished_ = false;
		lastWaveNumber_ = 0u;
		lastWaveIntermission_ = false;
		lastNotice_.clear();
	}

	bool StartWaveSurvival(ArenaMapId arena, uint32_t nowMs, bool onStoryMission)
	{
		if(onStoryMission){
			lastNotice_ = "FINISH STORY MISSION FIRST";
			return false;
		}
		Stop();
		config_.waveArena = arena;
		activeMode_ = SoloArcadeMode::WaveSurvival;
		sessionStartMs_ = nowMs;
		totalKills_ = 0u;
		totalCashEarned_ = 0u;
		waveCtrl_.Start(nowMs, 1u);
		lastWaveNumber_ = waveCtrl_.State().waveNumber;
		lastWaveIntermission_ = false;
		bestWaveReached_ = std::max<uint16_t>(bestWaveReached_, lastWaveNumber_);
		lastNotice_ = std::string("SOLO WAVE 1: ") + WaveFactionName(waveCtrl_.State().faction);
		return true;
	}

	bool StartSideActivity(CoopActivityKind kind, const Vec3 &anchorPos, uint32_t nowMs, bool onStoryMission)
	{
		if(onStoryMission){
			lastNotice_ = "FINISH STORY MISSION FIRST";
			return false;
		}
		if(kind == CoopActivityKind::None){
			Stop();
			return true;
		}
		Stop();
		if(!activityCtrl_.Start(kind, kSoloPlayerId, anchorPos, nowMs))
			return false;
		activeMode_ = SoloArcadeMode::SideActivity;
		sessionStartMs_ = nowMs;
		totalKills_ = 0u;
		totalCashEarned_ = 0u;
		lastNotice_ = std::string("SOLO ") + CoopActivityName(kind);
		return true;
	}

	bool StartStreetRace(ArenaMapId arena, RaceVehicleClass vehClass, uint8_t laps,
	                     uint32_t nowMs, bool onStoryMission)
	{
		if(onStoryMission){
			lastNotice_ = "FINISH STORY MISSION FIRST";
			return false;
		}
		Stop();
		config_.raceArena = arena;
		config_.raceVehicleClass = vehClass;
		config_.raceLaps = std::clamp<uint8_t>(laps, 1u, 5u);
		activeMode_ = SoloArcadeMode::StreetRace;
		sessionStartMs_ = nowMs;
		totalKills_ = 0u;
		totalCashEarned_ = 0u;
		lastRaceElapsedMs_ = 0u;
		raceCtrl_.Reset(GameModeId::GtaRace, arena, 1u, 1u, false, nowMs, config_.raceLaps);
		lastRaceLap_ = 0u;
		lastRaceCp_ = (raceCtrl_.State().checkpointCount > 1u) ? 1u : 0u;
		lastRaceFinished_ = false;
		lastNotice_ = std::string("SOLO STREET RACE - ") + ArenaDisplayName(arena);
		return true;
	}

	bool StepWave(uint32_t nowMs,
	              const Vec3 &playerPos,
	              bool playerAlive,
	              HostTier tier,
	              std::vector<WaveEnemySpawnSpec> &outSpawns,
	              bool &outWaveStarted,
	              bool &outWaveCleared)
	{
		outSpawns.clear();
		outWaveStarted = false;
		outWaveCleared = false;
		if(activeMode_ != SoloArcadeMode::WaveSurvival)
			return false;

		std::vector<PlayerBubbleObserver> obs;
		PlayerBubbleObserver ob{};
		ob.playerId = kSoloPlayerId;
		ob.teamId = 0u;
		ob.position = playerPos;
		ob.active = playerAlive;
		obs.push_back(ob);

		const uint16_t prevWave = waveCtrl_.State().waveNumber;
		const bool prevIntermission = waveCtrl_.State().intermission;
		const bool changed = waveCtrl_.StepAndGenerateSpawns(nowMs, tier, obs, outSpawns);
		const WaveState &ws = waveCtrl_.State();

		if(ws.waveNumber != prevWave || (prevIntermission && !ws.intermission)){
			outWaveStarted = true;
			lastWaveNumber_ = ws.waveNumber;
			bestWaveReached_ = std::max<uint16_t>(bestWaveReached_, ws.waveNumber);
		}
		if(!prevIntermission && ws.intermission && !ws.teamWiped){
			outWaveCleared = true;
		}
		lastWaveIntermission_ = ws.intermission;
		return changed;
	}

	bool RecordWaveEnemyKilled(uint32_t nowMs, uint32_t &outCashAwarded, bool &outWaveCleared)
	{
		outCashAwarded = 0u;
		outWaveCleared = false;
		if(activeMode_ != SoloArcadeMode::WaveSurvival)
			return false;
		const uint16_t waveNum = waveCtrl_.State().waveNumber;
		const bool wasIntermission = waveCtrl_.State().intermission;
		if(!waveCtrl_.RecordWaveEnemyKilled(nowMs))
			return false;
		++totalKills_;
		outCashAwarded = 150u;
		if(!wasIntermission && waveCtrl_.State().intermission && !waveCtrl_.State().teamWiped){
			outWaveCleared = true;
			outCashAwarded += 1000u * static_cast<uint32_t>(std::max<uint16_t>(1u, waveNum));
		}
		totalCashEarned_ += outCashAwarded;
		return true;
	}

	bool RecordWaveEnemyDespawned()
	{
		if(activeMode_ != SoloArcadeMode::WaveSurvival)
			return false;
		return waveCtrl_.RecordWaveEnemyDespawnedWithoutKill();
	}

	bool RecordWavePlayerDeath(uint32_t nowMs)
	{
		if(activeMode_ != SoloArcadeMode::WaveSurvival)
			return false;
		return waveCtrl_.RecordPlayerDeath(nowMs);
	}

	bool StepSideActivity(uint32_t nowMs,
	                      const Vec3 &playerPos,
	                      bool playerAlive,
	                      bool inVehicle,
	                      uint32_t &outCashAwarded)
	{
		outCashAwarded = 0u;
		if(activeMode_ != SoloArcadeMode::SideActivity)
			return false;
		std::vector<CoopActivityPlayerInput> players;
		players.push_back({ kSoloPlayerId, playerPos, playerAlive, inVehicle });
		const bool changed = activityCtrl_.Step(nowMs, players, outCashAwarded);
		totalCashEarned_ += outCashAwarded;
		if(!activityCtrl_.State().active){
			if(activityCtrl_.State().completed){
				lastNotice_ = std::string("COMPLETE! +$") + std::to_string(activityCtrl_.State().totalRewardCash);
			}else if(activityCtrl_.State().failed){
				lastNotice_ = "TIME UP - ACTIVITY FAILED";
			}
			activeMode_ = SoloArcadeMode::None;
		}
		return changed;
	}

	bool RecordSideActivityEvent(CoopActivityKind kind,
	                             const Vec3 &eventPos,
	                             uint32_t nowMs,
	                             uint32_t &outCashAwarded)
	{
		outCashAwarded = 0u;
		if(activeMode_ != SoloArcadeMode::SideActivity)
			return false;
		const bool hit = activityCtrl_.RecordProgressEvent(kind, eventPos, nowMs, outCashAwarded);
		if(hit){
			++totalKills_;
			totalCashEarned_ += outCashAwarded;
			if(!activityCtrl_.State().active && activityCtrl_.State().completed){
				lastNotice_ = std::string("COMPLETE! +$") + std::to_string(activityCtrl_.State().totalRewardCash);
				activeMode_ = SoloArcadeMode::None;
			}
		}
		return hit;
	}

	bool StepStreetRace(uint32_t nowMs,
	                    const Vec3 &playerPos,
	                    bool playerAlive,
	                    bool inVehicle,
	                    uint8_t vehicleSeat,
	                    uint32_t &outCashAwarded,
	                    bool &outCheckpointHit,
	                    bool &outRaceFinished)
	{
		outCashAwarded = 0u;
		outCheckpointHit = false;
		outRaceFinished = false;
		if(activeMode_ != SoloArcadeMode::StreetRace)
			return false;

		std::vector<ObjectivePlayerInput> players;
		players.push_back({ kSoloPlayerId, 0u, playerPos, playerAlive, inVehicle, vehicleSeat });
		std::vector<ObjectiveScoreAward> awards;
		const bool changed = raceCtrl_.Step(nowMs, players, awards);

		const auto &rs = raceCtrl_.State();
		uint8_t curLap = lastRaceLap_;
		uint8_t curCp = lastRaceCp_;
		for(const auto &rp : rs.raceProgress){
			if(rp.playerId == kSoloPlayerId){
				curLap = rp.lap;
				curCp = rp.nextCheckpoint;
				break;
			}
		}
		if(curLap != lastRaceLap_ || curCp != lastRaceCp_){
			outCheckpointHit = true;
			outCashAwarded += 250u;
			lastRaceLap_ = curLap;
			lastRaceCp_ = curCp;
		}
		if(rs.roundEnded && !lastRaceFinished_){
			lastRaceFinished_ = true;
			outRaceFinished = true;
			lastRaceElapsedMs_ = (nowMs >= sessionStartMs_) ? (nowMs - sessionStartMs_) : 0u;
			outCashAwarded += 2500u * static_cast<uint32_t>(std::max<uint8_t>(1u, rs.targetLaps));
			const unsigned secs = lastRaceElapsedMs_ / 1000u;
			char buf[80];
			std::snprintf(buf, sizeof(buf), "SOLO RACE FINISH! %u:%02u (+$%u)",
			              secs / 60u, secs % 60u, unsigned(outCashAwarded));
			lastNotice_ = buf;
			activeMode_ = SoloArcadeMode::None;
		}
		totalCashEarned_ += outCashAwarded;
		return changed || outCheckpointHit || outRaceFinished;
	}

	void GetCurrentRaceProgress(uint8_t &outLap, uint8_t &outNextCp, uint8_t &outTotalCps, uint8_t &outTargetLaps) const
	{
		const auto &rs = raceCtrl_.State();
		outTotalCps = rs.checkpointCount;
		outTargetLaps = rs.targetLaps;
		outLap = 0u;
		outNextCp = (rs.checkpointCount > 1u) ? 1u : 0u;
		for(const auto &rp : rs.raceProgress){
			if(rp.playerId == kSoloPlayerId){
				outLap = rp.lap;
				outNextCp = rp.nextCheckpoint % std::max<uint8_t>(1u, rs.checkpointCount);
				break;
			}
		}
	}

	std::string FormatSummary(uint32_t nowMs) const
	{
		char buf[128]{};
		switch(activeMode_){
		case SoloArcadeMode::WaveSurvival: {
			const WaveState &ws = waveCtrl_.State();
			if(ws.intermission){
				const uint32_t remSec = (ws.nextTransitionMs > nowMs)
					? ((ws.nextTransitionMs - nowMs + 999u) / 1000u) : 0u;
				if(ws.teamWiped){
					std::snprintf(buf, sizeof(buf), "WAVE OVER (WAVE %u) | RESTART IN %us",
					              unsigned(ws.waveNumber), unsigned(remSec));
				}else{
					std::snprintf(buf, sizeof(buf), "WAVE %u CLEARED! NEXT IN %us | $%u",
					              unsigned(ws.waveNumber), unsigned(remSec), unsigned(totalCashEarned_));
				}
			}else{
				std::snprintf(buf, sizeof(buf), "WAVE %u (%s) | %u/%u LEFT | LIVES:%u | $%u",
				              unsigned(ws.waveNumber), WaveFactionName(ws.faction),
				              unsigned(ws.remainingAlive), unsigned(ws.totalEnemies),
				              unsigned(ws.teamLivesRemaining), unsigned(totalCashEarned_));
			}
			return buf;
		}
		case SoloArcadeMode::SideActivity:
			return FormatCoopActivitySummary(activityCtrl_.State());
		case SoloArcadeMode::StreetRace: {
			uint8_t lap = 0u, nextCp = 0u, totalCps = 1u, targetLaps = 1u;
			GetCurrentRaceProgress(lap, nextCp, totalCps, targetLaps);
			const uint32_t elapsedSec = (nowMs >= sessionStartMs_) ? ((nowMs - sessionStartMs_) / 1000u) : 0u;
			const unsigned shownCp = (nextCp == 0u) ? unsigned(totalCps) : unsigned(nextCp);
			std::snprintf(buf, sizeof(buf), "RACE LAP %u/%u | CP %u/%u | %u:%02u",
			              unsigned(std::min<uint8_t>(lap + 1u, targetLaps)),
			              unsigned(targetLaps),
			              shownCp, unsigned(totalCps),
			              unsigned(elapsedSec / 60u), unsigned(elapsedSec % 60u));
			return buf;
		}
		case SoloArcadeMode::None:
		default:
			return {};
		}
	}

private:
	SoloArcadeMode activeMode_ = SoloArcadeMode::None;
	SoloArcadeConfig config_{};
	WaveSurvivalController waveCtrl_{};
	CoopActivityController activityCtrl_{};
	ObjectiveModeController raceCtrl_{};

	uint32_t sessionStartMs_ = 0u;
	uint32_t totalKills_ = 0u;
	uint32_t totalCashEarned_ = 0u;
	uint16_t bestWaveReached_ = 0u;
	uint32_t lastRaceElapsedMs_ = 0u;

	uint8_t lastRaceLap_ = 0u;
	uint8_t lastRaceCp_ = 1u;
	bool lastRaceFinished_ = false;
	uint16_t lastWaveNumber_ = 0u;
	bool lastWaveIntermission_ = false;
	std::string lastNotice_;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_SOLO_ARCADE_H
