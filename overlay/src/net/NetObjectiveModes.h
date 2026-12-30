#pragma once
#ifndef LIBERTYVR_NET_OBJECTIVE_MODES_H
#define LIBERTYVR_NET_OBJECTIVE_MODES_H

#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace lcvr::net {

struct ObjectivePlayerInput {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	Vec3 position{};
	bool alive = true;
	bool inVehicle = false;
	uint8_t vehicleSeat = 7u; // 0 = driver, 1..3 = passenger, 7 = on-foot
};

struct ObjectiveScoreAward {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	uint32_t points = 0;
};

enum class CtfFlagStatus : uint8_t {
	AtBase = 0,
	Carried = 1,
	Dropped = 2
};

struct RacePlayerProgress {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t lap = 0;
	uint8_t nextCheckpoint = 0;
};

struct CrewSeatAssignment {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	uint8_t crewCarIndex = 0; // 0 = first 4-door crew car for that team, 1 = second (players 4..7), etc.
	uint8_t seatIndex = 0;    // 0 = Driver, 1..3 = Passenger (Boss gets seat 1 when >=2 Crooks!)
};

struct ObjectiveStateSnapshot {
	GameModeId mode = GameModeId::FreeRoamNoTraffic;
	ArenaMapId arena = ArenaMapId::LibertyCity;
	bool roundEnded = false;
	uint8_t winnerIdOrTeam = kInvalidPlayerId;
	uint16_t roundNumber = 1;
	Vec3 primaryObjectivePos{};

	// FEN_TY4: Stash the Cash
	std::array<Vec3, 4> cashPositions{};
	std::array<uint16_t, 4> cashValues{ 500, 500, 500, 500 };
	uint8_t activeCashMask = 0;
	Vec3 stashZonePos{};
	std::array<uint16_t, 32> playerCarriedCash{};
	std::array<uint32_t, 32> playerBankedCash{};
	uint16_t cashWinTarget = 2500;

	// FEN_TY5: Capture the Flag
	std::array<Vec3, 2> basePos{};
	std::array<Vec3, 2> flagPos{};
	std::array<CtfFlagStatus, 2> flagStatus{ CtfFlagStatus::AtBase, CtfFlagStatus::AtBase };
	std::array<uint8_t, 2> carrierPlayerId{ kInvalidPlayerId, kInvalidPlayerId };
	std::array<uint8_t, 2> teamCaptures{ 0, 0 };
	uint8_t captureLimit = 3;

	// FEN_TY6: Rat Race (Keepaway)
	uint8_t ratCarrierPlayerId = kInvalidPlayerId;
	Vec3 ratPos{};
	std::array<uint16_t, 32> ratHoldScores{};
	uint16_t ratTargetScore = 60; // 60 seconds of hold time (+1/sec)

	// FEN_TY7: Domination (5 zones A-E, Battlefront 30s/60s capture + 30s 5-cap lockdown)
	static constexpr size_t kDomZoneCount = 5u;
	std::array<Vec3, kDomZoneCount> domZonePos{};
	std::array<uint8_t, kDomZoneCount> domOwnerTeam{ 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu };
	std::array<int8_t, kDomZoneCount> domProgress{ 0, 0, 0, 0, 0 }; // -100 = Team 0 (Red), 0 = Neutral, +100 = Team 1 (Blue)
	std::array<uint16_t, 2> domTeamScore{ 0, 0 };
	uint16_t domTargetScore = 1800; // +5/sec per zone (3 zones = 15 pts/s -> ~2-5 min 5-zone match) + 30s total-domination lockdown win
	uint8_t domLockdownTeam = kInvalidPlayerId;
	uint16_t domLockdownRemainingSec = 0;
	uint8_t domContestedMask = 0; // Bit z set when both Red & Blue stand inside Zone z simultaneously

	// GtaRace (up to 12 main-road checkpoints forming a true street lap)
	uint8_t checkpointCount = 6;
	uint8_t targetLaps = 2;
	std::array<Vec3, 12> checkpoints{};
	std::vector<RacePlayerProgress> raceProgress;

	// CopsAndCrooks (multi-round series + sudden-death bonus tiebreaker + Captain intel + A -> Mid -> B layout)
	uint8_t bossPlayerId = kInvalidPlayerId;
	uint8_t captainPlayerId = kInvalidPlayerId;
	bool captainAlive = true;
	bool bossIntelStale = false;
	Vec3 crooksSpawnPos{};
	Vec3 copsSpawnPos{};
	Vec3 getawayPos{};
	Vec3 bossPos{};
	Vec3 bossLastKnownPos{};
	bool bothTeamsPresent = false;
	uint8_t targetRounds = 6;
	std::array<uint8_t, 2> teamRoundWins{ 0, 0 }; // [0]=Crooks, [1]=Cops
	bool isBonusTiebreakerRound = false;
	bool matchComplete = false;
	uint8_t matchWinnerTeam = kInvalidPlayerId;
	std::vector<CrewSeatAssignment> crewAssignments;

	void Encode(ByteWriter &w) const
	{
		w.WriteU8(static_cast<uint8_t>(mode));
		w.WriteU8(static_cast<uint8_t>(arena));
		w.WriteU8(roundEnded ? 1u : 0u);
		w.WriteU8(winnerIdOrTeam);
		w.WriteU16(roundNumber);
		w.WriteF32(primaryObjectivePos.x);
		w.WriteF32(primaryObjectivePos.y);
		w.WriteF32(primaryObjectivePos.z);

		switch(mode){
		case GameModeId::FenTy4_StashTheCash: {
			w.WriteU8(activeCashMask);
			w.WriteU16(cashWinTarget);
			w.WriteF32(stashZonePos.x);
			w.WriteF32(stashZonePos.y);
			w.WriteF32(stashZonePos.z);
			for(size_t i = 0; i < 4; ++i){
				w.WriteF32(cashPositions[i].x);
				w.WriteF32(cashPositions[i].y);
				w.WriteF32(cashPositions[i].z);
				w.WriteU16(cashValues[i]);
			}
			std::vector<uint8_t> carriers;
			for(uint8_t pid = 0; pid < 32; ++pid){
				if(playerCarriedCash[pid] > 0 || playerBankedCash[pid] > 0)
					carriers.push_back(pid);
			}
			w.WriteU8(static_cast<uint8_t>(carriers.size()));
			for(uint8_t pid : carriers){
				w.WriteU8(pid);
				w.WriteU16(playerCarriedCash[pid]);
				w.WriteU32(playerBankedCash[pid]);
			}
			break;
		}
		case GameModeId::FenTy5_CaptureTheFlag: {
			w.WriteU8(captureLimit);
			for(int t = 0; t < 2; ++t){
				w.WriteF32(basePos[t].x);
				w.WriteF32(basePos[t].y);
				w.WriteF32(basePos[t].z);
				w.WriteF32(flagPos[t].x);
				w.WriteF32(flagPos[t].y);
				w.WriteF32(flagPos[t].z);
				w.WriteU8(static_cast<uint8_t>(flagStatus[t]));
				w.WriteU8(carrierPlayerId[t]);
				w.WriteU8(teamCaptures[t]);
			}
			break;
		}
		case GameModeId::FenTy6_RatRace: {
			w.WriteU8(ratCarrierPlayerId);
			w.WriteU16(ratTargetScore);
			w.WriteF32(ratPos.x);
			w.WriteF32(ratPos.y);
			w.WriteF32(ratPos.z);
			std::vector<uint8_t> scorers;
			for(uint8_t pid = 0; pid < 32; ++pid){
				if(ratHoldScores[pid] > 0) scorers.push_back(pid);
			}
			w.WriteU8(static_cast<uint8_t>(scorers.size()));
			for(uint8_t pid : scorers){
				w.WriteU8(pid);
				w.WriteU16(ratHoldScores[pid]);
			}
			break;
		}
		case GameModeId::FenTy7_Domination: {
			w.WriteU16(domTargetScore);
			w.WriteU16(domTeamScore[0]);
			w.WriteU16(domTeamScore[1]);
			w.WriteU8(domLockdownTeam);
			w.WriteU16(domLockdownRemainingSec);
			w.WriteU8(domContestedMask);
			for(size_t z = 0; z < kDomZoneCount; ++z){
				w.WriteF32(domZonePos[z].x);
				w.WriteF32(domZonePos[z].y);
				w.WriteF32(domZonePos[z].z);
				w.WriteU8(domOwnerTeam[z]);
				w.WriteI8(domProgress[z]);
			}
			break;
		}
		case GameModeId::GtaRace: {
			const uint8_t cpCount = std::min<uint8_t>(12u, checkpointCount);
			w.WriteU8(cpCount);
			w.WriteU8(targetLaps);
			for(uint8_t i = 0; i < cpCount; ++i){
				w.WriteF32(checkpoints[i].x);
				w.WriteF32(checkpoints[i].y);
				w.WriteF32(checkpoints[i].z);
			}
			const uint8_t rpCount = static_cast<uint8_t>(std::min<size_t>(32u, raceProgress.size()));
			w.WriteU8(rpCount);
			for(uint8_t i = 0; i < rpCount; ++i){
				w.WriteU8(raceProgress[i].playerId);
				w.WriteU8(raceProgress[i].lap);
				w.WriteU8(raceProgress[i].nextCheckpoint);
			}
			break;
		}
		case GameModeId::CopsAndCrooks: {
			w.WriteU8(bossPlayerId);
			w.WriteF32(getawayPos.x);
			w.WriteF32(getawayPos.y);
			w.WriteF32(getawayPos.z);
			w.WriteF32(bossPos.x);
			w.WriteF32(bossPos.y);
			w.WriteF32(bossPos.z);
			const uint8_t cncFlags = static_cast<uint8_t>(
				(bothTeamsPresent ? 1u : 0u) |
				(captainAlive ? 2u : 0u) |
				(bossIntelStale ? 4u : 0u) |
				(isBonusTiebreakerRound ? 8u : 0u) |
				(matchComplete ? 16u : 0u));
			w.WriteU8(cncFlags);
			const uint8_t caCount = static_cast<uint8_t>(std::min<size_t>(32u, crewAssignments.size()));
			w.WriteU8(caCount);
			for(uint8_t i = 0; i < caCount; ++i){
				w.WriteU8(crewAssignments[i].playerId);
				w.WriteU8(crewAssignments[i].teamId);
				w.WriteU8(crewAssignments[i].crewCarIndex);
				w.WriteU8(crewAssignments[i].seatIndex);
			}
			w.WriteU8(captainPlayerId);
			w.WriteF32(bossLastKnownPos.x);
			w.WriteF32(bossLastKnownPos.y);
			w.WriteF32(bossLastKnownPos.z);
			w.WriteU8(targetRounds);
			w.WriteU8(teamRoundWins[0]);
			w.WriteU8(teamRoundWins[1]);
			w.WriteU8(matchWinnerTeam);
			w.WriteF32(crooksSpawnPos.x);
			w.WriteF32(crooksSpawnPos.y);
			w.WriteF32(crooksSpawnPos.z);
			w.WriteF32(copsSpawnPos.x);
			w.WriteF32(copsSpawnPos.y);
			w.WriteF32(copsSpawnPos.z);
			break;
		}
		default:
			break;
		}
	}

