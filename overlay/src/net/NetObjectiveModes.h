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

	// FEN_TY7: Domination
	std::array<Vec3, 3> domZonePos{};
	std::array<uint8_t, 3> domOwnerTeam{ 0xFFu, 0xFFu, 0xFFu };
	std::array<int8_t, 3> domProgress{ 0, 0, 0 }; // -100 = Team 0, +100 = Team 1
	std::array<uint16_t, 2> domTeamScore{ 0, 0 };
	uint16_t domTargetScore = 450; // +5/sec per zone -> ~2-3 min tactical tug-of-war

	// GtaRace
	uint8_t checkpointCount = 6;
	uint8_t targetLaps = 2;
	std::array<Vec3, 8> checkpoints{};
	std::vector<RacePlayerProgress> raceProgress;

	// CopsAndCrooks
	uint8_t bossPlayerId = kInvalidPlayerId;
	Vec3 getawayPos{};
	Vec3 bossPos{};
	bool bothTeamsPresent = false;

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
			for(int z = 0; z < 3; ++z){
				w.WriteF32(domZonePos[z].x);
				w.WriteF32(domZonePos[z].y);
				w.WriteF32(domZonePos[z].z);
				w.WriteU8(domOwnerTeam[z]);
				w.WriteI8(domProgress[z]);
			}
			break;
		}
		case GameModeId::GtaRace: {
			const uint8_t cpCount = std::min<uint8_t>(8u, checkpointCount);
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
			w.WriteU8(bothTeamsPresent ? 1u : 0u);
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
			if(!r.ReadU16(domTargetScore) || !r.ReadU16(domTeamScore[0]) || !r.ReadU16(domTeamScore[1]))
				return false;
			for(int z = 0; z < 3; ++z){
				if(!r.ReadF32(domZonePos[z].x) || !r.ReadF32(domZonePos[z].y) || !r.ReadF32(domZonePos[z].z) ||
				   !r.ReadU8(domOwnerTeam[z]) || !r.ReadI8(domProgress[z]))
					return false;
			}
			return true;
		}
		case GameModeId::GtaRace: {
			if(!r.ReadU8(checkpointCount) || !r.ReadU8(targetLaps) || checkpointCount > 8u)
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
			uint8_t bothFlag = 0;
			if(!r.ReadU8(bossPlayerId) ||
			   !r.ReadF32(getawayPos.x) || !r.ReadF32(getawayPos.y) || !r.ReadF32(getawayPos.z) ||
			   !r.ReadF32(bossPos.x) || !r.ReadF32(bossPos.y) || !r.ReadF32(bossPos.z) ||
			   !r.ReadU8(bothFlag))
				return false;
			bothTeamsPresent = (bothFlag != 0u);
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

	void Reset(GameModeId mode, ArenaMapId arena, uint16_t roundNum = 1)
	{
		state_ = ObjectiveStateSnapshot{};
		state_.mode = mode;
		state_.arena = arena;
		state_.roundNumber = roundNum;
		lastStepMs_ = 0;
		lastScoreTickMs_ = 0;
		roundEndedAtMs_ = 0;
		flagDroppedAtMs_ = { 0, 0 };

		const ArenaBounds b = GetArenaBounds(arena);
		const float r = b.openWorld ? 140.0f : std::min(b.radiusMeters * 0.60f, 140.0f);
		state_.primaryObjectivePos = { b.centerX, b.centerY, b.streetZ };

		// Curated real open-street coordinates for the major playable arenas so briefcases,
		// flags, domination zones, race checkpoints, and getaway zones never spawn inside buildings.
		struct ArenaStreetObjectives {
			bool curated = false;
			std::array<Vec3, 3> stashZones{};
			std::array<Vec3, 4> cash{};
			std::array<Vec3, 2> ctfBases{};
			Vec3 ratStart{};
			std::array<Vec3, 3> domZones{};
			std::array<Vec3, 6> raceLoop{};
			Vec3 getaway{};
		};
		auto getCurated = [](ArenaMapId a) -> ArenaStreetObjectives {
			ArenaStreetObjectives o{};
			switch(a){
			case ArenaMapId::LibertyCity:
			case ArenaMapId::Portland:
				o.curated = true;
				o.stashZones = {{
					{ 1045.0f, -210.0f, 14.8f }, // Hepburn Heights / Harwood road
					{ 1210.0f, -822.0f, 15.0f }, // Portland Docks
					{ 912.0f,  -395.0f, 14.8f }  // Red Light North
				}};
				o.cash = {{
					{ 892.75f,  -425.75f, 14.8f }, // Red Light District main street
					{ 995.0f,   -690.0f,  14.9f }, // Chinatown road
					{ 1145.0f,  -555.0f,  15.0f }, // Trenton avenue
					{ 1219.75f, -319.7f,  27.4f }  // Saint Mark's hill street
				}};
				o.ctfBases = {{
					{ 892.75f,  -425.75f, 14.8f }, // Red Light (Team 0 Red)
					{ 1210.0f,  -822.0f,  15.0f }  // Portland Docks (Team 1 Blue)
				}};
				o.ratStart = { 995.0f, -690.0f, 14.9f };
				o.domZones = {{
					{ 892.75f,  -425.75f, 14.8f }, // Zone A: Red Light
					{ 995.0f,   -690.0f,  14.9f }, // Zone B: Chinatown
					{ 1145.0f,  -555.0f,  15.0f }  // Zone C: Trenton
				}};
				o.raceLoop = {{
					{ 892.75f,  -425.75f, 14.8f },
					{ 1045.0f,  -210.0f,  14.8f },
					{ 1219.75f, -319.7f,  27.4f },
					{ 1145.0f,  -555.0f,  15.0f },
					{ 1210.0f,  -822.0f,  15.0f },
					{ 995.0f,   -690.0f,  14.9f }
				}};
				o.getaway = { 1210.0f, -822.0f, 15.0f }; // Portland Docks extraction
				break;
			case ArenaMapId::Chinatown:
				o.curated = true;
				o.stashZones = {{
					{ 995.0f,  -650.0f, 14.9f },
					{ 940.0f,  -670.0f, 14.9f },
					{ 1055.0f, -715.0f, 14.9f }
				}};
				o.cash = {{
					{ 995.0f,  -690.0f, 14.9f },
					{ 965.0f,  -685.0f, 14.9f },
					{ 1025.0f, -690.0f, 14.9f },
					{ 995.0f,  -722.0f, 14.9f }
				}};
				o.ctfBases = {{
					{ 920.0f,  -690.0f, 14.9f },
					{ 1070.0f, -690.0f, 14.9f }
				}};
				o.ratStart = { 995.0f, -690.0f, 14.9f };
				o.domZones = {{
					{ 940.0f,  -685.0f, 14.9f },
					{ 995.0f,  -690.0f, 14.9f },
					{ 1055.0f, -715.0f, 14.9f }
				}};
				o.raceLoop = {{
					{ 920.0f,  -690.0f, 14.9f },
					{ 995.0f,  -650.0f, 14.9f },
					{ 1070.0f, -690.0f, 14.9f },
					{ 1055.0f, -722.0f, 14.9f },
					{ 995.0f,  -722.0f, 14.9f },
					{ 940.0f,  -710.0f, 14.9f }
				}};
				o.getaway = { 1070.0f, -690.0f, 14.9f };
				break;
			case ArenaMapId::TheDocks:
				o.curated = true;
				o.stashZones = {{
					{ 1210.0f, -822.0f, 15.0f },
					{ 1255.0f, -895.0f, 15.0f },
					{ 1165.0f, -815.0f, 15.0f }
				}};
				o.cash = {{
					{ 1224.5f, -840.2f, 15.0f },
					{ 1191.6f, -870.0f, 15.0f },
					{ 1188.0f, -842.0f, 15.0f },
					{ 1235.0f, -875.0f, 15.0f }
				}};
				o.ctfBases = {{
					{ 1145.0f, -790.0f, 15.0f },
					{ 1275.0f, -920.0f, 15.0f }
				}};
				o.ratStart = { 1210.0f, -855.0f, 15.0f };
				o.domZones = {{
					{ 1165.0f, -815.0f, 15.0f },
					{ 1210.0f, -855.0f, 15.0f },
					{ 1255.0f, -895.0f, 15.0f }
				}};
				o.raceLoop = {{
					{ 1145.0f, -790.0f, 15.0f },
					{ 1210.0f, -822.0f, 15.0f },
					{ 1275.0f, -870.0f, 15.0f },
					{ 1255.0f, -920.0f, 15.0f },
					{ 1191.6f, -895.0f, 15.0f },
					{ 1165.0f, -842.0f, 15.0f }
				}};
				o.getaway = { 1275.0f, -920.0f, 15.0f };
				break;
			case ArenaMapId::Staunton:
				o.curated = true;
				o.stashZones = {{
					{ 38.75f,  -725.375f, 22.8f },
					{ 340.5f,  -1123.5f,  25.9f },
					{ 183.5f,  -120.0f,   16.2f }
				}};
				o.cash = {{
					{ 96.8f,   -1001.0f, 26.0f },
					{ 310.0f,  -1045.0f, 26.0f },
					{ 87.25f,  -1548.5f, 28.3f },
					{ 195.0f,  -545.0f,  26.0f }
				}};
				o.ctfBases = {{
					{ 38.75f,  -725.375f, 22.8f },
					{ 340.5f,  -1123.5f,  25.9f }
				}};
				o.ratStart = { 96.8f, -1001.0f, 26.0f };
				o.domZones = {{
					{ 38.75f,  -725.375f, 22.8f },
					{ 96.8f,   -1001.0f,  26.0f },
					{ 310.0f,  -1123.5f,  25.9f }
				}};
				o.raceLoop = {{
					{ 96.8f,   -1001.0f,  26.0f },
					{ 38.75f,  -725.375f, 22.8f },
					{ 195.0f,  -545.0f,   26.0f },
					{ 310.0f,  -1045.0f,  26.0f },
					{ 245.0f,  -1355.0f,  26.0f },
					{ 87.25f,  -1548.5f,  28.3f }
				}};
				o.getaway = { 87.25f, -1548.5f, 28.3f };
				break;
			case ArenaMapId::TheTower:
				o.curated = true;
				o.stashZones = {{
					{ 87.25f, -1515.0f, 28.3f },
					{ 45.0f,  -1510.0f, 28.3f },
					{ 130.0f, -1565.0f, 28.3f }
				}};
				o.cash = {{
					{ 87.25f, -1548.5f, 28.3f },
					{ 62.0f,  -1548.5f, 28.3f },
					{ 112.0f, -1548.5f, 28.3f },
					{ 95.0f,  -1585.0f, 28.3f }
				}};
				o.ctfBases = {{
					{ 25.0f,  -1490.0f, 28.3f },
					{ 155.0f, -1585.0f, 28.3f }
				}};
				o.ratStart = { 87.25f, -1548.5f, 28.3f };
				o.domZones = {{
					{ 45.0f,  -1510.0f, 28.3f },
					{ 87.25f, -1548.5f, 28.3f },
					{ 130.0f, -1565.0f, 28.3f }
				}};
				o.raceLoop = {{
					{ 25.0f,  -1490.0f, 28.3f },
					{ 87.25f, -1515.0f, 28.3f },
					{ 155.0f, -1548.5f, 28.3f },
					{ 130.0f, -1585.0f, 28.3f },
					{ 87.25f, -1585.0f, 28.3f },
					{ 45.0f,  -1548.5f, 28.3f }
				}};
				o.getaway = { 155.0f, -1585.0f, 28.3f };
				break;
			case ArenaMapId::BellevillePark:
				o.curated = true;
				o.stashZones = {{
					{ 38.75f, -725.375f, 22.8f },
					{ 96.8f,  -755.0f,   26.0f },
					{ 10.0f,  -685.0f,   22.8f }
				}};
				o.cash = {{
					{ 70.0f,  -690.0f, 26.0f },
					{ 10.0f,  -765.0f, 22.8f },
					{ 80.0f,  -790.0f, 26.0f },
					{ -15.0f, -720.0f, 26.0f }
				}};
				o.ctfBases = {{
					{ -25.0f, -645.0f, 26.0f },
					{ 110.0f, -805.0f, 26.0f }
				}};
				o.ratStart = { 38.75f, -725.375f, 22.8f };
				o.domZones = {{
					{ 10.0f,  -685.0f,   22.8f },
					{ 38.75f, -725.375f, 22.8f },
					{ 96.8f,  -765.0f,   26.0f }
				}};
				o.raceLoop = {{
					{ -25.0f, -645.0f, 26.0f },
					{ 55.0f,  -660.0f, 26.0f },
					{ 110.0f, -725.0f, 26.0f },
					{ 110.0f, -805.0f, 26.0f },
					{ 38.75f, -790.0f, 26.0f },
					{ -15.0f, -720.0f, 26.0f }
				}};
				o.getaway = { 110.0f, -805.0f, 26.0f };
				break;
			case ArenaMapId::FortStaunton:
				o.curated = true;
				o.stashZones = {{
					{ 183.5f, -17.5f,  16.2f },
					{ 130.0f, -165.0f, 16.2f },
					{ 235.0f, -110.0f, 16.2f }
				}};
				o.cash = {{
					{ 183.5f, -120.0f, 16.2f },
					{ 145.0f, -65.0f,  16.2f },
					{ 220.0f, -165.0f, 16.2f },
					{ 165.0f, -185.0f, 16.2f }
				}};
				o.ctfBases = {{
					{ 115.0f, -45.0f,  16.2f },
					{ 265.0f, -195.0f, 16.2f }
				}};
				o.ratStart = { 183.5f, -120.0f, 16.2f };
				o.domZones = {{
					{ 150.0f, -45.0f,  16.2f },
					{ 183.5f, -120.0f, 16.2f },
					{ 235.0f, -165.0f, 16.2f }
				}};
				o.raceLoop = {{
					{ 115.0f, -45.0f,  16.2f },
					{ 183.5f, -17.5f,  16.2f },
					{ 235.0f, -110.0f, 16.2f },
					{ 265.0f, -195.0f, 16.2f },
					{ 165.0f, -185.0f, 16.2f },
					{ 130.0f, -120.0f, 16.2f }
				}};
				o.getaway = { 265.0f, -195.0f, 16.2f };
				break;
			case ArenaMapId::Torrington:
				o.curated = true;
				o.stashZones = {{
					{ 340.5f, -1123.5f, 25.9f },
					{ 255.0f, -1145.0f, 26.0f },
					{ 310.0f, -1045.0f, 26.0f }
				}};
				o.cash = {{
					{ 285.0f, -1085.0f, 26.0f },
					{ 325.0f, -1165.0f, 25.9f },
					{ 270.0f, -1040.0f, 26.0f },
					{ 355.0f, -1095.0f, 25.9f }
				}};
				o.ctfBases = {{
					{ 245.0f, -1025.0f, 26.0f },
					{ 365.0f, -1215.0f, 25.9f }
				}};
				o.ratStart = { 310.0f, -1123.5f, 25.9f };
				o.domZones = {{
					{ 275.0f, -1045.0f, 26.0f },
					{ 310.0f, -1123.5f, 25.9f },
					{ 345.0f, -1195.0f, 25.9f }
				}};
				o.raceLoop = {{
					{ 245.0f, -1025.0f, 26.0f },
					{ 310.0f, -1045.0f, 26.0f },
					{ 355.0f, -1123.5f, 25.9f },
					{ 365.0f, -1215.0f, 25.9f },
					{ 295.0f, -1195.0f, 25.9f },
					{ 255.0f, -1115.0f, 26.0f }
				}};
				o.getaway = { 365.0f, -1215.0f, 25.9f };
				break;
			case ArenaMapId::Shoreside:
				o.curated = true;
				o.stashZones = {{
					{ -1255.0f, -610.0f, 11.2f },
					{ -1075.0f, -60.0f,  59.0f },
					{ -720.0f,  180.0f,  59.0f }
				}};
				o.cash = {{
					{ -1075.0f, -60.0f,  59.0f },
					{ -1042.0f, -195.0f, 39.0f },
					{ -720.0f,  180.0f,  59.0f },
					{ -680.0f,  -180.0f, 19.0f }
				}};
				o.ctfBases = {{
					{ -720.0f,  180.0f,  59.0f },
					{ -1255.0f, -135.5f, 58.8f }
				}};
				o.ratStart = { -1042.0f, -195.0f, 39.0f };
				o.domZones = {{
					{ -1075.0f, -60.0f,  59.0f },
					{ -1042.0f, -195.0f, 39.0f },
					{ -680.0f,  -180.0f, 19.0f }
				}};
				o.raceLoop = {{
					{ -1075.0f, -60.0f,  59.0f },
					{ -1075.0f, 165.0f,  68.0f },
					{ -720.0f,  180.0f,  59.0f },
					{ -680.0f,  -180.0f, 19.0f },
					{ -1042.0f, -195.0f, 39.0f },
					{ -1255.0f, -610.0f, 11.2f }
				}};
				o.getaway = { -1255.0f, -610.0f, 11.2f };
				break;
			case ArenaMapId::IndustrialPark:
				o.curated = true;
				o.stashZones = {{
					{ -1075.0f, -22.0f, 59.0f },
					{ -1145.0f, -95.0f, 59.0f },
					{ -1015.0f, -20.0f, 59.0f }
				}};
				o.cash = {{
					{ -1075.0f, -60.0f, 59.0f },
					{ -1042.0f, -60.0f, 59.0f },
					{ -1108.0f, -60.0f, 59.0f },
					{ -1075.0f, -95.0f, 59.0f }
				}};
				o.ctfBases = {{
					{ -985.0f,  10.0f,   59.0f },
					{ -1175.0f, -125.0f, 59.0f }
				}};
				o.ratStart = { -1075.0f, -60.0f, 59.0f };
				o.domZones = {{
					{ -1015.0f, -20.0f, 59.0f },
					{ -1075.0f, -60.0f, 59.0f },
					{ -1145.0f, -95.0f, 59.0f }
				}};
				o.raceLoop = {{
					{ -985.0f,  10.0f,   59.0f },
					{ -1075.0f, -22.0f,  59.0f },
					{ -1145.0f, -60.0f,  59.0f },
					{ -1175.0f, -125.0f, 59.0f },
					{ -1075.0f, -105.0f, 59.0f },
					{ -1015.0f, -60.0f,  59.0f }
				}};
				o.getaway = { -1175.0f, -125.0f, 59.0f };
				break;
			case ArenaMapId::FrancisAirport:
				o.curated = true;
				o.stashZones = {{
					{ -1255.0f, -610.0f, 11.2f },
					{ -1185.0f, -530.0f, 11.2f },
					{ -1325.0f, -700.0f, 11.2f }
				}};
				o.cash = {{
					{ -1210.0f, -565.0f, 11.2f },
					{ -1315.0f, -650.0f, 11.2f },
					{ -1275.0f, -715.0f, 11.2f },
					{ -1235.0f, -645.0f, 11.2f }
				}};
				o.ctfBases = {{
					{ -1175.0f, -515.0f, 11.2f },
					{ -1340.0f, -725.0f, 11.2f }
				}};
				o.ratStart = { -1255.0f, -610.0f, 11.2f };
				o.domZones = {{
					{ -1210.0f, -565.0f, 11.2f },
					{ -1255.0f, -610.0f, 11.2f },
					{ -1315.0f, -685.0f, 11.2f }
				}};
				o.raceLoop = {{
					{ -1175.0f, -515.0f, 11.2f },
					{ -1255.0f, -565.0f, 11.2f },
					{ -1315.0f, -650.0f, 11.2f },
					{ -1340.0f, -725.0f, 11.2f },
					{ -1255.0f, -715.0f, 11.2f },
					{ -1210.0f, -610.0f, 11.2f }
				}};
				o.getaway = { -1340.0f, -725.0f, 11.2f };
				break;
			case ArenaMapId::CochraneDam:
				o.curated = true;
				o.stashZones = {{
					{ -720.0f, 180.0f, 59.0f },
					{ -805.0f, 125.0f, 59.0f },
					{ -645.0f, 210.0f, 59.0f }
				}};
				o.cash = {{
					{ -780.0f, 145.0f, 59.0f },
					{ -665.0f, 155.0f, 59.0f },
					{ -720.0f, 235.0f, 59.0f },
					{ -750.0f, 200.0f, 59.0f }
				}};
				o.ctfBases = {{
					{ -625.0f, 235.0f, 59.0f },
					{ -825.0f, 115.0f, 59.0f }
				}};
				o.ratStart = { -720.0f, 180.0f, 59.0f };
				o.domZones = {{
					{ -660.0f, 205.0f, 59.0f },
					{ -720.0f, 180.0f, 59.0f },
					{ -790.0f, 140.0f, 59.0f }
				}};
				o.raceLoop = {{
					{ -625.0f, 235.0f, 59.0f },
					{ -720.0f, 235.0f, 59.0f },
					{ -780.0f, 180.0f, 59.0f },
					{ -825.0f, 115.0f, 59.0f },
					{ -720.0f, 130.0f, 59.0f },
					{ -665.0f, 155.0f, 59.0f }
				}};
				o.getaway = { -825.0f, 115.0f, 59.0f };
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
			state_.ratPos = curated.curated ? curated.ratStart : Vec3{ b.centerX, b.centerY, b.streetZ };
			state_.primaryObjectivePos = state_.ratPos;
			break;
		}
		case GameModeId::FenTy7_Domination: {
			const float domR = b.openWorld ? 110.0f : std::min(b.radiusMeters * 0.45f, 110.0f);
			for(int z = 0; z < 3; ++z){
				if(curated.curated){
					state_.domZonePos[z] = curated.domZones[z];
				}else{
					const float ang = (static_cast<float>(z) / 3.0f) * kTwoPi;
					state_.domZonePos[z] = {
						b.centerX + std::cos(ang) * domR,
						b.centerY + std::sin(ang) * domR,
						b.streetZ
					};
				}
				state_.domOwnerTeam[z] = 0xFFu;
				state_.domProgress[z] = 0;
			}
			state_.primaryObjectivePos = state_.domZonePos[0];
			break;
		}
		case GameModeId::GtaRace: {
			state_.checkpointCount = 6;
			state_.targetLaps = 2;
			const float raceR = b.openWorld ? 180.0f : std::min(b.radiusMeters * 0.72f, 180.0f);
			for(uint8_t i = 0; i < state_.checkpointCount; ++i){
				if(curated.curated){
					state_.checkpoints[i] = curated.raceLoop[i];
				}else{
					const float ang = (static_cast<float>(i) / static_cast<float>(state_.checkpointCount)) * kTwoPi;
					state_.checkpoints[i] = {
						b.centerX + std::cos(ang) * raceR,
						b.centerY + std::sin(ang) * raceR,
						b.streetZ
					};
				}
			}
			state_.primaryObjectivePos = state_.checkpoints[0];
			break;
		}
		case GameModeId::CopsAndCrooks: {
			state_.bossPlayerId = kInvalidPlayerId;
			const float getR = b.openWorld ? 160.0f : std::min(b.radiusMeters * 0.70f, 160.0f);
			state_.getawayPos = curated.curated
				? curated.getaway
				: Vec3{ b.centerX + getR, b.centerY, b.streetZ };
			state_.primaryObjectivePos = state_.getawayPos;
			break;
		}
		default:
			break;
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
				Reset(state_.mode, state_.arena, static_cast<uint16_t>(state_.roundNumber + 1u));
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
				// Drop the FULL carried loot into an inactive slot (or slot 0) so cash is never destroyed.
				int dropSlot = 0;
				for(int i = 0; i < 4; ++i){
					if((state_.activeCashMask & (1u << i)) == 0){ dropSlot = i; break; }
				}
				state_.cashPositions[dropSlot] = { deathPos.x + 1.5f, deathPos.y, deathPos.z };
				state_.cashValues[dropSlot] = droppedVal;
				state_.activeCashMask |= static_cast<uint8_t>(1u << dropSlot);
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
			if(state_.bossPlayerId == victimId && victimId != kInvalidPlayerId){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = 1u; // Cops win
				roundEndedAtMs_ = nowMs;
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

private:
	static float Dist2DSq(const Vec3 &a, const Vec3 &b)
	{
		const float dx = a.x - b.x;
		const float dy = a.y - b.y;
		return dx * dx + dy * dy;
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
				if(Dist2DSq(p.position, state_.cashPositions[i]) <= 2.4f * 2.4f){
					const uint16_t bagVal = state_.cashValues[i] > 0 ? state_.cashValues[i] : kBriefcaseValue;
					state_.activeCashMask &= static_cast<uint8_t>(~(1u << i));
					state_.cashValues[i] = kBriefcaseValue;
					state_.playerCarriedCash[p.playerId] = static_cast<uint16_t>(
						std::min<uint32_t>(60000u, state_.playerCarriedCash[p.playerId] + bagVal));
					changed = true;
				}
			}
			if(state_.playerCarriedCash[p.playerId] > 0 &&
			   Dist2DSq(p.position, state_.stashZonePos) <= 4.2f * 4.2f){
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

			// Update carried flag position & check capture at home base.
			if(state_.flagStatus[enemyTeam] == CtfFlagStatus::Carried &&
			   state_.carrierPlayerId[enemyTeam] == p.playerId){
				state_.flagPos[enemyTeam] = p.position;
				if(state_.flagStatus[myTeam] == CtfFlagStatus::AtBase &&
				   Dist2DSq(p.position, state_.basePos[myTeam]) <= 3.5f * 3.5f){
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

			// Grab enemy flag if AtBase or Dropped.
			if(state_.flagStatus[enemyTeam] != CtfFlagStatus::Carried &&
			   Dist2DSq(p.position, state_.flagPos[enemyTeam]) <= 2.5f * 2.5f){
				state_.flagStatus[enemyTeam] = CtfFlagStatus::Carried;
				state_.carrierPlayerId[enemyTeam] = p.playerId;
				state_.flagPos[enemyTeam] = p.position;
				changed = true;
			}

			// Defender touch-returns own Dropped flag.
			if(state_.flagStatus[myTeam] == CtfFlagStatus::Dropped &&
			   Dist2DSq(p.position, state_.flagPos[myTeam]) <= 2.5f * 2.5f){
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
				if(Dist2DSq(p.position, state_.ratPos) <= 2.5f * 2.5f){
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
		if(!carrier){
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
		const int stepDelta = std::max(1, static_cast<int>((dtMs * 25u) / 1000u)); // 4 s = 100 units

		for(int z = 0; z < 3; ++z){
			int teamCount[2] = { 0, 0 };
			for(const auto &p : players){
				if(!p.alive) continue;
				if(Dist2DSq(p.position, state_.domZonePos[z]) <= 6.5f * 6.5f){
					teamCount[p.teamId % 2u] += 1;
				}
			}
			if(teamCount[0] > 0 && teamCount[1] == 0){
				const int next = std::max(-100, static_cast<int>(state_.domProgress[z]) - stepDelta);
				if(next != state_.domProgress[z]){
					state_.domProgress[z] = static_cast<int8_t>(next);
					changed = true;
				}
				if(state_.domProgress[z] <= -100 && state_.domOwnerTeam[z] != 0u){
					state_.domOwnerTeam[z] = 0u;
					// Award +50 capture bonus to every teammate standing inside the zone!
					for(const auto &p : players){
						if(p.alive && (p.teamId % 2u) == 0u &&
						   Dist2DSq(p.position, state_.domZonePos[z]) <= 6.5f * 6.5f){
							awardsOut.push_back({ p.playerId, 0u, 50u });
						}
					}
					changed = true;
				}
			}else if(teamCount[1] > 0 && teamCount[0] == 0){
				const int next = std::min(100, static_cast<int>(state_.domProgress[z]) + stepDelta);
				if(next != state_.domProgress[z]){
					state_.domProgress[z] = static_cast<int8_t>(next);
					changed = true;
				}
				if(state_.domProgress[z] >= 100 && state_.domOwnerTeam[z] != 1u){
					state_.domOwnerTeam[z] = 1u;
					for(const auto &p : players){
						if(p.alive && (p.teamId % 2u) == 1u &&
						   Dist2DSq(p.position, state_.domZonePos[z]) <= 6.5f * 6.5f){
							awardsOut.push_back({ p.playerId, 1u, 50u });
						}
					}
					changed = true;
				}
			}
		}

		if(lastScoreTickMs_ == 0)
			lastScoreTickMs_ = nowMs;
		if(nowMs >= lastScoreTickMs_ + 1000u){
			lastScoreTickMs_ = nowMs;
			uint16_t teamGain[2] = { 0, 0 };
			for(int z = 0; z < 3; ++z){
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

		for(const auto &p : players){
			if(!p.alive || p.playerId == kInvalidPlayerId) continue;
			RacePlayerProgress *prog = nullptr;
			for(auto &rp : state_.raceProgress){
				if(rp.playerId == p.playerId){ prog = &rp; break; }
			}
			if(!prog){
				state_.raceProgress.push_back({ p.playerId, 0, 0 });
				prog = &state_.raceProgress.back();
				changed = true;
			}
			const uint8_t cp = prog->nextCheckpoint % state_.checkpointCount;
			if(Dist2DSq(p.position, state_.checkpoints[cp]) <= 9.0f * 9.0f){
				prog->nextCheckpoint = static_cast<uint8_t>((cp + 1u) % state_.checkpointCount);
				uint32_t pts = 50u;
				if(prog->nextCheckpoint == 0){
					prog->lap += 1;
					pts += 200u;
				}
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

	bool StepCopsAndCrooks(uint32_t nowMs,
	                       const std::vector<ObjectivePlayerInput> &players,
	                       std::vector<ObjectiveScoreAward> &awardsOut)
	{
		bool changed = false;
		bool hasCrook = false, hasCop = false;
		for(const auto &p : players){
			if((p.teamId % 2u) == 0u) hasCrook = true;
			else hasCop = true;
		}
		const bool bothNow = (hasCrook && hasCop);
		if(bothNow != state_.bothTeamsPresent){
			state_.bothTeamsPresent = bothNow;
			changed = true;
		}

		// Assign lowest-ID alive Team 0 (Crook) player as The Boss if none assigned.
		bool bossPresent = false;
		const ObjectivePlayerInput *bossInput = nullptr;
		for(const auto &p : players){
			if(p.playerId == state_.bossPlayerId && (p.teamId % 2u) == 0u){
				bossPresent = true;
				bossInput = &p;
				break;
			}
		}
		if(!bossPresent){
			uint8_t bestId = kInvalidPlayerId;
			for(const auto &p : players){
				if(p.alive && (p.teamId % 2u) == 0u && p.playerId < bestId){
					bestId = p.playerId;
					bossInput = &p;
				}
			}
			if(bestId != state_.bossPlayerId){
				state_.bossPlayerId = bestId;
				changed = true;
			}
		}

		if(bossInput && bossInput->alive){
			if(Dist2DSq(state_.bossPos, bossInput->position) > 2.0f * 2.0f){
				state_.bossPos = bossInput->position;
				changed = true;
			}
			// Require at least 1 Cop & 1 Crook before Boss can complete the escape.
			if(state_.bothTeamsPresent &&
			   Dist2DSq(bossInput->position, state_.getawayPos) <= 5.5f * 5.5f){
				state_.roundEnded = true;
				state_.winnerIdOrTeam = 0u; // Crooks escaped!
				roundEndedAtMs_ = nowMs;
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
	uint32_t myScore = 0u;
	for(const auto &rp : s.raceProgress){
		if(rp.playerId == playerId){
			myScore = static_cast<uint32_t>(rp.lap) * 32u + rp.nextCheckpoint;
			break;
		}
	}
	uint8_t rank = 1u;
	for(const auto &rp : s.raceProgress){
		if(rp.playerId == playerId) continue;
		const uint32_t other = static_cast<uint32_t>(rp.lap) * 32u + rp.nextCheckpoint;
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
		for(int z = 0; z < 3; ++z){
			if(s.domOwnerTeam[z] != static_cast<uint8_t>(localTeamId % 2u))
				return s.domZonePos[z];
		}
		return s.domZonePos[0];
	case GameModeId::GtaRace:
		for(const auto &rp : s.raceProgress){
			if(rp.playerId == localPlayerId && s.checkpointCount > 0)
				return s.checkpoints[rp.nextCheckpoint % s.checkpointCount];
		}
		return s.checkpoints[0];
	case GameModeId::CopsAndCrooks:
		// Asymmetric intelligence: Crooks see the secret Getaway; Cops track The Boss live!
		if((localTeamId % 2u) == 1u && s.bossPlayerId != kInvalidPlayerId)
			return s.bossPos;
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
	case GameModeId::FenTy5_CaptureTheFlag:
		std::snprintf(buf, sizeof(buf), "CTF RED %u - %u BLU (FIRST TO %u)",
		              static_cast<unsigned>(s.teamCaptures[0]),
		              static_cast<unsigned>(s.teamCaptures[1]),
		              static_cast<unsigned>(s.captureLimit));
		return buf;
	case GameModeId::FenTy6_RatRace:
		if(s.ratCarrierPlayerId == kInvalidPlayerId)
			return "RAT UNCLAIMED - GRAB GOLDEN BEACON";
		std::snprintf(buf, sizeof(buf), "RAT HELD BY P%u (%us/%us)",
		              static_cast<unsigned>(s.ratCarrierPlayerId),
		              static_cast<unsigned>(s.ratCarrierPlayerId < 32u ? s.ratHoldScores[s.ratCarrierPlayerId] : 0u),
		              static_cast<unsigned>(s.ratTargetScore));
		return buf;
	case GameModeId::FenTy7_Domination:
		std::snprintf(buf, sizeof(buf), "DOM RED %u - %u BLU /%u (%c/%c/%c)",
		              static_cast<unsigned>(s.domTeamScore[0]),
		              static_cast<unsigned>(s.domTeamScore[1]),
		              static_cast<unsigned>(s.domTargetScore),
		              s.domOwnerTeam[0] == 0 ? 'R' : (s.domOwnerTeam[0] == 1 ? 'B' : '-'),
		              s.domOwnerTeam[1] == 0 ? 'R' : (s.domOwnerTeam[1] == 1 ? 'B' : '-'),
		              s.domOwnerTeam[2] == 0 ? 'R' : (s.domOwnerTeam[2] == 1 ? 'B' : '-'));
		return buf;
	case GameModeId::GtaRace: {
		uint8_t lap = 0, cp = 0, total = 1;
		for(const auto &rp : s.raceProgress){
			if(rp.playerId == localPlayerId){ lap = rp.lap; cp = rp.nextCheckpoint; break; }
		}
		const uint8_t rank = ComputeRaceRank(s, localPlayerId, total);
		std::snprintf(buf, sizeof(buf), "POS %u/%u | LAP %u/%u | CP %u/%u",
		              static_cast<unsigned>(rank),
		              static_cast<unsigned>(total),
		              static_cast<unsigned>(std::min<uint8_t>(s.targetLaps, static_cast<uint8_t>(lap + 1u))),
		              static_cast<unsigned>(s.targetLaps),
		              static_cast<unsigned>(cp + 1u),
		              static_cast<unsigned>(s.checkpointCount));
		return buf;
	}
	case GameModeId::CopsAndCrooks:
		if(!s.bothTeamsPresent)
			return "WAITING FOR BOTH TEAMS (NEED 1+ CROOK & 1+ COP)";
		if(s.bossPlayerId == kInvalidPlayerId)
			return "WAITING FOR CROOKS BOSS";
		std::snprintf(buf, sizeof(buf), "%s | %s",
		              (localTeamId % 2u) == 0u ? "CROOKS: ESCORT BOSS TO GETAWAY" : "COPS: HUNT BOSS ON RADAR",
		              (localPlayerId == s.bossPlayerId) ? "YOU ARE THE BOSS" : "ACTIVE");
		return buf;
	default:
		return {};
	}
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_OBJECTIVE_MODES_H
