#pragma once
#ifndef LIBERTYVR_NET_COOP_DIFFICULTY_H
#define LIBERTYVR_NET_COOP_DIFFICULTY_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lcvr::net {

enum class CoopDifficultyPreset : uint8_t {
	Classic = 0,          // Authentic stock GTA III stats (1.0x regardless of player count)
	CoopBalanced = 1,     // Default: scales smoothly for 2-4 VR players
	Hard = 2,             // Elevated durability, accuracy, and incoming damage
	LibertyNightmare = 3  // High lethality, armoured hostiles, 1 shared life
};

constexpr uint8_t kCoopDifficultyPresetCount = 4u;

inline const char *CoopDifficultyPresetName(CoopDifficultyPreset preset)
{
	switch(preset){
	case CoopDifficultyPreset::Classic:          return "CLASSIC (1.0X)";
	case CoopDifficultyPreset::CoopBalanced:     return "CO-OP BALANCED";
	case CoopDifficultyPreset::Hard:             return "HARD";
	case CoopDifficultyPreset::LibertyNightmare: return "LIBERTY NIGHTMARE";
	}
	return "CO-OP BALANCED";
}

inline CoopDifficultyPreset ClampCoopDifficultyPreset(uint8_t raw)
{
	if(raw >= kCoopDifficultyPresetCount)
		return CoopDifficultyPreset::CoopBalanced;
	return static_cast<CoopDifficultyPreset>(raw);
}

struct CoopDifficultyScaling {
	float enemyHealthMul = 1.0f;    // Multiplier for hostile MISSION_CHAR health
	float enemyArmourFlat = 0.0f;   // Flat bonus armour for hostile MISSION_CHAR peds
	float enemyAccuracyMul = 1.0f;  // Multiplier for hostile m_nWeaponAccuracy
	float incomingNpcDmgMul = 1.0f; // Multiplier for NPC -> player damage
	uint8_t defaultSharedLives = 3u;
};

// Computes deterministic Story Co-op difficulty scaling from preset x active player count (1..4).
// Classic remains strictly 1.0x across all player counts for purists.
inline CoopDifficultyScaling ComputeCoopDifficultyScaling(CoopDifficultyPreset preset,
                                                          uint8_t activePlayerCount)
{
	const uint8_t players = static_cast<uint8_t>(std::clamp<uint8_t>(activePlayerCount, 1u, 4u));
	const float extraPlayers = static_cast<float>(players - 1u);

	CoopDifficultyScaling out{};
	switch(preset){
	case CoopDifficultyPreset::Classic:
		out.enemyHealthMul = 1.0f;
		out.enemyArmourFlat = 0.0f;
		out.enemyAccuracyMul = 1.0f;
		out.incomingNpcDmgMul = 1.0f;
		out.defaultSharedLives = 4u;
		break;
	case CoopDifficultyPreset::CoopBalanced:
		// 1p: 1.00/1.00, 2p: 1.30/1.15, 3p: 1.60/1.30, 4p: 1.95/1.45
		out.enemyHealthMul = (players == 4u) ? 1.95f : (1.0f + 0.30f * extraPlayers);
		out.enemyArmourFlat = (players >= 3u) ? (15.0f * (players - 2u)) : 0.0f;
		out.enemyAccuracyMul = 1.0f + 0.12f * extraPlayers;
		out.incomingNpcDmgMul = 1.0f + 0.15f * extraPlayers;
		out.defaultSharedLives = 3u;
		break;
	case CoopDifficultyPreset::Hard:
		// 1p: 1.25/1.25, 2p: 1.60/1.40, 3p: 2.00/1.55, 4p: 2.40/1.70
		out.enemyHealthMul = (players == 1u) ? 1.25f
			: ((players == 2u) ? 1.60f : (1.60f + 0.40f * (players - 2u)));
		out.enemyArmourFlat = 25.0f + 15.0f * extraPlayers;
		out.enemyAccuracyMul = 1.15f + 0.12f * extraPlayers;
		out.incomingNpcDmgMul = 1.25f + 0.15f * extraPlayers;
		out.defaultSharedLives = 2u;
		break;
	case CoopDifficultyPreset::LibertyNightmare:
		// 1p: 1.50/1.50, 2p: 1.95/1.70, 3p: 2.40/1.90, 4p: 2.85/2.10
		out.enemyHealthMul = 1.50f + 0.45f * extraPlayers;
		out.enemyArmourFlat = 50.0f + 15.0f * extraPlayers;
		out.enemyAccuracyMul = 1.30f + 0.12f * extraPlayers;
		out.incomingNpcDmgMul = 1.50f + 0.20f * extraPlayers;
		out.defaultSharedLives = 1u;
		break;
	}
	return out;
}

// Hostile-only safety filter: only scale mission peds that are actively hostile to Player 1,
// never scaling friendly/escort/protected NPCs (e.g. 8-Ball, Misty, Maria, Kenji, contacts).
inline bool ShouldScaleMissionPedForDifficulty(bool isMissionChar,
                                               bool isPlayerOrRemoteProxy,
                                               bool isFriendlyOrEscort,
                                               bool threatensPlayer,
                                               bool isGangOrCriminalHostile)
{
	if(!isMissionChar || isPlayerOrRemoteProxy || isFriendlyOrEscort)
		return false;
	return threatensPlayer || isGangOrCriminalHostile;
}

inline float ScaleMissionPedHealth(float baseHealth, const CoopDifficultyScaling &s)
{
	if(baseHealth <= 0.0f)
		return baseHealth;
	return std::clamp(baseHealth * s.enemyHealthMul, baseHealth, 600.0f);
}

inline uint8_t ScaleMissionPedAccuracy(uint8_t baseAccuracy, const CoopDifficultyScaling &s)
{
	const float scaled = std::round(static_cast<float>(baseAccuracy) * s.enemyAccuracyMul);
	return static_cast<uint8_t>(std::clamp(scaled, 1.0f, 95.0f));
}

inline float ScaleIncomingNpcDamage(float baseDamage, const CoopDifficultyScaling &s)
{
	if(baseDamage <= 0.0f)
		return 0.0f;
	return std::clamp(baseDamage * s.incomingNpcDmgMul, 0.5f, 250.0f);
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_COOP_DIFFICULTY_H