	bool Decode(ByteReader &r)
	{
		uint8_t modeRaw = 0, arenaRaw = 0, endedRaw = 0;
		if(!r.ReadU8(modeRaw) || !r.ReadU8(arenaRaw) || !r.ReadU8(endedRaw) ||
		   !r.ReadU8(winnerIdOrTeam) || !r.ReadU16(roundNumber) ||
		   !r.ReadF32(primaryObjectivePos.x) || !r.ReadF32(primaryObjectivePos.y) || !r.ReadF32(primaryObjectivePos.z))
			return false;
		mode = static_cast<GameModeId>(modeRaw);
		arena = static_cast<ArenaMapId>(arenaRaw);
		roundEnded = (endedRaw != 0);

		playerCarriedCash.fill(0);
		playerBankedCash.fill(0);
		ratHoldScores.fill(0);
		raceProgress.clear();
		crewAssignments.clear();

		switch(mode){
		case GameModeId::FenTy4_StashTheCash: {
			if(!r.ReadU8(activeCashMask) || !r.ReadU16(cashWinTarget) ||
			   !r.ReadF32(stashZonePos.x) || !r.ReadF32(stashZonePos.y) || !r.ReadF32(stashZonePos.z))
				return false;
			for(size_t i = 0; i < 4; ++i){
				if(!r.ReadF32(cashPositions[i].x) || !r.ReadF32(cashPositions[i].y) || !r.ReadF32(cashPositions[i].z) ||
				   !r.ReadU16(cashValues[i]))
					return false;
			}
			uint8_t count = 0;
			if(!r.ReadU8(count) || count > 32u) return false;
			for(uint8_t i = 0; i < count; ++i){
				uint8_t pid = 0;
				uint16_t carried = 0;
				uint32_t banked = 0;
				if(!r.ReadU8(pid) || !r.ReadU16(carried) || !r.ReadU32(banked))
					return false;
				if(pid < 32u){
					playerCarriedCash[pid] = carried;
					playerBankedCash[pid] = banked;
				}
			}
			return true;
		}
		case GameModeId::FenTy5_CaptureTheFlag: {
			if(!r.ReadU8(captureLimit)) return false;
			for(int t = 0; t < 2; ++t){
				uint8_t st = 0;
				if(!r.ReadF32(basePos[t].x) || !r.ReadF32(basePos[t].y) || !r.ReadF32(basePos[t].z) ||
				   !r.ReadF32(flagPos[t].x) || !r.ReadF32(flagPos[t].y) || !r.ReadF32(flagPos[t].z) ||
				   !r.ReadU8(st) || !r.ReadU8(carrierPlayerId[t]) || !r.ReadU8(teamCaptures[t]))
					return false;
				flagStatus[t] = static_cast<CtfFlagStatus>(std::min<uint8_t>(2u, st));
			}
			return true;
		}
		case GameModeId::FenTy6_RatRace: {
			if(!r.ReadU8(ratCarrierPlayerId) || !r.ReadU16(ratTargetScore) ||
			   !r.ReadF32(ratPos.x) || !r.ReadF32(ratPos.y) || !r.ReadF32(ratPos.z))
				return false;
			uint8_t count = 0;
			if(!r.ReadU8(count) || count > 32u) return false;
			for(uint8_t i = 0; i < count; ++i){
				uint8_t pid = 0;
				uint16_t sc = 0;
				if(!r.ReadU8(pid) || !r.ReadU16(sc)) return false;
				if(pid < 32u) ratHoldScores[pid] = sc;
			}
			return true;
		}
		case GameModeId::FenTy7_Domination: {
			if(!r.ReadU16(domTargetScore) || !r.ReadU16(domTeamScore[0]) || !r.ReadU16(domTeamScore[1]) ||
			   !r.ReadU8(domLockdownTeam) || !r.ReadU16(domLockdownRemainingSec) || !r.ReadU8(domContestedMask))
				return false;
			for(size_t z = 0; z < kDomZoneCount; ++z){
				if(!r.ReadF32(domZonePos[z].x) || !r.ReadF32(domZonePos[z].y) || !r.ReadF32(domZonePos[z].z) ||
				   !r.ReadU8(domOwnerTeam[z]) || !r.ReadI8(domProgress[z]))
					return false;
			}
			return true;
		}
		case GameModeId::GtaRace: {
			if(!r.ReadU8(checkpointCount) || !r.ReadU8(targetLaps) || checkpointCount > 12u)
				return false;
			for(uint8_t i = 0; i < checkpointCount; ++i){
				if(!r.ReadF32(checkpoints[i].x) || !r.ReadF32(checkpoints[i].y) || !r.ReadF32(checkpoints[i].z))
					return false;
			}
			uint8_t rpCount = 0;
			if(!r.ReadU8(rpCount) || rpCount > 32u) return false;
			raceProgress.reserve(rpCount);
			for(uint8_t i = 0; i < rpCount; ++i){
				RacePlayerProgress p{};
				if(!r.ReadU8(p.playerId) || !r.ReadU8(p.lap) || !r.ReadU8(p.nextCheckpoint))
					return false;
				raceProgress.push_back(p);
			}
			return true;
		}
		case GameModeId::CopsAndCrooks: {
			uint8_t cncFlags = 0;
			if(!r.ReadU8(bossPlayerId) ||
			   !r.ReadF32(getawayPos.x) || !r.ReadF32(getawayPos.y) || !r.ReadF32(getawayPos.z) ||
			   !r.ReadF32(bossPos.x) || !r.ReadF32(bossPos.y) || !r.ReadF32(bossPos.z) ||
			   !r.ReadU8(cncFlags))
				return false;
			bothTeamsPresent = (cncFlags & 1u) != 0u;
			captainAlive = (cncFlags & 2u) != 0u;
			bossIntelStale = (cncFlags & 4u) != 0u;
			isBonusTiebreakerRound = (cncFlags & 8u) != 0u;
			matchComplete = (cncFlags & 16u) != 0u;
			if(r.Remaining() >= 1u){
				uint8_t caCount = 0;
				if(!r.ReadU8(caCount) || caCount > 32u) return false;
				crewAssignments.reserve(caCount);
				for(uint8_t i = 0; i < caCount; ++i){
					CrewSeatAssignment ca{};
					if(!r.ReadU8(ca.playerId) || !r.ReadU8(ca.teamId) ||
					   !r.ReadU8(ca.crewCarIndex) || !r.ReadU8(ca.seatIndex))
						return false;
					crewAssignments.push_back(ca);
				}
			}
			if(r.Remaining() >= 17u){
				if(!r.ReadU8(captainPlayerId) ||
				   !r.ReadF32(bossLastKnownPos.x) || !r.ReadF32(bossLastKnownPos.y) || !r.ReadF32(bossLastKnownPos.z) ||
				   !r.ReadU8(targetRounds) || !r.ReadU8(teamRoundWins[0]) || !r.ReadU8(teamRoundWins[1]) ||
				   !r.ReadU8(matchWinnerTeam))
					return false;
			}else{
				captainPlayerId = kInvalidPlayerId;
				bossLastKnownPos = bossPos;
				targetRounds = 6u;
				teamRoundWins = { 0, 0 };
				matchWinnerTeam = kInvalidPlayerId;
			}
			if(r.Remaining() >= 24u){
				if(!r.ReadF32(crooksSpawnPos.x) || !r.ReadF32(crooksSpawnPos.y) || !r.ReadF32(crooksSpawnPos.z) ||
				   !r.ReadF32(copsSpawnPos.x) || !r.ReadF32(copsSpawnPos.y) || !r.ReadF32(copsSpawnPos.z))
					return false;
			}else{
				crooksSpawnPos = {};
				copsSpawnPos = {};
			}
			return true;
		}
		default:
			return true;
		}
	}
};

class ObjectiveModeController {
public:
	static constexpr uint32_t kCtfDropReturnMs = 15000u;
	static constexpr uint32_t kPostRoundIntermissionMs = 8000u;
	static constexpr uint16_t kBriefcaseValue = 500u;
	static constexpr float kDomCaptureDurationSec = 30.0f;
	static constexpr uint32_t kDomLockdownDurationMs = 30000u;

