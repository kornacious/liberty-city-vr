#pragma once
#ifndef LIBERTYVR_NET_MATCH_RULES_H
#define LIBERTYVR_NET_MATCH_RULES_H

#include "NetCoordinator.h"
#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lcvr::net {

// ---------------------------------------------------------------------------
// 1. Bounded FEM_MA Arena Geometry & Soft-Warning / Hard-Clamp Enforcement
// ---------------------------------------------------------------------------
struct ArenaBoundaryResult {
	bool inside = true;
	bool warningActive = false; // >= 90% of arena radius
	float distanceToEdgeMeters = 0.0f;
	Vec3 clampedPos{};
};

inline ArenaBoundaryResult EvaluateArenaBoundary(ArenaMapId arena, const Vec3 &pos)
{
	const ArenaBounds b = GetArenaBounds(arena);
	ArenaBoundaryResult out{};
	out.clampedPos = pos;

	const float dx = pos.x - b.centerX;
	const float dy = pos.y - b.centerY;
	const float dist = std::sqrt(dx * dx + dy * dy);
	out.distanceToEdgeMeters = b.radiusMeters - dist;

	if(b.openWorld){
		out.inside = true;
		out.warningActive = false;
		return out;
	}

	out.warningActive = dist >= (b.radiusMeters * 0.90f);
	if(dist > b.radiusMeters && dist > 1e-4f){
		const float scale = b.radiusMeters / dist;
		out.clampedPos.x = b.centerX + dx * scale;
		out.clampedPos.y = b.centerY + dy * scale;
		out.inside = false;
	}
	if(out.clampedPos.z < b.minZ){
		out.clampedPos.z = b.minZ;
		out.inside = false;
	}else if(out.clampedPos.z > b.maxZ){
		out.clampedPos.z = b.maxZ;
		out.inside = false;
	}
	return out;
}

// ---------------------------------------------------------------------------
// 2. FEN_TY1 / FEN_TY3 Stealth Deathmatch Radar Blip Visibility Rules
// ---------------------------------------------------------------------------
struct RadarTargetState {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	Vec3 position{};
	bool alive = true;
	bool sprinting = false;
	uint32_t lastLoudFireMs = 0;
	bool hasFiredLoud = false;
};

inline bool IsPlayerBlipVisible(GameModeId mode,
                                uint8_t viewerTeamId,
                                const Vec3 &viewerPos,
                                const RadarTargetState &target,
                                uint32_t nowMs)
{
	if(!target.alive)
		return false;

	// Allies are always visible on radar/map in team modes.
	if(IsTeamGameMode(mode) && target.teamId == viewerTeamId)
		return true;

	// Standard modes (Free Roam, FEN_TY0 Deathmatch, FEN_TY2 TDM, etc.) show all players.
	if(!IsStealthRadarMode(mode))
		return true;

	// FEN_TY1 Deathmatch Stealth & FEN_TY3 Team Deathmatch Stealth:
	// Enemy blips stay concealed unless firing an unsuppressed weapon recently,
	// sprinting within earshot, or physically very close.
	constexpr uint32_t kFireRevealDurationMs = 2500u;
	constexpr float kSprintRevealRangeM = 35.0f;
	constexpr float kCloseProximityRevealM = 10.0f;

	if(target.hasFiredLoud && nowMs >= target.lastLoudFireMs &&
	   (nowMs - target.lastLoudFireMs) <= kFireRevealDurationMs){
		return true;
	}

	const float dx = target.position.x - viewerPos.x;
	const float dy = target.position.y - viewerPos.y;
	const float dz = target.position.z - viewerPos.z;
	const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

	if(dist <= kCloseProximityRevealM)
		return true;
	if(target.sprinting && dist <= kSprintRevealRangeM)
		return true;
	return false;
}

