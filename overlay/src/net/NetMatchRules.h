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

	if(b.openWorld){
		out.inside = true;
		out.warningActive = false;
		out.distanceToEdgeMeters = b.radiusMeters;
		return out;
	}

	if(b.useBox){
		out.distanceToEdgeMeters = b.SignedDistanceToEdgeXY(pos.x, pos.y);
		out.warningActive = out.distanceToEdgeMeters <= 45.0f;
		if(pos.x < b.minX){ out.clampedPos.x = b.minX; out.inside = false; }
		else if(pos.x > b.maxX){ out.clampedPos.x = b.maxX; out.inside = false; }
		if(pos.y < b.minY){ out.clampedPos.y = b.minY; out.inside = false; }
		else if(pos.y > b.maxY){ out.clampedPos.y = b.maxY; out.inside = false; }
	}else{
		const float dx = pos.x - b.centerX;
		const float dy = pos.y - b.centerY;
		const float dist = std::sqrt(dx * dx + dy * dy);
		out.distanceToEdgeMeters = b.radiusMeters - dist;
		out.warningActive = dist >= (b.radiusMeters * 0.90f);
		if(dist > b.radiusMeters && dist > 1e-4f){
			const float scale = b.radiusMeters / dist;
			out.clampedPos.x = b.centerX + dx * scale;
			out.clampedPos.y = b.centerY + dy * scale;
			out.inside = false;
		}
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

// Stealth ruleset also conceals overhead 3D enemy nameplates beyond close-quarters range
// unless the enemy recently fired an unsuppressed weapon.
inline bool IsEnemyNameplateVisible(GameModeId mode,
                                    uint8_t viewerTeamId,
                                    const Vec3 &viewerPos,
                                    const RadarTargetState &target,
                                    uint32_t nowMs)
{
	if(!target.alive)
		return false;
	if(!IsStealthRadarMode(mode))
		return true;
	if(IsTeamGameMode(mode) && target.teamId == viewerTeamId)
		return true;
	if(target.hasFiredLoud && nowMs >= target.lastLoudFireMs &&
	   (nowMs - target.lastLoudFireMs) <= 2500u)
		return true;
	const float dx = target.position.x - viewerPos.x;
	const float dy = target.position.y - viewerPos.y;
	const float dz = target.position.z - viewerPos.z;
	return (dx * dx + dy * dy + dz * dz) <= (10.0f * 10.0f);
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

inline const char *ArenaPickupLabel(ArenaPickupKind kind)
{
	switch(kind){
	case ArenaPickupKind::Health:        return "HEALTH";
	case ArenaPickupKind::Armour:        return "ARMOUR";
	case ArenaPickupKind::WeaponPistol:  return "COLT 45";
	case ArenaPickupKind::WeaponUzi:     return "UZI";
	case ArenaPickupKind::WeaponShotgun: return "SHOTGUN";
	case ArenaPickupKind::WeaponAk47:    return "AK-47";
	case ArenaPickupKind::WeaponM16:     return "M16";
	case ArenaPickupKind::WeaponSniper:  return "SNIPER";
	case ArenaPickupKind::WeaponBat:     return "BAT";
	}
	return "PICKUP";
}

class ArenaPickupManager {
public:
	static constexpr uint32_t kDefaultRespawnMs = 15000u;
	static constexpr float kGrabRadiusMeters = 1.65f;

	void LoadArena(ArenaMapId arena, bool stealthMode = false)
	{
		slots_.clear();
		const ArenaBounds b = GetArenaBounds(arena);

		// Curated open-street pickup coordinates so pickups never clip inside hollow buildings.
		const ArenaPickupKind kinds[8] = {
			ArenaPickupKind::Health,
			ArenaPickupKind::Armour,
			ArenaPickupKind::WeaponUzi,
			ArenaPickupKind::WeaponShotgun,
			stealthMode ? ArenaPickupKind::WeaponBat : ArenaPickupKind::WeaponAk47,
			stealthMode ? ArenaPickupKind::Health : ArenaPickupKind::WeaponM16,
			ArenaPickupKind::WeaponSniper,
			stealthMode ? ArenaPickupKind::Armour : ArenaPickupKind::WeaponBat
		};

		auto curatedPoints = [&](ArenaMapId a, std::vector<Vec3> &pts) {
			switch(a){
			case ArenaMapId::LibertyCity:
			case ArenaMapId::Portland:
				pts = {
					{ 892.75f,  -425.75f, 14.8f },
					{ 912.0f,   -395.0f,  14.8f },
					{ 995.0f,   -690.0f,  14.9f },
					{ 1045.0f,  -210.0f,  14.8f },
					{ 1145.0f,  -555.0f,  15.0f },
					{ 1219.75f, -319.7f,  27.4f },
					{ 1210.0f,  -822.0f,  15.0f },
					{ 1142.8f,  -675.2f,  14.9f }
				};
				break;
			case ArenaMapId::Chinatown:
				pts = {
					{ 995.0f,  -690.0f, 14.9f },
					{ 965.0f,  -685.0f, 14.9f },
					{ 1025.0f, -690.0f, 14.9f },
					{ 995.0f,  -722.0f, 14.9f },
					{ 940.0f,  -670.0f, 14.9f },
					{ 1055.0f, -715.0f, 14.9f },
					{ 995.0f,  -650.0f, 14.9f },
					{ 1035.0f, -660.0f, 14.9f }
				};
				break;
			case ArenaMapId::TheDocks:
				pts = {
					{ 1210.0f, -822.0f, 15.0f },
					{ 1224.5f, -840.2f, 15.0f },
					{ 1191.6f, -870.0f, 15.0f },
					{ 1188.0f, -842.0f, 15.0f },
					{ 1255.0f, -895.0f, 15.0f },
					{ 1165.0f, -815.0f, 15.0f },
					{ 1235.0f, -875.0f, 15.0f },
					{ 1175.0f, -860.0f, 15.0f }
				};
				break;
			case ArenaMapId::Staunton:
				pts = {
					{ 38.75f,  -725.375f, 22.8f },
					{ 96.8f,   -1001.0f,  26.0f },
					{ 310.0f,  -1045.0f,  26.0f },
					{ 340.5f,  -1123.5f,  25.9f },
					{ 87.25f,  -1548.5f,  28.3f },
					{ 195.0f,  -545.0f,   26.0f },
					{ 183.5f,  -120.0f,   16.2f },
					{ 245.0f,  -1355.0f,  26.0f }
				};
				break;
			case ArenaMapId::TheTower:
				pts = {
					{ 87.25f,  -1548.5f, 28.3f },
					{ 87.25f,  -1515.0f, 28.3f },
					{ 62.0f,   -1548.5f, 28.3f },
					{ 112.0f,  -1548.5f, 28.3f },
					{ 45.0f,   -1510.0f, 28.3f },
					{ 130.0f,  -1565.0f, 28.3f },
					{ 95.0f,   -1585.0f, 28.3f },
					{ 70.0f,   -1495.0f, 28.3f }
				};
				break;
			case ArenaMapId::BellevillePark:
				pts = {
					{ 38.75f,  -725.375f, 22.8f },
					{ 70.0f,   -690.0f,   26.0f },
					{ 10.0f,   -765.0f,   22.8f },
					{ 96.8f,   -755.0f,   26.0f },
					{ 10.0f,   -685.0f,   22.8f },
					{ 80.0f,   -790.0f,   26.0f },
					{ -15.0f,  -720.0f,   26.0f },
					{ 55.0f,   -660.0f,   26.0f }
				};
				break;
			case ArenaMapId::FortStaunton:
				pts = {
					{ 183.5f,  -17.5f,  16.2f },
					{ 183.5f,  -120.0f, 16.2f },
					{ 130.0f,  -165.0f, 16.2f },
					{ 235.0f,  -110.0f, 16.2f },
					{ 145.0f,  -65.0f,  16.2f },
					{ 220.0f,  -165.0f, 16.2f },
					{ 165.0f,  -185.0f, 16.2f },
					{ 210.0f,  -60.0f,  16.2f }
				};
				break;
			case ArenaMapId::Torrington:
				pts = {
					{ 340.5f,  -1123.5f, 25.9f },
					{ 310.0f,  -1045.0f, 26.0f },
					{ 255.0f,  -1145.0f, 26.0f },
					{ 345.0f,  -1210.0f, 25.9f },
					{ 285.0f,  -1085.0f, 26.0f },
					{ 325.0f,  -1165.0f, 25.9f },
					{ 270.0f,  -1040.0f, 26.0f },
					{ 355.0f,  -1095.0f, 25.9f }
				};
				break;
			case ArenaMapId::Shoreside:
			case ArenaMapId::IndustrialPark:
				pts = {
					{ -1075.0f, -60.0f,  59.0f },
					{ -1042.0f, -60.0f,  59.0f },
					{ -1108.0f, -60.0f,  59.0f },
					{ -1075.0f, -22.0f,  59.0f },
					{ -1145.0f, -95.0f,  59.0f },
					{ -1015.0f, -20.0f,  59.0f },
					{ -1255.0f, -135.5f, 58.8f },
					{ -1042.0f, -195.0f, 39.0f }
				};
				break;
			case ArenaMapId::FrancisAirport:
				pts = {
					{ -1255.0f, -610.0f, 11.2f },
					{ -1210.0f, -565.0f, 11.2f },
					{ -1315.0f, -650.0f, 11.2f },
					{ -1275.0f, -715.0f, 11.2f },
					{ -1185.0f, -530.0f, 11.2f },
					{ -1325.0f, -700.0f, 11.2f },
					{ -1235.0f, -645.0f, 11.2f },
					{ -1290.0f, -595.0f, 11.2f }
				};
				break;
			case ArenaMapId::CochraneDam:
				pts = {
					{ -720.0f, 180.0f, 59.0f },
					{ -780.0f, 145.0f, 59.0f },
					{ -665.0f, 155.0f, 59.0f },
					{ -720.0f, 235.0f, 59.0f },
					{ -805.0f, 125.0f, 59.0f },
					{ -645.0f, 210.0f, 59.0f },
					{ -750.0f, 200.0f, 59.0f },
					{ -690.0f, 130.0f, 59.0f }
				};
				break;
			case ArenaMapId::RedLight:
				pts = {
					{ 892.75f, -425.75f, 14.8f },
					{ 912.0f,  -395.0f,  14.8f },
					{ 870.0f,  -455.0f,  14.8f },
					{ 940.0f,  -425.0f,  14.8f },
					{ 885.0f,  -375.0f,  14.8f },
					{ 925.0f,  -465.0f,  14.8f },
					{ 855.0f,  -415.0f,  14.8f },
					{ 955.0f,  -390.0f,  14.8f }
				};
				break;
			case ArenaMapId::TheSewer:
				pts = {
					{ 1045.0f, -210.0f, 14.8f },
					{ 1020.0f, -235.0f, 14.8f },
					{ 1075.0f, -185.0f, 14.8f },
					{ 1015.0f, -190.0f, 14.8f },
					{ 1070.0f, -240.0f, 14.8f },
					{ 1045.0f, -165.0f, 14.8f },
					{ 1045.0f, -255.0f, 14.8f },
					{ 1000.0f, -215.0f, 14.8f }
				};
				break;
			default:
				break;
			}
		};

		std::vector<Vec3> pts;
		curatedPoints(arena, pts);
		const float r = b.openWorld ? 95.0f : std::min(b.radiusMeters * 0.55f, 95.0f);
		for(uint8_t i = 0; i < 8; ++i){
			ArenaPickupSlot s{};
			s.pickupId = i;
			s.kind = kinds[i];
			if(i < pts.size()){
				s.position = pts[i];
			}else{
				const float ang = (static_cast<float>(i) / 8.0f) * kTwoPi;
				const float ringScale = (i % 2 == 0) ? 0.55f : 1.0f;
				s.position = {
					b.centerX + std::cos(ang) * (r * ringScale),
					b.centerY + std::sin(ang) * (r * ringScale),
					b.streetZ
				};
			}
			s.available = true;
			s.respawnAtMs = 0;
			slots_.push_back(s);
		}
	}

	// Authoritative slot claim with automatic 15 s respawn cooldown (prevents double-claim races).
	bool TryClaimSlot(uint8_t pickupId, uint32_t nowMs)
	{
		for(auto &s : slots_){
			if(s.pickupId != pickupId) continue;
			if(!s.available && nowMs >= s.respawnAtMs)
				s.available = true;
			if(!s.available)
				return false;
			s.available = false;
			s.respawnAtMs = nowMs + kDefaultRespawnMs;
			return true;
		}
		return false;
	}

	const std::vector<ArenaPickupSlot> &Slots() const { return slots_; }

	void SetSlotPosition(uint8_t pickupId, const Vec3 &pos)
	{
		for(auto &s : slots_){
			if(s.pickupId == pickupId){
				s.position = pos;
				return;
			}
		}
	}

	bool MarkPickupClaimedById(uint8_t pickupId, uint32_t nowMs)
	{
		for(auto &s : slots_){
			if(s.pickupId != pickupId) continue;
			if(!s.available) return false;
			s.available = false;
			s.respawnAtMs = nowMs + kDefaultRespawnMs;
			return true;
		}
		return false;
	}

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
	bool isTie = false;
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
		const bool exactTie = (teamKills[0] == teamKills[1] && teamScore[0] == teamScore[1]);
		const uint8_t leadTeam = (teamKills[1] > teamKills[0] ||
		                          (teamKills[1] == teamKills[0] && teamScore[1] > teamScore[0]))
			? 1u : 0u;
		if(killLimit > 0 && !exactTie && teamKills[leadTeam] >= killLimit){
			out.ended = true;
			out.winnerIdOrTeam = leadTeam;
			out.winningScore = teamScore[leadTeam];
			return out;
		}
		if(timeLimitSec > 0 && elapsedSec >= timeLimitSec){
			out.ended = true;
			out.timeExpired = true;
			out.isTie = exactTie;
			out.winnerIdOrTeam = exactTie ? kInvalidPlayerId : leadTeam;
			out.winningScore = teamScore[leadTeam];
		}
		return out;
	}

	const PlayerScoreEntry *best = &board[0];
	for(const auto &r : board){
		if(r.kills > best->kills || (r.kills == best->kills && r.score > best->score))
			best = &r;
	}
	int topCount = 0;
	for(const auto &r : board){
		if(r.kills == best->kills && r.score == best->score)
			++topCount;
	}
	const bool exactTie = (board.size() >= 2u && topCount >= 2);
	if(killLimit > 0 && best->kills >= killLimit){
		out.ended = true;
		out.winnerIdOrTeam = best->playerId;
		out.winningScore = best->score;
		return out;
	}
	if(timeLimitSec > 0 && elapsedSec >= timeLimitSec){
		out.ended = true;
		out.timeExpired = true;
		out.isTie = exactTie;
		out.winnerIdOrTeam = exactTie ? kInvalidPlayerId : best->playerId;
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
	case GameModeId::FenTy6_RatRace:             return "RAT RACE (KEEPAWAY)";
	case GameModeId::FenTy7_Domination:          return "DOMINATION";
	case GameModeId::WaveSurvival:               return "WAVE SURVIVAL";
	case GameModeId::GtaRace:                    return "GTA RACE";
	case GameModeId::CopsAndCrooks:              return "COPS N CROOKS";
	case GameModeId::StoryCoop:                  return "STORY CO-OP";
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
	case ArenaMapId::BellevillePark: return "BELLEVILLE PARK (STAUNTON)";
	case ArenaMapId::FortStaunton:   return "FORT STAUNTON (STAUNTON)";
	case ArenaMapId::Torrington:     return "TORRINGTON (STAUNTON)";
	case ArenaMapId::FrancisAirport: return "FRANCIS AIRPORT (SHORESIDE)";
	case ArenaMapId::CochraneDam:    return "COCHRANE DAM (SHORESIDE)";
	}
	return "LIBERTY CITY";
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_MATCH_RULES_H