	void Reset(GameModeId mode, ArenaMapId arena, uint16_t roundNum = 1,
	           uint8_t targetRounds = 6, bool preserveSeries = false, uint32_t entropySeed = 0u,
	           uint16_t objectiveTargetOverride = 0u)
	{
		const auto prevWins = state_.teamRoundWins;
		const bool prevBonus = state_.isBonusTiebreakerRound;
		const uint32_t prevRatIdx = lastRatSpawnIdx_;
		if(objectiveTargetOverride > 0u)
			objectiveTargetOverride_ = objectiveTargetOverride;
		else if(!preserveSeries)
			objectiveTargetOverride_ = 0u;
		state_ = ObjectiveStateSnapshot{};
		state_.mode = mode;
		state_.arena = arena;
		state_.roundNumber = roundNum;
		state_.targetRounds = std::clamp<uint8_t>(targetRounds, 1u, 20u);
		if(preserveSeries){
			state_.teamRoundWins = prevWins;
			state_.isBonusTiebreakerRound = prevBonus;
		}
		lastStepMs_ = 0;
		lastScoreTickMs_ = 0;
		roundEndedAtMs_ = 0;
		flagDroppedAtMs_ = { 0, 0 };
		domProgressFloat_.fill(0.0f);
		domLockdownStartedMs_ = 0;
		resetCounter_ += 1u;

		const ArenaBounds b = GetArenaBounds(arena);
		const float r = b.openWorld ? 140.0f : std::min(b.radiusMeters * 0.65f, 140.0f);
		state_.primaryObjectivePos = { b.centerX, b.centerY, b.streetZ };

		// Curated real open-street coordinates for all playable arenas so briefcases,
		// flags (at opposite arena edges!), 5 wide-spread domination zones, randomized
		// rat-race spawns, main-road race circuits, and rotating getaway corridors stay
		// on real asphalt streets and cleanly separated from weapon/health/armour pickups.
		struct CopsAndCrooksScenario {
			Vec3 crooksSpawn{}; // Point A (one end of the zone, open public street)
			Vec3 copsSpawn{};   // Intercept Midpoint between Point A and Point B (never camping Point B!)
			Vec3 getawayPos{};  // Point B (opposite end of the zone, open public street — never gated/roof!)
		};
		struct ArenaStreetObjectives {
			bool curated = false;
			std::array<Vec3, 3> stashZones{};
			std::array<Vec3, 4> cash{};
			std::array<Vec3, 2> ctfBases{};
			std::array<Vec3, 6> ratStarts{};
			std::array<Vec3, ObjectiveStateSnapshot::kDomZoneCount> domZones{};
			std::vector<Vec3> raceLoop;
			std::array<CopsAndCrooksScenario, 4> cncScenarios{};
		};
		auto getCurated = [](ArenaMapId a) -> ArenaStreetObjectives {
			ArenaStreetObjectives o{};
			switch(a){
			case ArenaMapId::LibertyCity:
			case ArenaMapId::Portland:
				o.curated = true;
				o.stashZones = {{
					{ 1125.8f, -208.8f, 13.8f }, // Harwood North Blvd
					{ 1124.2f, -793.1f, 13.8f }, // Portland Docks Approach
					{ 880.8f,  -623.8f, 13.8f }  // Chinatown West Coast
				}};
				o.cash = {{
					{ 910.8f,  -433.8f, 13.8f }, // Red Light Main Intersection
					{ 1015.8f, -643.8f, 13.8f }, // Chinatown Plaza East
					{ 1125.8f, -593.8f, 13.8f }, // Portland View Hospital Blvd
					{ 1230.8f, -208.8f, 26.0f }  // Saint Mark's North-East Ave
				}};
				// Opposite perimeter edges of Portland: Harwood North-West vs Portland Docks South-East!
				o.ctfBases = {{
					{ 966.8f,  -205.4f, 3.8f  }, // Harwood North-West Edge (Team 0 Red)
					{ 1275.6f, -907.4f, 13.8f }  // Portland Docks South-East Edge (Team 1 Blue)
				}};
				o.ratStarts = {{
					{ 1019.8f, -496.8f, 13.8f }, // Trenton Central
					{ 953.3f,  -338.8f, 8.8f  }, // Hepburn Heights
					{ 1125.8f, -423.8f, 18.8f }, // Portland View North
					{ 1010.8f, -768.8f, 13.8f }, // Callahan Point
					{ 1195.8f, -348.8f, 23.8f }, // Saint Mark's Ave
					{ 835.8f,  -454.0f, 13.8f }  // Red Light West Coast
				}};
				o.domZones = {{
					{ 953.3f,  -338.8f, 8.8f  }, // Zone A: Hepburn Heights (NW)
					{ 1230.8f, -208.8f, 26.0f }, // Zone B: Saint Mark's (NE)
					{ 1019.8f, -496.8f, 13.8f }, // Zone C: Trenton Central (Mid)
					{ 880.8f,  -623.8f, 13.8f }, // Zone D: Chinatown West (SW)
					{ 1204.9f, -836.7f, 13.8f }  // Zone E: Portland Docks (SE)
				}};
				// Authentic GTA III Turismo-style Portland outer ring road (11 open-sky continuous clockwise PATH_CAR gates).
				o.raceLoop = {
					{ 835.8f,  -454.0f, 13.8f }, // Red Light / Chinatown West Coast Blvd (Start/Finish, heading North)
					{ 910.8f,  -433.8f, 13.8f }, // Red Light Main Intersection
					{ 953.3f,  -338.8f, 8.8f  }, // Hepburn Heights Surface Blvd
					{ 966.8f,  -205.4f, 3.8f  }, // Harwood West Curve (Head Radio)
					{ 1125.8f, -208.8f, 13.8f }, // Harwood / Saint Mark's North Blvd
					{ 1230.8f, -208.8f, 26.0f }, // Saint Mark's North-East Corner
					{ 1195.8f, -348.8f, 23.8f }, // Saint Mark's Mid Ave
					{ 1125.8f, -423.8f, 18.8f }, // Portland View North Ave
					{ 1125.8f, -593.8f, 13.8f }, // Portland View / Hospital Blvd
					{ 1050.8f, -693.8f, 13.8f }, // Trenton / Chinatown South Ave
					{ 880.8f,  -623.8f, 13.8f }  // Chinatown West Coast Straight
				};
				// 4 rotating Point A -> Midpoint Cops -> Point B open-street corridors across Portland (zero gated yards/roofs/tunnels).
				o.cncScenarios = {{
					// R1: Harwood North Surface -> Red Light/Trenton Mid -> Callahan Point South
					{ { 1125.8f, -208.8f, 13.8f }, { 1019.8f, -496.8f, 13.8f }, { 1010.8f, -768.8f, 13.8f } },
					// R2: Chinatown West South -> Portland View Mid -> Harwood North Surface
					{ { 900.8f,  -722.2f, 13.8f }, { 1050.8f, -418.8f, 13.8f }, { 1125.8f, -208.8f, 13.8f } },
					// R3: Docks Approach Rd (outside gate) -> Trenton/Red Light Mid -> Red Light / Hepburn North
					{ { 1124.2f, -793.1f, 13.8f }, { 1019.8f, -496.8f, 13.8f }, { 953.3f,  -338.8f, 8.8f  } },
					// R4: Saint Mark's North Ave -> Red Light/Trenton Mid -> Chinatown West Rd
					{ { 1230.8f, -208.8f, 26.0f }, { 1019.8f, -496.8f, 13.8f }, { 900.8f,  -722.2f, 13.8f } }
				}};
				break;
			case ArenaMapId::Chinatown:
				o.curated = true;
				o.stashZones = {{
					{ 933.3f,  -623.8f, 13.8f },
					{ 1010.8f, -768.8f, 13.8f },
					{ 1050.8f, -693.8f, 13.8f }
				}};
				o.cash = {{
					{ 900.8f,  -686.3f, 13.8f },
					{ 1015.8f, -643.8f, 13.8f },
					{ 1050.8f, -713.8f, 13.8f },
					{ 900.8f,  -711.3f, 13.8f }
				}};
				// Opposite edges of Chinatown (~195 m apart, open streets near zone border!)
				o.ctfBases = {{
					{ 900.8f,  -623.8f, 13.8f },
					{ 1050.8f, -755.0f, 13.8f }
				}};
				o.ratStarts = {{
					{ 1022.0f, -678.0f, 13.8f },
					{ 933.3f,  -623.8f, 13.8f },
					{ 1050.8f, -693.8f, 13.8f },
					{ 1010.8f, -768.8f, 13.8f },
					{ 900.8f,  -711.3f, 13.8f },
					{ 1015.8f, -643.8f, 13.8f }
				}};
				o.domZones = {{
					{ 933.3f,  -623.8f, 13.8f }, // NW Chinatown Ave
					{ 1015.8f, -643.8f, 13.8f }, // NE Plaza Street
					{ 1022.0f, -678.0f, 13.8f }, // Center
					{ 900.8f,  -711.3f, 13.8f }, // SW Coast Rd
					{ 1010.8f, -768.8f, 13.8f }  // SE Callahan Approach
				}};
				o.raceLoop = {
					{ 900.8f,  -686.3f, 13.8f },
					{ 933.3f,  -623.8f, 13.8f },
					{ 1015.8f, -643.8f, 13.8f },
					{ 1050.8f, -693.8f, 13.8f },
					{ 1010.8f, -768.8f, 13.8f },
					{ 900.8f,  -711.3f, 13.8f }
				};
				o.cncScenarios = {{
					{ { 900.8f,  -686.3f, 13.8f }, { 1022.0f, -678.0f, 13.8f }, { 1050.8f, -713.8f, 13.8f } },
					{ { 1050.8f, -713.8f, 13.8f }, { 1022.0f, -678.0f, 13.8f }, { 900.8f,  -686.3f, 13.8f } },
					{ { 1015.8f, -643.8f, 13.8f }, { 1022.0f, -678.0f, 13.8f }, { 1010.8f, -768.8f, 13.8f } },
					{ { 1010.8f, -768.8f, 13.8f }, { 1022.0f, -678.0f, 13.8f }, { 1015.8f, -643.8f, 13.8f } }
				}};
				break;
			case ArenaMapId::TheDocks:
				o.curated = true;
				o.stashZones = {{
					{ 1124.2f, -793.1f, 13.8f },
					{ 1275.6f, -907.4f, 13.8f },
					{ 1230.2f, -981.3f, 13.8f }
				}};
				o.cash = {{
					{ 1204.9f, -836.7f, 13.8f },
					{ 1247.3f, -879.1f, 13.8f },
					{ 1176.8f, -898.9f, 13.8f },
					{ 1110.8f, -948.8f, 13.8f }
				}};
				// Opposite edges of The Docks (~220 m apart!)
				o.ctfBases = {{
					{ 1124.2f, -793.1f, 13.8f },
					{ 1230.2f, -981.3f, 13.8f }
				}};
				o.ratStarts = {{
					{ 1204.9f, -836.7f, 13.8f },
					{ 1247.3f, -879.1f, 13.8f },
					{ 1176.8f, -898.9f, 13.8f },
					{ 1275.6f, -907.4f, 13.8f },
					{ 1124.2f, -793.1f, 13.8f },
					{ 1110.8f, -948.8f, 13.8f }
				}};
				o.domZones = {{
					{ 1124.2f, -793.1f, 13.8f }, // NW Approach
					{ 1204.9f, -836.7f, 13.8f }, // North Yard
					{ 1176.8f, -898.9f, 13.8f }, // West Pier
					{ 1275.6f, -907.4f, 13.8f }, // East Pier
					{ 1230.2f, -981.3f, 13.8f }  // South Berth
				}};
				o.raceLoop = {
					{ 1204.9f, -836.7f, 13.8f },
					{ 1247.3f, -879.1f, 13.8f },
					{ 1275.6f, -907.4f, 13.8f },
					{ 1230.2f, -981.3f, 13.8f },
					{ 1176.8f, -898.9f, 13.8f }
				};
				o.cncScenarios = {{
					{ { 1124.2f, -793.1f, 13.8f }, { 1204.9f, -836.7f, 13.8f }, { 1275.6f, -907.4f, 13.8f } },
					{ { 1275.6f, -907.4f, 13.8f }, { 1204.9f, -836.7f, 13.8f }, { 1124.2f, -793.1f, 13.8f } },
					{ { 1110.8f, -948.8f, 13.8f }, { 1204.9f, -836.7f, 13.8f }, { 1247.3f, -879.1f, 13.8f } },
					{ { 1247.3f, -879.1f, 13.8f }, { 1204.9f, -836.7f, 13.8f }, { 1110.8f, -948.8f, 13.8f } }
				}};
				break;
			case ArenaMapId::Staunton:
				o.curated = true;
				o.stashZones = {{
					{ 165.0f,  -403.6f,  20.6f },
					{ 349.0f,  -816.3f,  27.4f },
					{ 199.3f,  -1521.4f, 25.0f }
				}};
				o.cash = {{
					{ 93.5f,   -941.5f,  25.0f },
					{ 306.8f,  -1166.1f, 24.9f },
					{ 41.8f,   -1273.9f, 25.1f },
					{ 330.2f,  -401.4f,  22.1f }
				}};
				// Opposite edges of Staunton Island: Fort Staunton North vs Bedford Point South!
				o.ctfBases = {{
					{ 184.8f,  -56.4f,   19.6f },
					{ 199.3f,  -1521.4f, 25.0f }
				}};
				o.ratStarts = {{
					{ 121.8f,  -696.4f,  25.0f },
					{ 349.0f,  -816.3f,  27.4f },
					{ 93.5f,   -941.5f,  25.0f },
					{ 306.8f,  -1166.1f, 24.9f },
					{ 165.0f,  -403.6f,  20.6f },
					{ 41.8f,   -1273.9f, 25.1f }
				}};
				o.domZones = {{
					{ 184.8f,  -56.4f,   19.6f }, // Zone A: Fort Staunton North
					{ 505.8f,  -504.1f,  26.2f }, // Zone B: Newport East Waterfront
					{ 121.8f,  -696.4f,  25.0f }, // Zone C: Belleville Central
					{ 306.8f,  -1166.1f, 24.9f }, // Zone D: Torrington Casino Blvd
					{ 146.8f,  -1579.8f, 25.0f }  // Zone E: Bedford Point South
				}};
				// Staunton Island Grand Avenue 10-checkpoint verified open-sky PATH_CAR road circuit.
				o.raceLoop = {
					{ 93.5f,   -941.5f,  25.0f }, // Belleville South Main Ave
					{ 121.8f,  -696.4f,  25.0f }, // Belleville East Blvd
					{ 165.0f,  -403.6f,  20.6f }, // Liberty Campus / Carson Ave
					{ 330.2f,  -401.4f,  22.1f }, // Fort Staunton / Newport North
					{ 564.0f,  -401.7f,  20.0f }, // Newport North-East Waterfront Turn
					{ 505.8f,  -504.1f,  26.2f }, // Newport East Waterfront Hwy
					{ 349.0f,  -816.3f,  27.4f }, // Newport Central Highway
					{ 306.8f,  -1166.1f, 24.9f }, // Torrington / Casino Blvd
					{ 199.3f,  -1521.4f, 25.0f }, // Bedford Point South Loop
					{ 41.8f,   -1273.9f, 25.1f }  // Belleville West Ave
				};
				// 4 rotating Point A -> Midpoint Cops -> Point B open-street corridors across Staunton Island.
				o.cncScenarios = {{
					// R1: Bedford Point South -> Belleville Central Mid -> Liberty Campus North
					{ { 199.3f, -1521.4f, 25.0f }, { 121.8f, -801.4f,  25.0f }, { 165.0f, -403.6f,  20.6f } },
					// R2: Fort Staunton North -> Newport Central Mid -> Bedford Point South
					{ { 330.2f, -401.4f,  22.1f }, { 306.8f, -1041.5f, 24.9f }, { 199.3f, -1521.4f, 25.0f } },
					// R3: Belleville West Open Ave -> Belleville South Mid -> Torrington East Ave
					{ { -8.2f,  -668.8f,  25.0f }, { 93.5f,  -941.5f,  25.0f }, { 376.6f, -1226.3f, 25.0f } },
					// R4: Torrington South -> Newport Mid Highway -> Fort Staunton / Carson North
					{ { 376.6f, -1226.3f, 25.0f }, { 349.0f, -816.3f,  27.4f }, { 184.8f, -56.4f,   19.6f } }
				}};
				break;
			case ArenaMapId::TheTower:
				o.curated = true;
				o.stashZones = {{
					{ 76.8f,  -1471.4f, 25.0f },
					{ 146.8f, -1579.8f, 25.0f },
					{ 41.8f,  -1556.4f, 25.0f }
				}};
				o.cash = {{
					{ 41.8f,  -1506.4f, 25.0f },
					{ 146.9f, -1546.4f, 25.0f },
					{ 76.8f,  -1611.4f, 25.0f },
					{ 105.0f, -1518.0f, 25.0f }
				}};
				// Opposite perimeter edges of The Tower!
				o.ctfBases = {{
					{ 41.8f,  -1475.0f, 25.0f },
					{ 146.8f, -1605.0f, 25.0f }
				}};
				o.ratStarts = {{
					{ 41.8f,  -1506.4f, 25.0f },
					{ 76.8f,  -1471.4f, 25.0f },
					{ 146.9f, -1546.4f, 25.0f },
					{ 146.8f, -1579.8f, 25.0f },
					{ 76.8f,  -1611.4f, 25.0f },
					{ 41.8f,  -1556.4f, 25.0f }
				}};
				o.domZones = {{
					{ 41.8f,  -1506.4f, 25.0f },
					{ 76.8f,  -1471.4f, 25.0f },
					{ 146.9f, -1546.4f, 25.0f },
					{ 76.8f,  -1611.4f, 25.0f },
					{ 41.8f,  -1556.4f, 25.0f }
				}};
				o.raceLoop = {
					{ 41.8f,   -1506.4f, 25.0f },
					{ 76.8f,   -1471.4f, 25.0f },
					{ 146.9f,  -1546.4f, 25.0f },
					{ 146.8f,  -1579.8f, 25.0f },
					{ 76.8f,   -1611.4f, 25.0f },
					{ 41.8f,   -1556.4f, 25.0f }
				};
				o.cncScenarios = {{
					{ { 41.8f,  -1506.4f, 25.0f }, { 146.9f, -1546.4f, 25.0f }, { 146.8f, -1579.8f, 25.0f } },
					{ { 146.8f, -1579.8f, 25.0f }, { 41.8f,  -1556.4f, 25.0f }, { 41.8f,  -1506.4f, 25.0f } },
					{ { 76.8f,  -1471.4f, 25.0f }, { 41.8f,  -1556.4f, 25.0f }, { 76.8f,  -1611.4f, 25.0f } },
					{ { 76.8f,  -1611.4f, 25.0f }, { 146.9f, -1546.4f, 25.0f }, { 76.8f,  -1471.4f, 25.0f } }
				}};
				break;
			case ArenaMapId::BellevillePark:
				o.curated = true;
				o.stashZones = {{
					{ -8.2f,  -668.8f, 25.0f },
					{ 121.8f, -801.4f, 25.0f },
					{ 101.8f, -541.4f, 25.0f }
				}};
				o.cash = {{
					{ 121.8f, -696.4f, 25.0f },
					{ -8.2f,  -781.3f, 25.0f },
					{ 20.1f,  -921.4f, 25.0f },
					{ 38.75f, -725.375f, 22.8f }
				}};
				// Opposite perimeter edges of Belleville Park (~285 m apart!)
				o.ctfBases = {{
					{ -8.2f,  -668.8f, 25.0f },
					{ 121.8f, -845.0f, 25.0f }
				}};
				o.ratStarts = {{
					{ 38.75f, -725.375f, 22.8f },
					{ -8.2f,  -668.8f,   25.0f },
					{ 121.8f, -696.4f,   25.0f },
					{ 121.8f, -801.4f,   25.0f },
					{ -8.2f,  -781.3f,   25.0f },
					{ 101.8f, -595.0f,   25.0f }
				}};
				o.domZones = {{
					{ -8.2f,  -668.8f,   25.0f },
					{ 121.8f, -645.0f,   25.0f },
					{ 38.75f, -725.375f, 22.8f },
					{ -8.2f,  -781.3f,   25.0f },
					{ 121.8f, -801.4f,   25.0f }
				}};
				o.raceLoop = {
					{ -8.2f,  -668.8f, 25.0f },
					{ 101.8f, -541.4f, 25.0f },
					{ 121.8f, -696.4f, 25.0f },
					{ 121.8f, -801.4f, 25.0f },
					{ 20.1f,  -921.4f, 25.0f },
					{ -8.2f,  -781.3f, 25.0f }
				};
				o.cncScenarios = {{
					{ { -8.2f,  -668.8f, 25.0f }, { 121.8f, -736.4f, 25.0f }, { 121.8f, -801.4f, 25.0f } },
					{ { 121.8f, -801.4f, 25.0f }, { -8.2f,  -726.3f, 25.0f }, { -8.2f,  -668.8f, 25.0f } },
					{ { 121.8f, -696.4f, 25.0f }, { -8.2f,  -726.3f, 25.0f }, { -8.2f,  -781.3f, 25.0f } },
					{ { -8.2f,  -781.3f, 25.0f }, { 121.8f, -736.4f, 25.0f }, { 121.8f, -696.4f, 25.0f } }
				}};
				break;
			case ArenaMapId::FortStaunton:
				o.curated = true;
				o.stashZones = {{
					{ 106.8f, -36.4f,  15.0f },
					{ 251.8f, -192.2f, 20.2f },
					{ 106.8f, -136.4f, 15.0f }
				}};
				o.cash = {{
					{ 184.8f, -56.4f,  19.6f },
					{ 251.8f, -95.1f,  20.0f },
					{ 179.6f, -207.1f, 16.7f },
					{ 138.0f, -110.0f, 16.2f }
				}};
				// Opposite perimeter edges of Fort Staunton (~215 m apart!)
				o.ctfBases = {{
					{ 106.8f, -36.4f,  15.0f },
					{ 251.8f, -192.2f, 20.2f }
				}};
				o.ratStarts = {{
					{ 184.8f, -56.4f,  19.6f },
					{ 251.8f, -95.1f,  20.0f },
					{ 251.8f, -192.2f, 20.2f },
					{ 179.6f, -207.1f, 16.7f },
					{ 106.8f, -136.4f, 15.0f },
					{ 106.8f, -36.4f,  15.0f }
				}};
				o.domZones = {{
					{ 106.8f, -36.4f,  15.0f },
					{ 184.8f, -56.4f,  19.6f },
					{ 251.8f, -95.1f,  20.0f },
					{ 106.8f, -136.4f, 15.0f },
					{ 251.8f, -192.2f, 20.2f }
				}};
				o.raceLoop = {
					{ 106.8f, -36.4f,  15.0f },
					{ 184.8f, -56.4f,  19.6f },
					{ 251.8f, -95.1f,  20.0f },
					{ 251.8f, -192.2f, 20.2f },
					{ 179.6f, -207.1f, 16.7f },
					{ 106.8f, -136.4f, 15.0f }
				};
				o.cncScenarios = {{
					{ { 106.8f, -36.4f,  15.0f }, { 184.8f, -56.4f,  19.6f }, { 251.8f, -192.2f, 20.2f } },
					{ { 251.8f, -192.2f, 20.2f }, { 179.6f, -207.1f, 16.7f }, { 106.8f, -36.4f,  15.0f } },
					{ { 251.8f, -95.1f,  20.0f }, { 184.8f, -56.4f,  19.6f }, { 106.8f, -136.4f, 15.0f } },
					{ { 106.8f, -136.4f, 15.0f }, { 179.6f, -207.1f, 16.7f }, { 251.8f, -95.1f,  20.0f } }
				}};
				break;
			case ArenaMapId::Torrington:
				o.curated = true;
				o.stashZones = {{
					{ 256.8f, -1041.4f, 25.0f },
					{ 376.6f, -1226.3f, 25.0f },
					{ 306.8f, -1126.5f, 24.9f }
				}};
				o.cash = {{
					{ 306.8f, -1041.5f, 24.9f },
					{ 286.8f, -1111.4f, 24.9f },
					{ 306.9f, -1191.9f, 25.1f },
					{ 355.0f, -1135.0f, 25.0f }
				}};
				// Opposite perimeter edges of Torrington (~220 m apart!)
				o.ctfBases = {{
					{ 256.8f, -1041.4f, 25.0f },
					{ 376.6f, -1226.3f, 25.0f }
				}};
				o.ratStarts = {{
					{ 306.8f, -1126.5f, 24.9f },
					{ 256.8f, -1041.4f, 25.0f },
					{ 306.8f, -1041.5f, 24.9f },
					{ 376.6f, -1226.3f, 25.0f },
					{ 306.9f, -1191.9f, 25.1f },
					{ 286.8f, -1111.4f, 24.9f }
				}};
				o.domZones = {{
					{ 256.8f, -1041.4f, 25.0f },
					{ 306.8f, -1041.5f, 24.9f },
					{ 286.8f, -1111.4f, 24.9f },
					{ 306.9f, -1191.9f, 25.1f },
					{ 376.6f, -1226.3f, 25.0f }
				}};
				o.raceLoop = {
					{ 256.8f, -1041.4f, 25.0f },
					{ 306.8f, -1041.5f, 24.9f },
					{ 306.8f, -1126.5f, 24.9f },
					{ 376.6f, -1226.3f, 25.0f },
					{ 306.9f, -1191.9f, 25.1f },
					{ 286.8f, -1111.4f, 24.9f }
				};
				o.cncScenarios = {{
					{ { 256.8f, -1041.4f, 25.0f }, { 306.8f, -1126.5f, 24.9f }, { 376.6f, -1226.3f, 25.0f } },
					{ { 376.6f, -1226.3f, 25.0f }, { 306.8f, -1126.5f, 24.9f }, { 256.8f, -1041.4f, 25.0f } },
					{ { 306.8f, -1041.5f, 24.9f }, { 286.8f, -1111.4f, 24.9f }, { 306.9f, -1191.9f, 25.1f } },
					{ { 306.9f, -1191.9f, 25.1f }, { 286.8f, -1111.4f, 24.9f }, { 306.8f, -1041.5f, 24.9f } }
				}};
				break;
			case ArenaMapId::Shoreside:
				o.curated = true;
				o.stashZones = {{
					{ -1243.9f, -721.4f, 10.1f },
					{ -1075.0f, -57.6f,  45.2f },
					{ -685.6f,  196.9f,  52.7f }
				}};
				o.cash = {{
					{ -1357.8f, -661.4f, 10.1f },
					{ -943.1f,  -279.2f, 32.6f },
					{ -1090.4f, 165.4f,  57.8f },
					{ -667.3f,  -343.0f, 17.7f }
				}};
				// Opposite edges of Shoreside Vale: Airport South-West vs Cochrane Dam North-East!
				o.ctfBases = {{
					{ -1357.8f, -721.3f, 10.1f },
					{ -622.5f,  227.4f,  57.7f }
				}};
				o.ratStarts = {{
					{ -1075.0f, -57.6f,  45.2f },
					{ -943.1f,  -279.2f, 32.6f },
					{ -1203.6f, -555.1f, 10.1f },
					{ -667.3f,  -343.0f, 17.7f },
					{ -1090.4f, 165.4f,  57.8f },
					{ -730.0f,  227.4f,  50.1f }
				}};
				o.domZones = {{
					{ -1357.8f, -661.4f, 10.1f }, // Zone A: Airport West
					{ -667.3f,  -343.0f, 17.7f }, // Zone B: Wichita Bridge
					{ -943.1f,  -279.2f, 32.6f }, // Zone C: Wichita Gardens
					{ -1075.0f, -57.6f,  45.2f }, // Zone D: Pike Creek Blvd
					{ -730.0f,  227.4f,  50.1f }  // Zone E: Cochrane Dam
				}};
				// Shoreside Vale 10-checkpoint continuous open-sky surface highway loop (zero tunnels, zero cliff jumps).
				o.raceLoop = {
					{ -1203.6f, -555.1f, 10.1f }, // Francis Intl Airport Main Entrance
					{ -1357.8f, -661.4f, 10.1f }, // Airport West Loop
					{ -1243.9f, -721.4f, 10.1f }, // Airport South Apron Road
					{ -858.1f,  -435.0f, 10.1f }, // Shoreside Lift Bridge Approach
					{ -667.3f,  -343.0f, 17.7f }, // Wichita East Bridge Junction
					{ -943.1f,  -279.2f, 32.6f }, // Wichita Gardens Ascent
					{ -1075.0f, -57.6f,  45.2f }, // Pike Creek Main Blvd
					{ -1090.4f, 165.4f,  57.8f }, // Cedar Grove West Junction
					{ -730.0f,  227.4f,  50.1f }, // Cochrane Dam Road
					{ -650.0f,  157.4f,  35.1f }  // Dam East Switchback -> Wichita/Airport Return
				};
				// 4 rotating Point A -> Midpoint Cops -> Point B open-street corridors across Shoreside Vale.
				o.cncScenarios = {{
					// R1: Francis Intl Airport -> Pike Creek Mid -> Cedar Grove Road
					{ { -1243.9f, -721.4f, 10.1f }, { -1075.0f, -57.6f,  45.2f }, { -685.6f,  196.9f,  52.7f } },
					// R2: Cedar Grove East -> Pike Creek Mid -> Francis Intl Airport Entrance
					{ { -685.6f,  196.9f,  52.7f }, { -1075.0f, -57.6f,  45.2f }, { -1243.9f, -721.4f, 10.1f } },
					// R3: Cochrane Dam Road -> Wichita Gardens Mid -> Airport West Loop
					{ { -622.5f,  227.4f,  57.7f }, { -943.1f,  -279.2f, 32.6f }, { -1357.8f, -661.4f, 10.1f } },
					// R4: Airport West Loop -> Wichita Gardens Mid -> Pike Creek North Junction
					{ { -1357.8f, -661.4f, 10.1f }, { -943.1f,  -279.2f, 32.6f }, { -1090.4f, 165.4f,  57.8f } }
				}};
				break;
			case ArenaMapId::IndustrialPark:
				o.curated = true;
				o.stashZones = {{
					{ -1014.8f, 12.4f,   42.7f },
					{ -1080.0f, -127.6f, 42.8f },
					{ -1134.8f, -57.6f,  47.7f }
				}};
				o.cash = {{
					{ -979.8f,  -57.6f,  37.7f },
					{ -1025.0f, -57.6f,  40.2f },
					{ -1075.0f, -57.6f,  45.2f },
					{ -1115.0f, -110.0f, 45.2f }
				}};
				// Opposite perimeter edges of Pike Creek Industrial Park!
				o.ctfBases = {{
					{ -979.8f,  12.4f,   42.7f },
					{ -1134.8f, -127.6f, 42.8f }
				}};
				o.ratStarts = {{
					{ -1075.0f, -57.6f,  45.2f },
					{ -1014.8f, 12.4f,   42.7f },
					{ -979.8f,  -57.6f,  37.7f },
					{ -1025.0f, -57.6f,  40.2f },
					{ -1134.8f, -57.6f,  47.7f },
					{ -1080.0f, -127.6f, 42.8f }
				}};
				o.domZones = {{
					{ -1014.8f, 12.4f,   42.7f },
					{ -979.8f,  -57.6f,  37.7f },
					{ -1075.0f, -57.6f,  45.2f },
					{ -1134.8f, -57.6f,  47.7f },
					{ -1080.0f, -127.6f, 42.8f }
				}};
				o.raceLoop = {
					{ -1014.8f, 12.4f,  42.7f },
					{ -979.8f,  -57.6f, 37.7f },
					{ -1025.0f, -57.6f, 40.2f },
					{ -1075.0f, -57.6f, 45.2f },
					{ -1134.8f, -57.6f, 47.7f }
				};
				o.cncScenarios = {{
					{ { -1014.8f, 12.4f,   42.7f }, { -1075.0f, -57.6f,  45.2f }, { -1080.0f, -127.6f, 42.8f } },
					{ { -1080.0f, -127.6f, 42.8f }, { -1075.0f, -57.6f,  45.2f }, { -1014.8f, 12.4f,   42.7f } },
					{ { -1134.8f, -57.6f,  47.7f }, { -1075.0f, -57.6f,  45.2f }, { -1025.0f, -57.6f,  40.2f } },
					{ { -1025.0f, -57.6f,  40.2f }, { -1075.0f, -57.6f,  45.2f }, { -1134.8f, -57.6f,  47.7f } }
				}};
				break;
			case ArenaMapId::FrancisAirport:
				o.curated = true;
				o.stashZones = {{
					{ -1143.7f, -555.1f, 10.1f },
					{ -1357.8f, -721.3f, 10.1f },
					{ -1243.9f, -721.4f, 10.1f }
				}};
				o.cash = {{
					{ -1203.6f, -555.1f, 10.1f },
					{ -1257.6f, -555.1f, 10.1f },
					{ -1357.8f, -661.4f, 10.1f },
					{ -1144.6f, -705.1f, 10.1f }
				}};
				// Opposite perimeter edges of Francis Intl Airport (~270 m apart!)
				o.ctfBases = {{
					{ -1143.7f, -555.1f, 10.1f },
					{ -1357.8f, -721.3f, 10.1f }
				}};
				o.ratStarts = {{
					{ -1257.6f, -555.1f, 10.1f },
					{ -1203.6f, -555.1f, 10.1f },
					{ -1357.8f, -661.4f, 10.1f },
					{ -1357.8f, -721.3f, 10.1f },
					{ -1243.9f, -721.4f, 10.1f },
					{ -1144.6f, -705.1f, 10.1f }
				}};
				o.domZones = {{
					{ -1143.7f, -555.1f, 10.1f },
					{ -1257.6f, -555.1f, 10.1f },
					{ -1357.8f, -661.4f, 10.1f },
					{ -1243.9f, -721.4f, 10.1f },
					{ -1144.6f, -705.1f, 10.1f }
				}};
				o.raceLoop = {
					{ -1203.6f, -555.1f, 10.1f },
					{ -1257.6f, -555.1f, 10.1f },
					{ -1357.8f, -661.4f, 10.1f },
					{ -1357.8f, -721.3f, 10.1f },
					{ -1243.9f, -721.4f, 10.1f },
					{ -1144.6f, -705.1f, 10.1f },
					{ -1143.7f, -555.1f, 10.1f }
				};
				o.cncScenarios = {{
					{ { -1203.6f, -555.1f, 10.1f }, { -1257.6f, -555.1f, 10.1f }, { -1357.8f, -721.3f, 10.1f } },
					{ { -1357.8f, -721.3f, 10.1f }, { -1257.6f, -555.1f, 10.1f }, { -1203.6f, -555.1f, 10.1f } },
					{ { -1357.8f, -661.4f, 10.1f }, { -1243.9f, -721.4f, 10.1f }, { -1203.6f, -555.1f, 10.1f } },
					{ { -1243.9f, -721.4f, 10.1f }, { -1257.6f, -555.1f, 10.1f }, { -1357.8f, -661.4f, 10.1f } }
				}};
				break;
			case ArenaMapId::CochraneDam:
				o.curated = true;
				o.stashZones = {{
					{ -622.5f, 227.4f, 57.7f },
					{ -787.5f, 221.2f, 47.7f },
					{ -680.7f, 193.6f, 52.7f }
				}};
				o.cash = {{
					{ -685.6f, 196.9f, 52.7f },
					{ -730.0f, 227.4f, 50.1f },
					{ -650.0f, 157.4f, 35.1f },
					{ -770.0f, 185.0f, 48.0f }
				}};
				// Opposite perimeter edges of Cochrane Dam!
				o.ctfBases = {{
					{ -622.5f, 227.4f, 57.7f },
					{ -787.5f, 221.2f, 47.7f }
				}};
				o.ratStarts = {{
					{ -730.0f, 227.4f, 50.1f },
					{ -622.5f, 227.4f, 57.7f },
					{ -787.5f, 221.2f, 47.7f },
					{ -680.7f, 193.6f, 52.7f },
					{ -650.0f, 157.4f, 35.1f },
					{ -755.0f, 200.0f, 49.0f }
				}};
				o.domZones = {{
					{ -622.5f, 227.4f, 57.7f },
					{ -730.0f, 227.4f, 50.1f },
					{ -787.5f, 221.2f, 47.7f },
					{ -680.7f, 193.6f, 52.7f },
					{ -650.0f, 157.4f, 35.1f }
				}};
				o.raceLoop = {
					{ -622.5f, 227.4f, 57.7f },
					{ -730.0f, 227.4f, 50.1f },
					{ -787.5f, 221.2f, 47.7f },
					{ -680.7f, 193.6f, 52.7f }
				};
				o.cncScenarios = {{
					{ { -622.5f, 227.4f, 57.7f }, { -730.0f, 227.4f, 50.1f }, { -787.5f, 221.2f, 47.7f } },
					{ { -787.5f, 221.2f, 47.7f }, { -730.0f, 227.4f, 50.1f }, { -622.5f, 227.4f, 57.7f } },
					{ { -680.7f, 193.6f, 52.7f }, { -730.0f, 227.4f, 50.1f }, { -787.5f, 221.2f, 47.7f } },
					{ { -787.5f, 221.2f, 47.7f }, { -730.0f, 227.4f, 50.1f }, { -680.7f, 193.6f, 52.7f } }
				}};
				break;
			default:
				break;
			}
			return o;
		};
		const ArenaStreetObjectives curated = getCurated(arena);
		stashRotationIdx_ = 0u;
		if(curated.curated){
			curatedCashSpawnPositions_ = curated.cash;
			curatedStashZones_ = curated.stashZones;
			hasCuratedStash_ = true;
		}else{
			hasCuratedStash_ = false;
			curatedStashZones_ = {{
				{ b.centerX, b.centerY + r * 0.65f, b.streetZ },
				{ b.centerX + r * 0.55f, b.centerY - r * 0.35f, b.streetZ },
				{ b.centerX - r * 0.55f, b.centerY - r * 0.35f, b.streetZ }
			}};
			for(int i = 0; i < 4; ++i){
				const float ang = (static_cast<float>(i) / 4.0f) * kTwoPi + 0.4f;
				curatedCashSpawnPositions_[i] = {
					b.centerX + std::cos(ang) * (r * 0.50f),
					b.centerY + std::sin(ang) * (r * 0.50f),
					b.streetZ
				};
			}
		}

		switch(mode){
		case GameModeId::FenTy4_StashTheCash: {
			state_.stashZonePos = curatedStashZones_[0];
			state_.cashPositions = curatedCashSpawnPositions_;
			state_.cashValues = { kBriefcaseValue, kBriefcaseValue, kBriefcaseValue, kBriefcaseValue };
			state_.primaryObjectivePos = state_.stashZonePos;
			state_.activeCashMask = 0x0Fu;
			break;
		}
		case GameModeId::FenTy5_CaptureTheFlag: {
			if(curated.curated){
				state_.basePos = curated.ctfBases;
			}else{
				state_.basePos[0] = { b.centerX - r, b.centerY, b.streetZ };
				state_.basePos[1] = { b.centerX + r, b.centerY, b.streetZ };
			}
			state_.flagPos = state_.basePos;
			state_.flagStatus = { CtfFlagStatus::AtBase, CtfFlagStatus::AtBase };
			state_.carrierPlayerId = { kInvalidPlayerId, kInvalidPlayerId };
			state_.teamCaptures = { 0, 0 };
			state_.primaryObjectivePos = state_.flagPos[1];
			break;
		}
		case GameModeId::FenTy6_RatRace: {
			state_.ratCarrierPlayerId = kInvalidPlayerId;
			if(curated.curated){
				const uint32_t mix = (static_cast<uint32_t>(roundNum) * 2654435761u) ^
					(entropySeed * 2246822519u) ^ (resetCounter_ * 3266489917u);
				uint32_t idx = mix % static_cast<uint32_t>(curated.ratStarts.size());
				if(resetCounter_ > 1u && idx == prevRatIdx)
					idx = (idx + 1u) % static_cast<uint32_t>(curated.ratStarts.size());
				lastRatSpawnIdx_ = idx;
				state_.ratPos = curated.ratStarts[idx];
			}else{
				const float ang = static_cast<float>((roundNum * 137u + entropySeed) % 360u) * (kTwoPi / 360.0f);
				state_.ratPos = { b.centerX + std::cos(ang) * (r * 0.45f), b.centerY + std::sin(ang) * (r * 0.45f), b.streetZ };
			}
			state_.primaryObjectivePos = state_.ratPos;
			break;
		}
		case GameModeId::FenTy7_Domination: {
			const float domR = b.openWorld ? 140.0f : std::min(b.radiusMeters * 0.65f, 140.0f);
			for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
				if(curated.curated){
					state_.domZonePos[z] = curated.domZones[z];
				}else{
					const float ang = (static_cast<float>(z) / static_cast<float>(ObjectiveStateSnapshot::kDomZoneCount)) * kTwoPi;
					state_.domZonePos[z] = {
						b.centerX + std::cos(ang) * domR,
						b.centerY + std::sin(ang) * domR,
						b.streetZ
					};
				}
				state_.domOwnerTeam[z] = 0xFFu;
				state_.domProgress[z] = 0;
				domProgressFloat_[z] = 0.0f;
			}
			state_.domLockdownTeam = kInvalidPlayerId;
			state_.domLockdownRemainingSec = 0;
			state_.domContestedMask = 0;
			state_.primaryObjectivePos = state_.domZonePos[0];
			break;
		}
		case GameModeId::GtaRace: {
			state_.targetLaps = 2;
			if(curated.curated && !curated.raceLoop.empty()){
				state_.checkpointCount = static_cast<uint8_t>(std::min<size_t>(12u, curated.raceLoop.size()));
				for(uint8_t i = 0; i < state_.checkpointCount; ++i)
					state_.checkpoints[i] = curated.raceLoop[i];
			}else{
				state_.checkpointCount = 6;
				const float raceR = b.openWorld ? 180.0f : std::min(b.radiusMeters * 0.72f, 180.0f);
				for(uint8_t i = 0; i < state_.checkpointCount; ++i){
					const float ang = (static_cast<float>(i) / static_cast<float>(state_.checkpointCount)) * kTwoPi;
					state_.checkpoints[i] = {
						b.centerX + std::cos(ang) * raceR,
						b.centerY + std::sin(ang) * raceR,
						b.streetZ
					};
				}
			}
			state_.primaryObjectivePos = (state_.checkpointCount > 1u)
				? state_.checkpoints[1]
				: state_.checkpoints[0];
			break;
		}
		case GameModeId::CopsAndCrooks: {
			state_.bossPlayerId = kInvalidPlayerId;
			state_.captainPlayerId = kInvalidPlayerId;
			state_.captainAlive = true;
			state_.bossIntelStale = false;
			const size_t rot = (roundNum > 0u) ? static_cast<size_t>((roundNum - 1u) % 4u) : 0u;
			const float getR = b.openWorld ? 160.0f : std::min(b.radiusMeters * 0.70f, 160.0f);
			if(curated.curated){
				state_.crooksSpawnPos = curated.cncScenarios[rot].crooksSpawn;
				state_.copsSpawnPos = curated.cncScenarios[rot].copsSpawn;
				state_.getawayPos = curated.cncScenarios[rot].getawayPos;
			}else{
				const float ang = static_cast<float>(rot) * 1.57f;
				state_.crooksSpawnPos = { b.centerX - getR * std::cos(ang), b.centerY - getR * std::sin(ang), b.streetZ };
				state_.copsSpawnPos = { b.centerX, b.centerY, b.streetZ };
				state_.getawayPos = { b.centerX + getR * std::cos(ang), b.centerY + getR * std::sin(ang), b.streetZ };
			}
			state_.primaryObjectivePos = state_.getawayPos;
			break;
		}
		default:
			break;
		}
		if(objectiveTargetOverride_ > 0u){
			switch(mode){
			case GameModeId::FenTy4_StashTheCash:
				state_.cashWinTarget = std::clamp<uint32_t>(objectiveTargetOverride_, 1000u, 20000u);
				break;
			case GameModeId::FenTy5_CaptureTheFlag:
				state_.captureLimit = static_cast<uint8_t>(std::clamp<uint16_t>(objectiveTargetOverride_, 1u, 15u));
				break;
			case GameModeId::FenTy6_RatRace:
				state_.ratTargetScore = std::clamp<uint16_t>(objectiveTargetOverride_, 15u, 300u);
				break;
			case GameModeId::FenTy7_Domination:
				state_.domTargetScore = std::clamp<uint16_t>(objectiveTargetOverride_, 300u, 5000u);
				break;
			case GameModeId::GtaRace:
				state_.targetLaps = static_cast<uint8_t>(std::clamp<uint16_t>(objectiveTargetOverride_, 1u, 10u));
				break;
			default:
				break;
			}
		}
	}

	const ObjectiveStateSnapshot &State() const { return state_; }

	// Returns true whenever meaningful objective state changed (worth broadcasting immediately).
	bool Step(uint32_t nowMs,
	          const std::vector<ObjectivePlayerInput> &players,
	          std::vector<ObjectiveScoreAward> &awardsOut)
	{
		awardsOut.clear();
		if(!IsObjectiveGameMode(state_.mode))
			return false;

		if(state_.roundEnded){
			if(roundEndedAtMs_ > 0 && nowMs >= roundEndedAtMs_ + kPostRoundIntermissionMs){
				if(state_.mode == GameModeId::CopsAndCrooks && state_.matchComplete){
					// Start a brand-new series after overall match podium finishes!
					Reset(state_.mode, state_.arena, 1u, state_.targetRounds, false, nowMs, objectiveTargetOverride_);
				}else{
					Reset(state_.mode, state_.arena,
					      static_cast<uint16_t>(state_.roundNumber + 1u),
					      state_.targetRounds,
					      state_.mode == GameModeId::CopsAndCrooks,
					      nowMs,
					      objectiveTargetOverride_);
				}
				return true;
			}
			return false;
		}

		const uint32_t dtMs = (lastStepMs_ > 0 && nowMs >= lastStepMs_) ? std::min<uint32_t>(500u, nowMs - lastStepMs_) : 100u;
		lastStepMs_ = nowMs;

		bool changed = false;
		switch(state_.mode){
		case GameModeId::FenTy4_StashTheCash:
			changed = StepStashTheCash(nowMs, players, awardsOut);
			break;
		case GameModeId::FenTy5_CaptureTheFlag:
			changed = StepCaptureTheFlag(nowMs, players, awardsOut);
			break;
		case GameModeId::FenTy6_RatRace:
			changed = StepRatRace(nowMs, players, awardsOut);
			break;
		case GameModeId::FenTy7_Domination:
			changed = StepDomination(nowMs, dtMs, players, awardsOut);
			break;
		case GameModeId::GtaRace:
			changed = StepGtaRace(nowMs, players, awardsOut);
			break;
		case GameModeId::CopsAndCrooks:
			changed = StepCopsAndCrooks(nowMs, players, awardsOut);
			break;
		default:
			break;
		}
		return changed;
	}

	bool OnPlayerKilled(uint8_t victimId, uint8_t killerId, const Vec3 &deathPos,
	                    uint32_t nowMs, std::vector<ObjectiveScoreAward> &awardsOut)
	{
		awardsOut.clear();
		if(!IsObjectiveGameMode(state_.mode) || state_.roundEnded)
			return false;

		bool changed = false;
		switch(state_.mode){
		case GameModeId::FenTy4_StashTheCash: {
			if(victimId < 32u && state_.playerCarriedCash[victimId] > 0){
				const uint16_t droppedVal = state_.playerCarriedCash[victimId];
				state_.playerCarriedCash[victimId] = 0;
				// Drop carried loot into an inactive slot; if all 4 slots are active, merge into
				// the nearest active briefcase instead of overwriting slot 0 and deleting cash!
				int dropSlot = -1;
				for(int i = 0; i < 4; ++i){
					if((state_.activeCashMask & (1u << i)) == 0){ dropSlot = i; break; }
				}
				if(dropSlot >= 0){
					state_.cashPositions[dropSlot] = { deathPos.x + 1.5f, deathPos.y, deathPos.z };
					state_.cashValues[dropSlot] = droppedVal;
					state_.activeCashMask |= static_cast<uint8_t>(1u << dropSlot);
				}else{
					int bestSlot = 0;
					float bestD2 = 1e18f;
					for(int i = 0; i < 4; ++i){
						const float d2 = Dist2DSq(deathPos, state_.cashPositions[i]);
						if(d2 < bestD2){ bestD2 = d2; bestSlot = i; }
					}
					state_.cashValues[bestSlot] = static_cast<uint16_t>(
						std::min<uint32_t>(60000u, uint32_t(state_.cashValues[bestSlot]) + uint32_t(droppedVal)));
				}
				changed = true;
			}
			break;
		}
		case GameModeId::FenTy5_CaptureTheFlag: {
			for(int t = 0; t < 2; ++t){
				if(state_.flagStatus[t] == CtfFlagStatus::Carried && state_.carrierPlayerId[t] == victimId){
					state_.flagStatus[t] = CtfFlagStatus::Dropped;
					state_.carrierPlayerId[t] = kInvalidPlayerId;
					state_.flagPos[t] = { deathPos.x + 1.5f, deathPos.y, deathPos.z };
					flagDroppedAtMs_[t] = nowMs;
					changed = true;
				}
			}
			break;
		}
		case GameModeId::FenTy6_RatRace: {
			if(state_.ratCarrierPlayerId == victimId){
				state_.ratCarrierPlayerId = kInvalidPlayerId;
				state_.ratPos = { deathPos.x + 1.5f, deathPos.y, deathPos.z };
				state_.primaryObjectivePos = state_.ratPos;
				// Hunter bounty for taking down the Rat Carrier!
				if(killerId != kInvalidPlayerId && killerId != victimId)
					awardsOut.push_back({ killerId, killerId, 50u });
				changed = true;
			}
			break;
		}
		case GameModeId::CopsAndCrooks: {
			if(state_.captainPlayerId == victimId && victimId != kInvalidPlayerId && state_.captainAlive){
				// Police Captain eliminated! All Cops immediately lose live Boss tracking until a Cop spots Boss nearby.
				state_.captainAlive = false;
				state_.bossIntelStale = true;
				if(killerId != kInvalidPlayerId)
					awardsOut.push_back({ killerId, 0u, 150u });
				changed = true;
			}
			if(state_.bossPlayerId == victimId && victimId != kInvalidPlayerId){
				ConcludeCopsAndCrooksRound(1u, nowMs);
				if(killerId != kInvalidPlayerId)
					awardsOut.push_back({ killerId, 1u, 300u });
				changed = true;
			}
			break;
		}
		default:
			break;
		}
		return changed;
	}

	// Cleanly drops carried objectives & prunes stale roster entries when a player disconnects mid-match.
	bool OnPlayerDisconnected(uint8_t playerId, const Vec3 &lastPos, uint32_t nowMs)
	{
		if(!IsObjectiveGameMode(state_.mode) || playerId == kInvalidPlayerId)
			return false;
		bool changed = false;
		switch(state_.mode){
		case GameModeId::FenTy4_StashTheCash: {
			if(playerId < 32u && state_.playerCarriedCash[playerId] > 0u){
				const uint16_t droppedVal = state_.playerCarriedCash[playerId];
				state_.playerCarriedCash[playerId] = 0u;
				int dropSlot = -1;
				for(int i = 0; i < 4; ++i){
					if((state_.activeCashMask & (1u << i)) == 0){ dropSlot = i; break; }
				}
				if(dropSlot >= 0){
					state_.cashPositions[dropSlot] = { lastPos.x + 1.5f, lastPos.y, lastPos.z };
					state_.cashValues[dropSlot] = droppedVal;
					state_.activeCashMask |= static_cast<uint8_t>(1u << dropSlot);
				}else{
					int bestSlot = 0;
					float bestD2 = 1e18f;
					for(int i = 0; i < 4; ++i){
						const float d2 = Dist2DSq(lastPos, state_.cashPositions[i]);
						if(d2 < bestD2){ bestD2 = d2; bestSlot = i; }
					}
					state_.cashValues[bestSlot] = static_cast<uint16_t>(
						std::min<uint32_t>(60000u, uint32_t(state_.cashValues[bestSlot]) + uint32_t(droppedVal)));
				}
				changed = true;
			}
			break;
		}
		case GameModeId::FenTy5_CaptureTheFlag: {
			for(int t = 0; t < 2; ++t){
				if(state_.flagStatus[t] == CtfFlagStatus::Carried && state_.carrierPlayerId[t] == playerId){
					state_.flagStatus[t] = CtfFlagStatus::Dropped;
					state_.carrierPlayerId[t] = kInvalidPlayerId;
					state_.flagPos[t] = { lastPos.x + 1.5f, lastPos.y, lastPos.z };
					flagDroppedAtMs_[t] = nowMs;
					changed = true;
				}
			}
			break;
		}
		case GameModeId::FenTy6_RatRace: {
			if(state_.ratCarrierPlayerId == playerId){
				state_.ratCarrierPlayerId = kInvalidPlayerId;
				state_.ratPos = { lastPos.x + 1.5f, lastPos.y, lastPos.z };
				state_.primaryObjectivePos = state_.ratPos;
				changed = true;
			}
			break;
		}
		case GameModeId::GtaRace: {
			const size_t before = state_.raceProgress.size();
			state_.raceProgress.erase(
				std::remove_if(state_.raceProgress.begin(), state_.raceProgress.end(),
				               [playerId](const RacePlayerProgress &rp) { return rp.playerId == playerId; }),
				state_.raceProgress.end());
			if(state_.raceProgress.size() != before)
				changed = true;
			break;
		}
		case GameModeId::CopsAndCrooks: {
			const size_t before = state_.crewAssignments.size();
			state_.crewAssignments.erase(
				std::remove_if(state_.crewAssignments.begin(), state_.crewAssignments.end(),
				               [playerId](const CrewSeatAssignment &ca) { return ca.playerId == playerId; }),
				state_.crewAssignments.end());
			if(state_.crewAssignments.size() != before)
				changed = true;
			if(state_.captainPlayerId == playerId){
				state_.captainPlayerId = kInvalidPlayerId;
				if(state_.captainAlive){
					state_.captainAlive = false;
					state_.bossIntelStale = true;
				}
				changed = true;
			}
			if(state_.bossPlayerId == playerId){
				state_.bossPlayerId = kInvalidPlayerId;
				changed = true;
			}
			break;
		}
		default:
			break;
		}
		return changed;
	}

	// Resolves an objective round when the match timer hits 0:00.
	// Returns true if the round concluded (sets state_.roundEnded & winnerIdOrTeam),
	// or false with outNeedOvertime = true when teams/leaders are deadlocked in a tie!
	bool ConcludeOnTimeLimit(uint32_t nowMs, bool allowOvertime, bool &outNeedOvertime)
	{
		outNeedOvertime = false;
		if(!IsObjectiveGameMode(state_.mode) || state_.roundEnded)
			return false;

		switch(state_.mode){
		case GameModeId::CopsAndCrooks: {
			// Boss failed to reach the Getaway before time expired -> Cops win the round!
			ConcludeCopsAndCrooksRound(1u, nowMs);
			return true;
		}
		case GameModeId::FenTy7_Domination: {
			if(state_.domTeamScore[0] != state_.domTeamScore[1]){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = (state_.domTeamScore[0] > state_.domTeamScore[1]) ? 0u : 1u;
				roundEndedAtMs_ = nowMs;
				return true;
			}
			int owned[2] = { 0, 0 };
			for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
				if(state_.domOwnerTeam[z] < 2u) ++owned[state_.domOwnerTeam[z]];
			}
			if(owned[0] != owned[1]){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = (owned[0] > owned[1]) ? 0u : 1u;
				roundEndedAtMs_ = nowMs;
				return true;
			}
			if(allowOvertime){ outNeedOvertime = true; return false; }
			state_.roundEnded = true;
			state_.winnerIdOrTeam = kInvalidPlayerId; // Draw
			roundEndedAtMs_ = nowMs;
			return true;
		}
		case GameModeId::FenTy5_CaptureTheFlag: {
			if(state_.teamCaptures[0] != state_.teamCaptures[1]){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = (state_.teamCaptures[0] > state_.teamCaptures[1]) ? 0u : 1u;
				roundEndedAtMs_ = nowMs;
				return true;
			}
			if(allowOvertime){ outNeedOvertime = true; return false; }
			state_.roundEnded = true;
			state_.winnerIdOrTeam = kInvalidPlayerId; // Draw
			roundEndedAtMs_ = nowMs;
			return true;
		}
		case GameModeId::FenTy4_StashTheCash: {
			uint8_t bestPid = kInvalidPlayerId;
			uint32_t bestBank = 0u;
			uint16_t bestCarry = 0u;
			int tieCount = 0;
			for(uint8_t pid = 0; pid < 32u; ++pid){
				const uint32_t b = state_.playerBankedCash[pid];
				const uint16_t c = state_.playerCarriedCash[pid];
				if(b == 0u && c == 0u) continue;
				if(bestPid == kInvalidPlayerId || b > bestBank || (b == bestBank && c > bestCarry)){
					bestPid = pid; bestBank = b; bestCarry = c; tieCount = 1;
				}else if(b == bestBank && c == bestCarry){
					++tieCount;
				}
			}
			if(bestPid != kInvalidPlayerId && tieCount == 1){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = bestPid;
				roundEndedAtMs_ = nowMs;
				return true;
			}
			if(allowOvertime){ outNeedOvertime = true; return false; }
			state_.roundEnded = true;
			state_.winnerIdOrTeam = kInvalidPlayerId;
			roundEndedAtMs_ = nowMs;
			return true;
		}
		case GameModeId::FenTy6_RatRace: {
			uint8_t bestPid = kInvalidPlayerId;
			uint16_t bestHold = 0u;
			int tieCount = 0;
			for(uint8_t pid = 0; pid < 32u; ++pid){
				const uint16_t h = state_.ratHoldScores[pid];
				if(h == 0u) continue;
				if(bestPid == kInvalidPlayerId || h > bestHold){
					bestPid = pid; bestHold = h; tieCount = 1;
				}else if(h == bestHold){
					++tieCount;
				}
			}
			if(bestPid != kInvalidPlayerId && tieCount == 1){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = bestPid;
				roundEndedAtMs_ = nowMs;
				return true;
			}
			if(allowOvertime){ outNeedOvertime = true; return false; }
			state_.roundEnded = true;
			state_.winnerIdOrTeam = kInvalidPlayerId;
			roundEndedAtMs_ = nowMs;
			return true;
		}
		case GameModeId::GtaRace: {
			uint8_t bestPid = kInvalidPlayerId;
			uint32_t bestOrder = 0u;
			int tieCount = 0;
			for(const auto &rp : state_.raceProgress){
				const uint32_t passedInLap = (state_.checkpointCount > 1u)
					? (rp.nextCheckpoint == 0u ? static_cast<uint32_t>(state_.checkpointCount - 1u) : static_cast<uint32_t>(rp.nextCheckpoint - 1u))
					: 0u;
				const uint32_t ord = static_cast<uint32_t>(rp.lap) * 32u + passedInLap + 1u;
				if(bestPid == kInvalidPlayerId || ord > bestOrder){
					bestPid = rp.playerId;
					bestOrder = ord;
					tieCount = 1;
				}else if(ord == bestOrder){
					++tieCount;
				}
			}
			if(bestPid != kInvalidPlayerId && tieCount == 1){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = bestPid;
				roundEndedAtMs_ = nowMs;
				return true;
			}
			if(allowOvertime){ outNeedOvertime = true; return false; }
			state_.roundEnded = true;
			state_.winnerIdOrTeam = kInvalidPlayerId;
			roundEndedAtMs_ = nowMs;
			return true;
		}
		default:
			return false;
		}
	}

	bool IsPlayerCarryingRestrictedObjective(uint8_t playerId) const
	{
		if(playerId == kInvalidPlayerId)
			return false;
		if(state_.mode == GameModeId::FenTy5_CaptureTheFlag){
			return (state_.flagStatus[0] == CtfFlagStatus::Carried && state_.carrierPlayerId[0] == playerId) ||
			       (state_.flagStatus[1] == CtfFlagStatus::Carried && state_.carrierPlayerId[1] == playerId);
		}
		if(state_.mode == GameModeId::FenTy6_RatRace){
			return state_.ratCarrierPlayerId == playerId;
		}
		return false;
	}