// ---------------------------------------------------------------------------
// 3. Deterministic Weapon / Health / Armour Pickups for All 8 FEM_MA Arenas
// ---------------------------------------------------------------------------
enum class ArenaPickupKind : uint8_t {
	Health = 0,
	Armour = 1,
	WeaponPistol = 2,
	WeaponUzi = 3,
	WeaponShotgun = 4,
	WeaponAk47 = 5,
	WeaponM16 = 6,
	WeaponSniper = 7,
	WeaponBat = 8
};

struct ArenaPickupSlot {
	uint8_t pickupId = 0;
	ArenaPickupKind kind = ArenaPickupKind::Health;
	Vec3 position{};
	bool available = true;
	uint32_t respawnAtMs = 0;
};

class ArenaPickupManager {
public:
	static constexpr uint32_t kDefaultRespawnMs = 15000u;
	static constexpr float kGrabRadiusMeters = 1.65f;

	void LoadArena(ArenaMapId arena)
	{
		slots_.clear();
		const ArenaBounds b = GetArenaBounds(arena);
		const float r = b.openWorld ? 95.0f : std::min(b.radiusMeters * 0.55f, 95.0f);

		// 8 curated weapon/health/armour points arranged around the arena center.
		const ArenaPickupKind kinds[8] = {
			ArenaPickupKind::Health,
			ArenaPickupKind::Armour,
			ArenaPickupKind::WeaponUzi,
			ArenaPickupKind::WeaponShotgun,
			ArenaPickupKind::WeaponAk47,
			ArenaPickupKind::WeaponM16,
			ArenaPickupKind::WeaponSniper,
			ArenaPickupKind::WeaponBat
		};
		for(uint8_t i = 0; i < 8; ++i){
			const float ang = (static_cast<float>(i) / 8.0f) * kTwoPi;
			const float ringScale = (i % 2 == 0) ? 0.55f : 1.0f;
			ArenaPickupSlot s{};
			s.pickupId = i;
			s.kind = kinds[i];
			s.position = {
				b.centerX + std::cos(ang) * (r * ringScale),
				b.centerY + std::sin(ang) * (r * ringScale),
				b.streetZ
			};
			s.available = true;
			s.respawnAtMs = 0;
			slots_.push_back(s);
		}
	}

	const std::vector<ArenaPickupSlot> &Slots() const { return slots_; }

	bool TryClaimPickup(uint8_t pickupId, const Vec3 &playerPos, uint32_t nowMs,
	                    ArenaPickupKind *claimedKindOut = nullptr)
	{
		for(auto &s : slots_){
			if(s.pickupId != pickupId) continue;
			if(!s.available) return false;
			const float dx = playerPos.x - s.position.x;
			const float dy = playerPos.y - s.position.y;
			const float dz = playerPos.z - s.position.z;
			if(dx * dx + dy * dy > kGrabRadiusMeters * kGrabRadiusMeters || std::fabs(dz) > 4.5f)
				return false;
			s.available = false;
			s.respawnAtMs = nowMs + kDefaultRespawnMs;
			if(claimedKindOut != nullptr)
				*claimedKindOut = s.kind;
			return true;
		}
		return false;
	}

	size_t UpdateRespawns(uint32_t nowMs)
	{
		size_t respawned = 0;
		for(auto &s : slots_){
			if(!s.available && nowMs >= s.respawnAtMs){
				s.available = true;
				s.respawnAtMs = 0;
				++respawned;
			}
		}
		return respawned;
	}

private:
	std::vector<ArenaPickupSlot> slots_;
};

// ---------------------------------------------------------------------------
// 4. Deathmatch / TDM Round End Evaluation
// ---------------------------------------------------------------------------
struct MatchEndVerdict {
	bool ended = false;
	bool timeExpired = false;
	uint8_t winnerIdOrTeam = kInvalidPlayerId;
	uint32_t winningScore = 0;
};