private:
	static float Dist2DSq(const Vec3 &a, const Vec3 &b)
	{
		const float dx = a.x - b.x;
		const float dy = a.y - b.y;
		return dx * dx + dy * dy;
	}

	static bool WithinProximity3D(const Vec3 &a, const Vec3 &b, float radius2D, float maxDz = 6.0f)
	{
		return Dist2DSq(a, b) <= radius2D * radius2D && std::fabs(a.z - b.z) <= maxDz;
	}

	bool StepStashTheCash(uint32_t nowMs,
	                      const std::vector<ObjectivePlayerInput> &players,
	                      std::vector<ObjectiveScoreAward> &awardsOut)
	{
		bool changed = false;
		// Respawn all 4 briefcases on curated street positions when cleared (never inside buildings!).
		if(state_.activeCashMask == 0){
			bool anyCarried = false;
			for(uint16_t c : state_.playerCarriedCash){ if(c > 0){ anyCarried = true; break; } }
			if(!anyCarried){
				state_.cashPositions = curatedCashSpawnPositions_;
				state_.cashValues = { kBriefcaseValue, kBriefcaseValue, kBriefcaseValue, kBriefcaseValue };
				state_.activeCashMask = 0x0Fu;
				changed = true;
			}
		}

		for(const auto &p : players){
			if(!p.alive || p.playerId >= 32u) continue;
			for(int i = 0; i < 4; ++i){
				if((state_.activeCashMask & (1u << i)) == 0) continue;
				if(WithinProximity3D(p.position, state_.cashPositions[i], 2.4f)){
					const uint16_t bagVal = state_.cashValues[i] > 0 ? state_.cashValues[i] : kBriefcaseValue;
					state_.activeCashMask &= static_cast<uint8_t>(~(1u << i));
					state_.cashValues[i] = kBriefcaseValue;
					state_.playerCarriedCash[p.playerId] = static_cast<uint16_t>(
						std::min<uint32_t>(60000u, state_.playerCarriedCash[p.playerId] + bagVal));
					changed = true;
				}
			}
			if(state_.playerCarriedCash[p.playerId] > 0 &&
			   WithinProximity3D(p.position, state_.stashZonePos, 4.2f)){
				const uint16_t rawCarried = state_.playerCarriedCash[p.playerId];
				// Risk/reward high-roller bonus (+25%) for banking 2+ briefcases ($1000+) at once!
				const uint32_t banked = (rawCarried >= 1000u)
					? static_cast<uint32_t>(rawCarried + (rawCarried / 4u))
					: static_cast<uint32_t>(rawCarried);
				state_.playerCarriedCash[p.playerId] = 0;
				state_.playerBankedCash[p.playerId] += banked;
				awardsOut.push_back({ p.playerId, p.teamId, banked });
				// Rotate stash drop-off across 3 curated streets to prevent stash camping.
				stashRotationIdx_ = (stashRotationIdx_ + 1u) % 3u;
				state_.stashZonePos = curatedStashZones_[stashRotationIdx_];
				state_.primaryObjectivePos = state_.stashZonePos;
				changed = true;
				if(state_.playerBankedCash[p.playerId] >= state_.cashWinTarget){
					state_.roundEnded = true;
					state_.winnerIdOrTeam = p.playerId;
					roundEndedAtMs_ = nowMs;
					return true;
				}
			}
		}
		return changed;
	}

	bool StepCaptureTheFlag(uint32_t nowMs,
	                        const std::vector<ObjectivePlayerInput> &players,
	                        std::vector<ObjectiveScoreAward> &awardsOut)
	{
		bool changed = false;

		// Auto-return dropped flags after 15 s.
		for(int t = 0; t < 2; ++t){
			if(state_.flagStatus[t] == CtfFlagStatus::Dropped &&
			   nowMs >= flagDroppedAtMs_[t] + kCtfDropReturnMs){
				state_.flagStatus[t] = CtfFlagStatus::AtBase;
				state_.flagPos[t] = state_.basePos[t];
				state_.carrierPlayerId[t] = kInvalidPlayerId;
				changed = true;
			}
		}

		for(const auto &p : players){
			if(!p.alive || p.playerId == kInvalidPlayerId) continue;
			const uint8_t myTeam = static_cast<uint8_t>(p.teamId % 2u);
			const uint8_t enemyTeam = static_cast<uint8_t>(1u - myTeam);
			// Flag carriers are restricted to on-foot or passenger seat (no driving while carrying!).
			const bool isDriving = p.inVehicle && (p.vehicleSeat == 0u);

			// Update carried flag position & check capture at home base (or force-drop if driving).
			if(state_.flagStatus[enemyTeam] == CtfFlagStatus::Carried &&
			   state_.carrierPlayerId[enemyTeam] == p.playerId){
				if(isDriving){
					state_.flagStatus[enemyTeam] = CtfFlagStatus::Dropped;
					state_.flagPos[enemyTeam] = p.position;
					state_.carrierPlayerId[enemyTeam] = kInvalidPlayerId;
					flagDroppedAtMs_[enemyTeam] = nowMs;
					changed = true;
				}else{
					state_.flagPos[enemyTeam] = p.position;
					if(state_.flagStatus[myTeam] == CtfFlagStatus::AtBase &&
					   WithinProximity3D(p.position, state_.basePos[myTeam], 3.5f)){
						state_.teamCaptures[myTeam] += 1;
						state_.flagStatus[enemyTeam] = CtfFlagStatus::AtBase;
						state_.flagPos[enemyTeam] = state_.basePos[enemyTeam];
						state_.carrierPlayerId[enemyTeam] = kInvalidPlayerId;
						awardsOut.push_back({ p.playerId, myTeam, 250u });
						changed = true;
						if(state_.teamCaptures[myTeam] >= state_.captureLimit){
							state_.roundEnded = true;
							state_.winnerIdOrTeam = myTeam;
							roundEndedAtMs_ = nowMs;
							return true;
						}
					}
				}
			}

			// Grab enemy flag if AtBase or Dropped (on-foot or passenger only — never from driver seat!).
			if(!isDriving &&
			   state_.flagStatus[enemyTeam] != CtfFlagStatus::Carried &&
			   WithinProximity3D(p.position, state_.flagPos[enemyTeam], 2.5f)){
				state_.flagStatus[enemyTeam] = CtfFlagStatus::Carried;
				state_.carrierPlayerId[enemyTeam] = p.playerId;
				state_.flagPos[enemyTeam] = p.position;
				changed = true;
			}

			// Defender touch-returns own Dropped flag.
			if(state_.flagStatus[myTeam] == CtfFlagStatus::Dropped &&
			   WithinProximity3D(p.position, state_.flagPos[myTeam], 2.5f)){
				state_.flagStatus[myTeam] = CtfFlagStatus::AtBase;
				state_.flagPos[myTeam] = state_.basePos[myTeam];
				state_.carrierPlayerId[myTeam] = kInvalidPlayerId;
				awardsOut.push_back({ p.playerId, myTeam, 50u });
				changed = true;
			}
		}

		// Drop flag if carrier disconnected or died outside kill hook.
		for(int t = 0; t < 2; ++t){
			if(state_.flagStatus[t] != CtfFlagStatus::Carried) continue;
			bool carrierAlive = false;
			for(const auto &p : players){
				if(p.playerId == state_.carrierPlayerId[t] && p.alive){
					carrierAlive = true;
					break;
				}
			}
			if(!carrierAlive){
				state_.flagStatus[t] = CtfFlagStatus::Dropped;
				state_.carrierPlayerId[t] = kInvalidPlayerId;
				flagDroppedAtMs_[t] = nowMs;
				changed = true;
			}
		}
		state_.primaryObjectivePos = state_.flagPos[1];
		return changed;
	}

	bool StepRatRace(uint32_t nowMs,
	                 const std::vector<ObjectivePlayerInput> &players,
	                 std::vector<ObjectiveScoreAward> &awardsOut)
	{
		bool changed = false;
		if(state_.ratCarrierPlayerId == kInvalidPlayerId){
			for(const auto &p : players){
				if(!p.alive || p.playerId >= 32u) continue;
				// Rat bullion carrier must be on-foot or passenger (no driving while holding!).
				if(p.inVehicle && p.vehicleSeat == 0u) continue;
				if(WithinProximity3D(p.position, state_.ratPos, 2.5f)){
					state_.ratCarrierPlayerId = p.playerId;
					state_.ratPos = p.position;
					state_.primaryObjectivePos = p.position;
					lastScoreTickMs_ = nowMs;
					changed = true;
					break;
				}
			}
			return changed;
		}

		const ObjectivePlayerInput *carrier = nullptr;
		for(const auto &p : players){
			if(p.playerId == state_.ratCarrierPlayerId && p.alive){
				carrier = &p;
				break;
			}
		}
		if(!carrier || (carrier->inVehicle && carrier->vehicleSeat == 0u)){
			if(carrier)
				state_.ratPos = carrier->position;
			state_.primaryObjectivePos = state_.ratPos;
			state_.ratCarrierPlayerId = kInvalidPlayerId;
			return true;
		}
		state_.ratPos = carrier->position;
		state_.primaryObjectivePos = carrier->position;

		if(nowMs >= lastScoreTickMs_ + 1000u){
			lastScoreTickMs_ = nowMs;
			if(carrier->playerId < 32u){
				// +1 sec/point toward 60-second intense chase (prevents 10-second instant wins).
				state_.ratHoldScores[carrier->playerId] += 1u;
				awardsOut.push_back({ carrier->playerId, carrier->teamId, 10u });
				changed = true;
				if(state_.ratHoldScores[carrier->playerId] >= state_.ratTargetScore){
					state_.roundEnded = true;
					state_.winnerIdOrTeam = carrier->playerId;
					roundEndedAtMs_ = nowMs;
				}
			}
		}
		return changed;
	}

	bool StepDomination(uint32_t nowMs, uint32_t dtMs,
	                    const std::vector<ObjectivePlayerInput> &players,
	                    std::vector<ObjectiveScoreAward> &awardsOut)
	{
		bool changed = false;
		// Star Wars: Battlefront (2004/2005) style capture rate:
		// 1 player = 1.0x (30.0s neutral -> captured, 60.0s full enemy -> neutral -> friendly);
		// additional friendly teammates in the zone scale capture speed up to 2.0x (15.0s / 30.0s)!
		const float baseStepDelta = (static_cast<float>(dtMs) / (kDomCaptureDurationSec * 1000.0f)) * 100.0f;
		uint8_t newContestedMask = 0u;

		for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
			int teamCount[2] = { 0, 0 };
			for(const auto &p : players){
				if(!p.alive) continue;
				if(WithinProximity3D(p.position, state_.domZonePos[z], 6.8f)){
					teamCount[p.teamId % 2u] += 1;
				}
			}
			if(teamCount[0] > 0 && teamCount[1] > 0){
				newContestedMask |= static_cast<uint8_t>(1u << z);
			}else if(teamCount[0] > 0 && teamCount[1] == 0){
				// Red (Team 0) pushes progress toward -100 (1p = 1.0x, 2p = 1.5x, 3p+ = 2.0x).
				const float speedMult = std::min(2.0f, 1.0f + 0.5f * static_cast<float>(teamCount[0] - 1));
				const float stepDelta = baseStepDelta * speedMult;
				const float prevF = domProgressFloat_[z];
				domProgressFloat_[z] = std::max(-100.0f, prevF - stepDelta);
				const int8_t nextI = static_cast<int8_t>(std::lround(domProgressFloat_[z]));
				if(nextI != state_.domProgress[z]){
					state_.domProgress[z] = nextI;
					changed = true;
				}
				// Neutralize immediately upon draining Blue (+100) down to 0!
				if(state_.domOwnerTeam[z] == 1u && domProgressFloat_[z] <= 0.0f){
					state_.domOwnerTeam[z] = 0xFFu;
					changed = true;
				}
				// Fully capture for Red upon reaching -100!
				if(domProgressFloat_[z] <= -99.9f && state_.domOwnerTeam[z] != 0u){
					domProgressFloat_[z] = -100.0f;
					state_.domProgress[z] = -100;
					state_.domOwnerTeam[z] = 0u;
					for(const auto &p : players){
						if(p.alive && (p.teamId % 2u) == 0u &&
						   WithinProximity3D(p.position, state_.domZonePos[z], 6.8f)){
							awardsOut.push_back({ p.playerId, 0u, 50u });
						}
					}
					changed = true;
				}
			}else if(teamCount[1] > 0 && teamCount[0] == 0){
				// Blue (Team 1) pushes progress toward +100 (1p = 1.0x, 2p = 1.5x, 3p+ = 2.0x).
				const float speedMult = std::min(2.0f, 1.0f + 0.5f * static_cast<float>(teamCount[1] - 1));
				const float stepDelta = baseStepDelta * speedMult;
				const float prevF = domProgressFloat_[z];
				domProgressFloat_[z] = std::min(100.0f, prevF + stepDelta);
				const int8_t nextI = static_cast<int8_t>(std::lround(domProgressFloat_[z]));
				if(nextI != state_.domProgress[z]){
					state_.domProgress[z] = nextI;
					changed = true;
				}
				// Neutralize immediately upon draining Red (-100) up to 0!
				if(state_.domOwnerTeam[z] == 0u && domProgressFloat_[z] >= 0.0f){
					state_.domOwnerTeam[z] = 0xFFu;
					changed = true;
				}
				// Fully capture for Blue upon reaching +100!
				if(domProgressFloat_[z] >= 99.9f && state_.domOwnerTeam[z] != 1u){
					domProgressFloat_[z] = 100.0f;
					state_.domProgress[z] = 100;
					state_.domOwnerTeam[z] = 1u;
					for(const auto &p : players){
						if(p.alive && (p.teamId % 2u) == 1u &&
						   WithinProximity3D(p.position, state_.domZonePos[z], 6.8f)){
							awardsOut.push_back({ p.playerId, 1u, 50u });
						}
					}
					changed = true;
				}
			}
		}
		if(newContestedMask != state_.domContestedMask){
			state_.domContestedMask = newContestedMask;
			changed = true;
		}

		// 5-Zone Total Domination Lockdown: if one team holds ALL 5 zones, start a 30-second countdown.
		// If the opposing team neutralizes even 1 zone before 30 s expires, lockdown cancels!
		int ownedCount[2] = { 0, 0 };
		for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
			if(state_.domOwnerTeam[z] < 2u)
				ownedCount[state_.domOwnerTeam[z]] += 1;
		}
		const uint8_t fullHolder =
			(ownedCount[0] == static_cast<int>(ObjectiveStateSnapshot::kDomZoneCount)) ? 0u :
			((ownedCount[1] == static_cast<int>(ObjectiveStateSnapshot::kDomZoneCount)) ? 1u : kInvalidPlayerId);
		if(fullHolder != kInvalidPlayerId){
			if(state_.domLockdownTeam != fullHolder){
				state_.domLockdownTeam = fullHolder;
				domLockdownStartedMs_ = nowMs;
				state_.domLockdownRemainingSec = static_cast<uint16_t>(kDomLockdownDurationMs / 1000u);
				changed = true;
			}else{
				const uint32_t elapsed = (nowMs >= domLockdownStartedMs_) ? (nowMs - domLockdownStartedMs_) : 0u;
				if(elapsed >= kDomLockdownDurationMs){
					state_.domLockdownRemainingSec = 0u;
					state_.roundEnded = true;
					state_.winnerIdOrTeam = fullHolder;
					roundEndedAtMs_ = nowMs;
					for(const auto &p : players){
						if((p.teamId % 2u) == fullHolder)
							awardsOut.push_back({ p.playerId, fullHolder, 200u });
					}
					return true;
				}
				const uint16_t remSec = static_cast<uint16_t>((kDomLockdownDurationMs - elapsed + 999u) / 1000u);
				if(remSec != state_.domLockdownRemainingSec){
					state_.domLockdownRemainingSec = remSec;
					changed = true;
				}
			}
		}else if(state_.domLockdownTeam != kInvalidPlayerId){
			state_.domLockdownTeam = kInvalidPlayerId;
			state_.domLockdownRemainingSec = 0u;
			domLockdownStartedMs_ = 0u;
			changed = true;
		}

		if(lastScoreTickMs_ == 0)
			lastScoreTickMs_ = nowMs;
		if(nowMs >= lastScoreTickMs_ + 1000u){
			lastScoreTickMs_ = nowMs;
			uint16_t teamGain[2] = { 0, 0 };
			for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
				if(state_.domOwnerTeam[z] < 2u)
					teamGain[state_.domOwnerTeam[z]] += 5u;
			}
			for(uint8_t t = 0; t < 2u; ++t){
				if(teamGain[t] == 0) continue;
				state_.domTeamScore[t] = static_cast<uint16_t>(state_.domTeamScore[t] + teamGain[t]);
				changed = true;
				// Credit territory tick score across ALL teammates on the scoreboard.
				for(const auto &p : players){
					if((p.teamId % 2u) == t){
						awardsOut.push_back({ p.playerId, t, teamGain[t] });
					}
				}
				if(state_.domTeamScore[t] >= state_.domTargetScore){
					state_.roundEnded = true;
					state_.winnerIdOrTeam = t;
					roundEndedAtMs_ = nowMs;
					break;
				}
			}
		}
		return changed;
	}

	bool StepGtaRace(uint32_t nowMs,
	                 const std::vector<ObjectivePlayerInput> &players,
	                 std::vector<ObjectiveScoreAward> &awardsOut)
	{
		bool changed = false;
		if(state_.checkpointCount == 0) return false;

		const uint8_t initialCp = (state_.checkpointCount > 1u) ? 1u : 0u;
		for(const auto &p : players){
			if(!p.alive || p.playerId == kInvalidPlayerId) continue;
			RacePlayerProgress *prog = nullptr;
			for(auto &rp : state_.raceProgress){
				if(rp.playerId == p.playerId){ prog = &rp; break; }
			}
			if(!prog){
				state_.raceProgress.push_back({ p.playerId, 0, initialCp });
				prog = &state_.raceProgress.back();
				changed = true;
			}
			const uint8_t cp = prog->nextCheckpoint % state_.checkpointCount;
			// Require being inside a vehicle to register GTA Race checkpoints (no sprinting across on foot!).
			if(!p.inVehicle)
				continue;
			// 16 m road-width capture radius matches the 10 m cyan gate cylinder across multi-lane streets.
			if(WithinProximity3D(p.position, state_.checkpoints[cp], 16.0f, 8.0f)){
				uint32_t pts = 50u;
				const bool crossedFinishLine = (cp == 0u);
				if(crossedFinishLine){
					prog->lap += 1;
					pts += 200u;
				}
				prog->nextCheckpoint = static_cast<uint8_t>((cp + 1u) % state_.checkpointCount);
				awardsOut.push_back({ p.playerId, p.teamId, pts });
				changed = true;
				if(prog->lap >= state_.targetLaps){
					state_.roundEnded = true;
					state_.winnerIdOrTeam = p.playerId;
					roundEndedAtMs_ = nowMs;
					return true;
				}
			}
		}
		return changed;
	}

	void ConcludeCopsAndCrooksRound(uint8_t roundWinnerTeam, uint32_t nowMs)
	{
		state_.roundEnded = true;
		state_.winnerIdOrTeam = roundWinnerTeam;
		if(roundWinnerTeam < 2u)
			state_.teamRoundWins[roundWinnerTeam] += 1u;
		roundEndedAtMs_ = nowMs;

		const uint16_t played = static_cast<uint16_t>(state_.teamRoundWins[0] + state_.teamRoundWins[1]);
		if(state_.isBonusTiebreakerRound){
			// Bonus tiebreaker settled the match!
			state_.matchComplete = true;
			state_.matchWinnerTeam = roundWinnerTeam;
		}else if(played >= state_.targetRounds){
			if(state_.teamRoundWins[0] != state_.teamRoundWins[1]){
				state_.matchComplete = true;
				state_.matchWinnerTeam = (state_.teamRoundWins[0] > state_.teamRoundWins[1]) ? 0u : 1u;
			}else{
				// Tied after targetRounds (e.g. 5-5 after 10 rounds) -> trigger 1 final sudden-death bonus round!
				state_.isBonusTiebreakerRound = true;
				state_.matchComplete = false;
				state_.matchWinnerTeam = kInvalidPlayerId;
			}
		}
	}

	bool StepCopsAndCrooks(uint32_t nowMs,
	                       const std::vector<ObjectivePlayerInput> &players,
	                       std::vector<ObjectiveScoreAward> &awardsOut)
	{
		bool changed = false;
		std::vector<uint8_t> crookIds;
		std::vector<uint8_t> copIds;
		for(const auto &p : players){
			if((p.teamId % 2u) == 0u) crookIds.push_back(p.playerId);
			else copIds.push_back(p.playerId);
		}
		std::sort(crookIds.begin(), crookIds.end());
		std::sort(copIds.begin(), copIds.end());

		const bool bothNow = (!crookIds.empty() && !copIds.empty());
		if(bothNow != state_.bothTeamsPresent){
			state_.bothTeamsPresent = bothNow;
			changed = true;
		}

		// Counter-Strike style round rotation for Boss, Designated Driver, and Police Captain:
		// Every round rotates who is Boss, who drives the Boss's car, and who is the Cop Captain!
		const size_t rot = (state_.roundNumber > 0u) ? static_cast<size_t>(state_.roundNumber - 1u) : 0u;
		uint8_t desiredBoss = kInvalidPlayerId;
		uint8_t desiredCaptain = kInvalidPlayerId;
		std::vector<uint8_t> orderedCrooks;
		std::vector<uint8_t> orderedCops;

		if(crookIds.size() >= 2u){
			desiredBoss = crookIds[rot % crookIds.size()];
			std::vector<uint8_t> nonBoss;
			nonBoss.reserve(crookIds.size() - 1u);
			for(uint8_t id : crookIds){
				if(id != desiredBoss) nonBoss.push_back(id);
			}
			const size_t drvIdx = rot % nonBoss.size();
			orderedCrooks.push_back(nonBoss[drvIdx]); // Seat 0: Designated Driver
			orderedCrooks.push_back(desiredBoss);     // Seat 1: THE BOSS (Passenger!)
			for(size_t i = 1; i < nonBoss.size(); ++i)
				orderedCrooks.push_back(nonBoss[(drvIdx + i) % nonBoss.size()]);
		}else if(!crookIds.empty()){
			desiredBoss = crookIds[0];
			orderedCrooks.push_back(crookIds[0]); // 1v1 fallback: Boss drives solo
		}

		if(copIds.size() >= 2u){
			desiredCaptain = copIds[rot % copIds.size()];
			std::vector<uint8_t> nonCpt;
			nonCpt.reserve(copIds.size() - 1u);
			for(uint8_t id : copIds){
				if(id != desiredCaptain) nonCpt.push_back(id);
			}
			const size_t drvIdx = rot % nonCpt.size();
			orderedCops.push_back(nonCpt[drvIdx]); // Seat 0: Cop Patrol Driver
			orderedCops.push_back(desiredCaptain); // Seat 1: POLICE CAPTAIN (Passenger!)
			for(size_t i = 1; i < nonCpt.size(); ++i)
				orderedCops.push_back(nonCpt[(drvIdx + i) % nonCpt.size()]);
		}else if(!copIds.empty()){
			desiredCaptain = copIds[0];
			orderedCops.push_back(copIds[0]);
		}

		std::vector<CrewSeatAssignment> nextAssign;
		nextAssign.reserve(orderedCrooks.size() + orderedCops.size());
		for(size_t i = 0; i < orderedCrooks.size(); ++i){
			nextAssign.push_back({
				orderedCrooks[i], 0u,
				static_cast<uint8_t>(i / 4u),
				static_cast<uint8_t>(i % 4u)
			});
		}
		for(size_t i = 0; i < orderedCops.size(); ++i){
			nextAssign.push_back({
				orderedCops[i], 1u,
				static_cast<uint8_t>(i / 4u),
				static_cast<uint8_t>(i % 4u)
			});
		}
		bool assignChanged = (nextAssign.size() != state_.crewAssignments.size());
		for(size_t i = 0; !assignChanged && i < nextAssign.size(); ++i){
			if(nextAssign[i].playerId != state_.crewAssignments[i].playerId ||
			   nextAssign[i].teamId != state_.crewAssignments[i].teamId ||
			   nextAssign[i].crewCarIndex != state_.crewAssignments[i].crewCarIndex ||
			   nextAssign[i].seatIndex != state_.crewAssignments[i].seatIndex){
				assignChanged = true;
			}
		}
		if(assignChanged){
			state_.crewAssignments = std::move(nextAssign);
			changed = true;
		}

		// Lock Boss & Captain for the active round (only reassign if current holder disconnected).
		bool currentBossPresent = false;
		bool currentCaptainPresent = false;
		const ObjectivePlayerInput *bossInput = nullptr;
		for(const auto &p : players){
			if(p.playerId == state_.bossPlayerId && (p.teamId % 2u) == 0u){
				currentBossPresent = true;
				bossInput = &p;
			}
			if(p.playerId == state_.captainPlayerId && (p.teamId % 2u) == 1u){
				currentCaptainPresent = true;
			}
		}
		if(!currentBossPresent && desiredBoss != state_.bossPlayerId){
			state_.bossPlayerId = desiredBoss;
			changed = true;
			bossInput = nullptr;
			for(const auto &p : players){
				if(p.playerId == state_.bossPlayerId){ bossInput = &p; break; }
			}
		}
		if(!currentCaptainPresent && desiredCaptain != state_.captainPlayerId){
			state_.captainPlayerId = desiredCaptain;
			state_.captainAlive = true;
			changed = true;
		}

		if(bossInput && bossInput->alive){
			if(Dist2DSq(state_.bossPos, bossInput->position) > 2.0f * 2.0f){
				state_.bossPos = bossInput->position;
				changed = true;
			}

			// Police Captain live-tracking vs. stale-intel proximity re-acquisition!
			if(state_.captainAlive){
				if(Dist2DSq(state_.bossLastKnownPos, bossInput->position) > 2.0f * 2.0f || state_.bossIntelStale){
					state_.bossLastKnownPos = bossInput->position;
					state_.bossIntelStale = false;
					changed = true;
				}
			}else{
				// Captain is dead: Cops ONLY update Boss intel when an alive Cop spots Boss within 48m (58m hysteresis)!
				const float spotRadius = state_.bossIntelStale ? 48.0f : 58.0f;
				const float spotRadiusSq = spotRadius * spotRadius;
				bool copSpottedBoss = false;
				for(const auto &p : players){
					if(p.alive && (p.teamId % 2u) == 1u &&
					   Dist2DSq(p.position, bossInput->position) <= spotRadiusSq){
						copSpottedBoss = true;
						break;
					}
				}
				if(copSpottedBoss){
					if(state_.bossIntelStale || Dist2DSq(state_.bossLastKnownPos, bossInput->position) > 2.0f * 2.0f){
						state_.bossLastKnownPos = bossInput->position;
						state_.bossIntelStale = false;
						changed = true;
					}
				}else if(!state_.bossIntelStale){
					state_.bossIntelStale = true;
					changed = true;
				}
			}

			// Require at least 1 Cop & 1 Crook before Boss can complete the escape.
			if(state_.bothTeamsPresent &&
			   WithinProximity3D(bossInput->position, state_.getawayPos, 6.5f, 7.0f)){
				ConcludeCopsAndCrooksRound(0u, nowMs);
				awardsOut.push_back({ bossInput->playerId, 0u, 300u });
				return true;
			}
		}
		return changed;
	}

	ObjectiveStateSnapshot state_{};
	std::array<Vec3, 4> curatedCashSpawnPositions_{};
	std::array<Vec3, 3> curatedStashZones_{};
	bool hasCuratedStash_ = false;
	uint8_t stashRotationIdx_ = 0u;
	uint32_t lastStepMs_ = 0;
	uint32_t lastScoreTickMs_ = 0;
	uint32_t roundEndedAtMs_ = 0;
	std::array<uint32_t, 2> flagDroppedAtMs_{ 0, 0 };
	std::array<float, ObjectiveStateSnapshot::kDomZoneCount> domProgressFloat_{};
	uint32_t domLockdownStartedMs_ = 0;
	uint32_t resetCounter_ = 0;
	uint32_t lastRatSpawnIdx_ = 0;
	uint16_t objectiveTargetOverride_ = 0;
};

// Computes 2-wide road starting grid placement for GTA Race facing Checkpoint #0.
inline void ComputeRaceGridStart(const ObjectiveStateSnapshot &s, uint8_t slot,
                                 Vec3 &outPos, float &outHeadingRad)
{
	const Vec3 cp0 = s.checkpoints[0];
	const Vec3 cp1 = (s.checkpointCount > 1u) ? s.checkpoints[1] : Vec3{ cp0.x, cp0.y + 40.0f, cp0.z };
	float dx = cp1.x - cp0.x;
	float dy = cp1.y - cp0.y;
	const float len = std::sqrt(dx * dx + dy * dy);
	if(len > 1e-3f){ dx /= len; dy /= len; }
	else { dx = 0.0f; dy = 1.0f; }
	// GTA III heading: 0 = North (+Y), +angle = CCW (-X) -> atan2(-dx, dy).
	outHeadingRad = std::atan2(-dx, dy);
	const float rightX = dy;
	const float rightY = -dx;
	const int row = static_cast<int>(slot / 2u);
	const float lane = (slot % 2u == 0u) ? -2.2f : 2.2f;
	const float backDist = 14.0f + static_cast<float>(row) * 7.5f;
	outPos = {
		cp0.x - dx * backDist + rightX * lane,
		cp0.y - dy * backDist + rightY * lane,
		cp0.z
	};
}