inline MatchEndVerdict EvaluateMatchEnd(GameModeId mode,
                                        const std::vector<PlayerScoreEntry> &board,
                                        uint32_t elapsedSec,
                                        uint16_t killLimit = 20,
                                        uint32_t timeLimitSec = 600)
{
	MatchEndVerdict out{};
	if(!IsPvpCombatMode(mode) || board.empty())
		return out;

	if(IsTeamGameMode(mode)){
		uint32_t teamKills[2] = { 0, 0 };
		uint32_t teamScore[2] = { 0, 0 };
		for(const auto &r : board){
			const uint8_t t = static_cast<uint8_t>(r.teamId % 2u);
			teamKills[t] += r.kills;
			teamScore[t] += r.score;
		}
		const uint8_t leadTeam = (teamKills[1] > teamKills[0] ||
		                          (teamKills[1] == teamKills[0] && teamScore[1] > teamScore[0]))
			? 1u : 0u;
		if(killLimit > 0 && teamKills[leadTeam] >= killLimit){
			out.ended = true;
			out.winnerIdOrTeam = leadTeam;
			out.winningScore = teamScore[leadTeam];
			return out;
		}
		if(timeLimitSec > 0 && elapsedSec >= timeLimitSec){
			out.ended = true;
			out.timeExpired = true;
			out.winnerIdOrTeam = leadTeam;
			out.winningScore = teamScore[leadTeam];
		}
		return out;
	}

	const PlayerScoreEntry *best = &board[0];
	for(const auto &r : board){
		if(r.kills > best->kills || (r.kills == best->kills && r.score > best->score))
			best = &r;
	}
	if(killLimit > 0 && best->kills >= killLimit){
		out.ended = true;
		out.winnerIdOrTeam = best->playerId;
		out.winningScore = best->score;
		return out;
	}
	if(timeLimitSec > 0 && elapsedSec >= timeLimitSec){
		out.ended = true;
		out.timeExpired = true;
		out.winnerIdOrTeam = best->playerId;
		out.winningScore = best->score;
	}
	return out;
}

inline const char *GameModeDisplayName(GameModeId mode)
{
	switch(mode){
	case GameModeId::FreeRoamNoTraffic:          return "FREE ROAM (NO TRAFFIC)";
	case GameModeId::FreeRoamCoop:               return "CO-OP SANDBOX";
	case GameModeId::FenTy0_Deathmatch:          return "DEATHMATCH";
	case GameModeId::FenTy1_DeathmatchStealth:   return "DEATHMATCH STEALTH";
	case GameModeId::FenTy2_TeamDeathmatch:      return "TEAM DEATHMATCH";
	case GameModeId::FenTy3_TeamDeathmatchStealth: return "TEAM DM STEALTH";
	case GameModeId::FenTy4_StashTheCash:        return "STASH THE CASH";
	case GameModeId::FenTy5_CaptureTheFlag:      return "CAPTURE THE FLAG";
	case GameModeId::FenTy6_RatRace:             return "RAT RACE";
	case GameModeId::FenTy7_Domination:          return "DOMINATION";
	case GameModeId::WaveSurvival:               return "WAVE SURVIVAL";
	case GameModeId::GtaRace:                    return "GTA RACE";
	case GameModeId::CopsAndCrooks:              return "COPS N CROOKS";
	}
	return "FREE ROAM";
}

inline const char *ArenaDisplayName(ArenaMapId arena)
{
	switch(arena){
	case ArenaMapId::LibertyCity:    return "LIBERTY CITY";
	case ArenaMapId::RedLight:       return "RED LIGHT";
	case ArenaMapId::Chinatown:      return "CHINATOWN";
	case ArenaMapId::TheTower:       return "THE TOWER";
	case ArenaMapId::TheSewer:       return "THE SEWER";
	case ArenaMapId::IndustrialPark: return "INDUSTRIAL PARK";
	case ArenaMapId::TheDocks:       return "THE DOCKS";
	case ArenaMapId::Staunton:       return "STAUNTON";
	case ArenaMapId::Portland:       return "PORTLAND";
	case ArenaMapId::Shoreside:      return "SHORESIDE VALE";
	}
	return "LIBERTY CITY";
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_MATCH_RULES_H