inline uint8_t ComputeRaceRank(const ObjectiveStateSnapshot &s, uint8_t playerId, uint8_t &outTotalRacers)
{
	outTotalRacers = static_cast<uint8_t>(std::max<size_t>(1u, s.raceProgress.size()));
	auto progressOrder = [&](const RacePlayerProgress &rp) -> uint32_t {
		// Racers start at CP 1 and complete each lap by crossing CP 0 (Start/Finish line).
		const uint32_t passedInLap = (s.checkpointCount > 1u)
			? (rp.nextCheckpoint == 0u ? static_cast<uint32_t>(s.checkpointCount - 1u) : static_cast<uint32_t>(rp.nextCheckpoint - 1u))
			: 0u;
		return static_cast<uint32_t>(rp.lap) * 32u + passedInLap;
	};
	uint32_t myScore = 0u;
	for(const auto &rp : s.raceProgress){
		if(rp.playerId == playerId){
			myScore = progressOrder(rp);
			break;
		}
	}
	uint8_t rank = 1u;
	for(const auto &rp : s.raceProgress){
		if(rp.playerId == playerId) continue;
		const uint32_t other = progressOrder(rp);
		if(other > myScore)
			++rank;
	}
	return rank;
}

inline Vec3 PrimaryNavigationTargetForPlayer(const ObjectiveStateSnapshot &s,
                                             uint8_t localPlayerId,
                                             uint8_t localTeamId)
{
	switch(s.mode){
	case GameModeId::FenTy4_StashTheCash:
		if(localPlayerId < 32u && s.playerCarriedCash[localPlayerId] > 0)
			return s.stashZonePos;
		for(int i = 0; i < 4; ++i){
			if((s.activeCashMask & (1u << i)) != 0)
				return s.cashPositions[i];
		}
		return s.stashZonePos;
	case GameModeId::FenTy5_CaptureTheFlag: {
		const uint8_t myTeam = static_cast<uint8_t>(localTeamId % 2u);
		const uint8_t enemyTeam = static_cast<uint8_t>(1u - myTeam);
		if(s.flagStatus[enemyTeam] == CtfFlagStatus::Carried && s.carrierPlayerId[enemyTeam] == localPlayerId)
			return s.basePos[myTeam];
		return s.flagPos[enemyTeam];
	}
	case GameModeId::FenTy6_RatRace:
		return s.ratPos;
	case GameModeId::FenTy7_Domination:
		for(size_t z = 0; z < ObjectiveStateSnapshot::kDomZoneCount; ++z){
			if(s.domOwnerTeam[z] != static_cast<uint8_t>(localTeamId % 2u))
				return s.domZonePos[z];
		}
		return s.domZonePos[0];
	case GameModeId::GtaRace:
		for(const auto &rp : s.raceProgress){
			if(rp.playerId == localPlayerId && s.checkpointCount > 0)
				return s.checkpoints[rp.nextCheckpoint % s.checkpointCount];
		}
		return (s.checkpointCount > 1u) ? s.checkpoints[1] : s.checkpoints[0];
	case GameModeId::CopsAndCrooks:
		// Asymmetric intelligence: Crooks see the secret Getaway; Cops track Boss's live OR stale last-known position!
		if((localTeamId % 2u) == 1u && s.bossPlayerId != kInvalidPlayerId)
			return s.bossLastKnownPos;
		return s.getawayPos;
	default:
		return s.primaryObjectivePos;
	}
}

inline std::string FormatObjectiveSummary(const ObjectiveStateSnapshot &s,
                                          uint8_t localPlayerId,
                                          uint8_t localTeamId)
{
	char buf[96]{};
	switch(s.mode){
	case GameModeId::FenTy4_StashTheCash: {
		const uint16_t carried = (localPlayerId < 32u) ? s.playerCarriedCash[localPlayerId] : 0u;
		const uint32_t banked = (localPlayerId < 32u) ? s.playerBankedCash[localPlayerId] : 0u;
		std::snprintf(buf, sizeof(buf), "CARRY $%u | BANK $%u/$%u",
		              static_cast<unsigned>(carried),
		              static_cast<unsigned>(banked),
		              static_cast<unsigned>(s.cashWinTarget));
		return buf;
	}
	case GameModeId::FenTy5_CaptureTheFlag: {
		auto flagTag = [](CtfFlagStatus st, uint8_t carrier) -> std::string {
			if(st == CtfFlagStatus::Carried) return "TAKEN(P" + std::to_string(unsigned(carrier)) + ")";
			if(st == CtfFlagStatus::Dropped) return "DROPPED";
			return "BASE";
		};
		std::snprintf(buf, sizeof(buf), "CTF R%u-B%u/%u | R:%s B:%s",
		              static_cast<unsigned>(s.teamCaptures[0]),
		              static_cast<unsigned>(s.teamCaptures[1]),
		              static_cast<unsigned>(s.captureLimit),
		              flagTag(s.flagStatus[0], s.carrierPlayerId[0]).c_str(),
		              flagTag(s.flagStatus[1], s.carrierPlayerId[1]).c_str());
		return buf;
	}
	case GameModeId::FenTy6_RatRace:
		if(s.ratCarrierPlayerId == kInvalidPlayerId)
			return "RAT UNCLAIMED - GRAB GOLDEN BEACON";
		std::snprintf(buf, sizeof(buf), "RAT HELD BY P%u (%us/%us)",
		              static_cast<unsigned>(s.ratCarrierPlayerId),
		              static_cast<unsigned>(s.ratCarrierPlayerId < 32u ? s.ratHoldScores[s.ratCarrierPlayerId] : 0u),
		              static_cast<unsigned>(s.ratTargetScore));
		return buf;
	case GameModeId::FenTy7_Domination: {
		auto ch = [&](size_t z) -> char {
			return s.domOwnerTeam[z] == 0 ? 'R' : (s.domOwnerTeam[z] == 1 ? 'B' : '-');
		};
		if(s.domLockdownTeam < 2u){
			std::snprintf(buf, sizeof(buf), "DOM R%u-B%u | %s LOCKDOWN %us! (%c%c%c%c%c)",
			              static_cast<unsigned>(s.domTeamScore[0]),
			              static_cast<unsigned>(s.domTeamScore[1]),
			              s.domLockdownTeam == 0u ? "RED" : "BLU",
			              static_cast<unsigned>(s.domLockdownRemainingSec),
			              ch(0), ch(1), ch(2), ch(3), ch(4));
		}else{
			std::snprintf(buf, sizeof(buf), "DOM RED %u - %u BLU /%u (%c%c%c%c%c)%s",
			              static_cast<unsigned>(s.domTeamScore[0]),
			              static_cast<unsigned>(s.domTeamScore[1]),
			              static_cast<unsigned>(s.domTargetScore),
			              ch(0), ch(1), ch(2), ch(3), ch(4),
			              s.domContestedMask != 0u ? " [CONTESTED]" : "");
		}
		return buf;
	}
	case GameModeId::GtaRace: {
		uint8_t lap = 0, cp = (s.checkpointCount > 1u) ? 1u : 0u, total = 1;
		for(const auto &rp : s.raceProgress){
			if(rp.playerId == localPlayerId){ lap = rp.lap; cp = rp.nextCheckpoint; break; }
		}
		const uint8_t passedInLap = (s.checkpointCount > 1u)
			? (cp == 0u ? static_cast<uint8_t>(s.checkpointCount - 1u) : static_cast<uint8_t>(cp - 1u))
			: 0u;
		const uint8_t rank = ComputeRaceRank(s, localPlayerId, total);
		std::snprintf(buf, sizeof(buf), "POS %u/%u | LAP %u/%u | CP %u/%u",
		              static_cast<unsigned>(rank),
		              static_cast<unsigned>(total),
		              static_cast<unsigned>(std::min<uint8_t>(s.targetLaps, static_cast<uint8_t>(lap + 1u))),
		              static_cast<unsigned>(s.targetLaps),
		              static_cast<unsigned>(passedInLap),
		              static_cast<unsigned>(s.checkpointCount));
		return buf;
	}
	case GameModeId::CopsAndCrooks:
		if(!s.bothTeamsPresent)
			return "WAITING FOR BOTH TEAMS (NEED CROOKS & COPS)";
		if(s.bossPlayerId == kInvalidPlayerId)
			return "WAITING FOR CROOKS BOSS";
		{
			const char *roleStr =
				(localPlayerId == s.bossPlayerId) ? "YOU ARE BOSS" :
				((localPlayerId == s.captainPlayerId) ? "YOU ARE CAPTAIN" :
				 ((localTeamId % 2u) == 0u ? "CROOKS" : "COPS"));
			const char *intelStr =
				((localTeamId % 2u) == 0u) ? "" :
				(s.bossIntelStale ? " [INTEL STALE!]" : (s.captainAlive ? " [LIVE]" : " [SPOTTED!]"));
			if(s.isBonusTiebreakerRound){
				std::snprintf(buf, sizeof(buf), "BONUS FINAL | CRK %u-%u COP | %s%s",
				              unsigned(s.teamRoundWins[0]), unsigned(s.teamRoundWins[1]), roleStr, intelStr);
			}else{
				std::snprintf(buf, sizeof(buf), "R%u/%u CRK %u-%u COP | %s%s",
				              unsigned(s.roundNumber), unsigned(s.targetRounds),
				              unsigned(s.teamRoundWins[0]), unsigned(s.teamRoundWins[1]),
				              roleStr, intelStr);
			}
			return buf;
		}
	default:
		return {};
	}
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_OBJECTIVE_MODES_H
