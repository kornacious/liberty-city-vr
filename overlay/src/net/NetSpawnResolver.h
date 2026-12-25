#pragma once
#ifndef LIBERTYVR_NET_SPAWN_RESOLVER_H
#define LIBERTYVR_NET_SPAWN_RESOLVER_H

#include "NetMatchRules.h"
#include "NetOwnership.h"
#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lcvr::net {

// Curated street-level seed points per FEM_MA arena (4 distinct non-overlapping positions
// spaced across each district's real road/sidewalk axes so multi-player sessions de-stack).
inline std::array<Vec3, 4> GetArenaStreetSeeds(ArenaMapId arena)
{
	switch(arena){
	case ArenaMapId::LibertyCity:
		return {{
			{ 892.75f, -425.75f, 14.8f },
			{ 892.75f, -405.0f,  14.8f },
			{ 906.0f,  -425.75f, 14.8f },
			{ 892.75f, -445.0f,  14.8f }
		}};
	case ArenaMapId::RedLight:
		return {{
			{ 892.75f, -425.75f, 14.8f },
			{ 892.75f, -392.0f,  14.8f },
			{ 888.0f,  -458.0f,  14.8f },
			{ 912.0f,  -425.75f, 14.8f }
		}};
	case ArenaMapId::Chinatown:
		return {{
			{ 995.0f,  -690.0f, 14.9f },
			{ 965.0f,  -685.0f, 14.9f },
			{ 1025.0f, -690.0f, 14.9f },
			{ 995.0f,  -722.0f, 14.9f }
		}};
	case ArenaMapId::TheTower:
		return {{
			{ 87.25f,  -1548.5f, 28.3f },
			{ 87.25f,  -1515.0f, 28.3f },
			{ 62.0f,   -1548.5f, 28.3f },
			{ 112.0f,  -1548.5f, 28.3f }
		}};
	case ArenaMapId::TheSewer:
		return {{
			{ -443.5f, -6.0f,  4.2f },
			{ -443.5f,  22.0f, 4.5f },
			{ -420.0f, -6.0f,  4.2f },
			{ -468.0f, -6.0f,  4.5f }
		}};
	case ArenaMapId::IndustrialPark:
		return {{
			{ -1075.0f, -60.0f, 59.0f },
			{ -1075.0f, -22.0f, 59.0f },
			{ -1042.0f, -60.0f, 59.0f },
			{ -1108.0f, -60.0f, 59.0f }
		}};
	case ArenaMapId::TheDocks:
		return {{
			{ 1224.5625f, -840.25f, 15.0f },
			{ 1191.6875f, -870.0f,  15.0f },
			{ 1210.0f,    -822.0f,  15.0f },
			{ 1188.0f,    -842.0f,  15.0f }
		}};
	case ArenaMapId::Staunton:
		return {{
			{ 96.8f,  -1001.0f,  26.0f },
			{ 38.75f, -725.375f, 22.8f },
			{ 82.0f,  -1001.0f,  26.0f },
			{ 112.0f, -1001.0f,  26.0f }
		}};
	case ArenaMapId::Portland:
		return {{
			{ 1025.0f,  -690.0f,  14.9f },
			{ 892.75f,  -425.75f, 14.8f },
			{ 1219.75f, -319.7f,  27.4f },
			{ 1210.0f,  -822.0f,  15.0f }
		}};
	case ArenaMapId::Shoreside:
		return {{
			{ -1075.0f, -60.0f,  59.0f },
			{ -1042.0f, -60.0f,  59.0f },
			{ -1108.0f, -60.0f,  59.0f },
			{ -1075.0f, -22.0f,  59.0f }
		}};
	case ArenaMapId::BellevillePark:
		return {{
			{ 38.75f,  -725.375f, 22.8f },
			{ 70.0f,   -690.0f,   26.0f },
			{ 10.0f,   -765.0f,   22.8f },
			{ 96.8f,   -755.0f,   26.0f }
		}};
	case ArenaMapId::FortStaunton:
		return {{
			{ 183.5f,  -17.5f,    16.2f },
			{ 183.5f,  -120.0f,   16.2f },
			{ 130.0f,  -165.0f,   16.2f },
			{ 235.0f,  -110.0f,   16.2f }
		}};
	case ArenaMapId::Torrington:
		return {{
			{ 340.5f,  -1123.5f,  25.9f },
			{ 310.0f,  -1045.0f,  26.0f },
			{ 255.0f,  -1145.0f,  26.0f },
			{ 345.0f,  -1210.0f,  25.9f }
		}};
	case ArenaMapId::FrancisAirport:
		return {{
			{ -1255.0f, -610.0f,  11.2f },
			{ -1210.0f, -565.0f,  11.2f },
			{ -1315.0f, -650.0f,  11.2f },
			{ -1275.0f, -715.0f,  11.2f }
		}};
	case ArenaMapId::CochraneDam:
		return {{
			{ -720.0f,  180.0f,   59.0f },
			{ -780.0f,  145.0f,   59.0f },
			{ -665.0f,  155.0f,   59.0f },
			{ -720.0f,  235.0f,   59.0f }
		}};
	}
	return GetArenaStreetSeeds(ArenaMapId::LibertyCity);
}

// Opposing team base spawn seeds (Team 0 = Red / Crooks, Team 1 = Blue / Cops)
// pushed out to opposite perimeter edges of every arena (even compact zones!) so
// CTF bases and TDM round-start teams always begin cleanly separated.
inline std::array<Vec3, 2> GetArenaTeamBaseSeeds(ArenaMapId arena, uint8_t teamId)
{
	const bool t1 = ((teamId % 2u) == 1u);
	switch(arena){
	case ArenaMapId::LibertyCity:
	case ArenaMapId::Portland:
		return t1
			? std::array<Vec3, 2>{{ { 1275.6f, -907.4f, 13.8f }, { 1204.9f, -836.7f, 13.8f } }} // Portland Docks SE Edge
			: std::array<Vec3, 2>{{ { 966.8f,  -205.4f, 3.8f  }, { 953.3f,  -338.8f, 8.8f  } }}; // Harwood NW Edge
	case ArenaMapId::Chinatown:
		return t1
			? std::array<Vec3, 2>{{ { 1050.8f, -755.0f, 13.8f }, { 1050.8f, -713.8f, 13.8f } }}
			: std::array<Vec3, 2>{{ { 900.8f,  -623.8f, 13.8f }, { 933.3f,  -623.8f, 13.8f } }};
	case ArenaMapId::TheDocks:
		return t1
			? std::array<Vec3, 2>{{ { 1230.2f, -981.3f, 13.8f }, { 1275.6f, -907.4f, 13.8f } }}
			: std::array<Vec3, 2>{{ { 1124.2f, -793.1f, 13.8f }, { 1204.9f, -836.7f, 13.8f } }};
	case ArenaMapId::Staunton:
		return t1
			? std::array<Vec3, 2>{{ { 199.3f, -1521.4f, 25.0f }, { 146.8f, -1579.8f, 25.0f } }} // Bedford Point South Edge
			: std::array<Vec3, 2>{{ { 184.8f, -56.4f,   19.6f }, { 165.0f, -403.6f,  20.6f } }}; // Fort Staunton North Edge
	case ArenaMapId::TheTower:
		return t1
			? std::array<Vec3, 2>{{ { 146.8f, -1605.0f, 25.0f }, { 146.8f, -1579.8f, 25.0f } }}
			: std::array<Vec3, 2>{{ { 41.8f,  -1475.0f, 25.0f }, { 76.8f,  -1471.4f, 25.0f } }};
	case ArenaMapId::BellevillePark:
		return t1
			? std::array<Vec3, 2>{{ { 121.8f, -845.0f, 25.0f }, { 121.8f, -801.4f, 25.0f } }}
			: std::array<Vec3, 2>{{ { -8.2f,  -668.8f, 25.0f }, { 101.8f, -595.0f, 25.0f } }};
	case ArenaMapId::FortStaunton:
		return t1
			? std::array<Vec3, 2>{{ { 251.8f, -192.2f, 20.2f }, { 179.6f, -207.1f, 16.7f } }}
			: std::array<Vec3, 2>{{ { 106.8f, -36.4f,  15.0f }, { 184.8f, -56.4f,  19.6f } }};
	case ArenaMapId::Torrington:
		return t1
			? std::array<Vec3, 2>{{ { 376.6f, -1226.3f, 25.0f }, { 306.9f, -1191.9f, 25.1f } }}
			: std::array<Vec3, 2>{{ { 256.8f, -1041.4f, 25.0f }, { 306.8f, -1041.5f, 24.9f } }};
	case ArenaMapId::Shoreside:
		return t1
			? std::array<Vec3, 2>{{ { -622.5f,  227.4f,  57.7f }, { -730.0f,  227.4f,  50.1f } }} // Cochrane Dam NE Edge
			: std::array<Vec3, 2>{{ { -1357.8f, -721.3f, 10.1f }, { -1243.9f, -721.4f, 10.1f } }}; // Airport SW Edge
	case ArenaMapId::IndustrialPark:
		return t1
			? std::array<Vec3, 2>{{ { -1134.8f, -127.6f, 42.8f }, { -1080.0f, -127.6f, 42.8f } }}
			: std::array<Vec3, 2>{{ { -979.8f,  12.4f,   42.7f }, { -1014.8f, 12.4f,   42.7f } }};
	case ArenaMapId::FrancisAirport:
		return t1
			? std::array<Vec3, 2>{{ { -1357.8f, -721.3f, 10.1f }, { -1357.8f, -661.4f, 10.1f } }}
			: std::array<Vec3, 2>{{ { -1143.7f, -555.1f, 10.1f }, { -1203.6f, -555.1f, 10.1f } }};
	case ArenaMapId::CochraneDam:
		return t1
			? std::array<Vec3, 2>{{ { -787.5f, 221.2f, 47.7f }, { -730.0f, 227.4f, 50.1f } }}
			: std::array<Vec3, 2>{{ { -622.5f, 227.4f, 57.7f }, { -650.0f, 157.4f, 35.1f } }};
	default: {
		const ArenaBounds b = GetArenaBounds(arena);
		const float off = b.openWorld ? 130.0f : std::min(b.radiusMeters * 0.72f, 130.0f);
		return t1
			? std::array<Vec3, 2>{{ { b.centerX + off, b.centerY, b.streetZ }, { b.centerX + off * 0.85f, b.centerY + 12.0f, b.streetZ } }}
			: std::array<Vec3, 2>{{ { b.centerX - off, b.centerY, b.streetZ }, { b.centerX - off * 0.85f, b.centerY - 12.0f, b.streetZ } }};
	}
	}
}

// Selects a heavily randomized street spawn across the full arena that stays at least
// `minSafeDistMeters` (default 35 m — within 30-40 m anti-spawn-camp buffer) away from
// every other alive player. Falls back to maximizing minimum distance when crowded.
inline Vec3 SelectBestFreeForAllSpawnSeed(ArenaMapId arena, uint8_t playerSlot,
                                          const std::vector<Vec3> &opponentPositions,
                                          uint32_t entropySeed = 0u,
                                          float minSafeDistMeters = 35.0f)
{
	const ArenaBounds b = GetArenaBounds(arena);
	const auto seeds = GetArenaStreetSeeds(arena);
	const auto b0 = GetArenaTeamBaseSeeds(arena, 0u);
	const auto b1 = GetArenaTeamBaseSeeds(arena, 1u);

	std::vector<Vec3> candidates;
	candidates.reserve(24);
	for(const Vec3 &s : seeds) candidates.push_back(s);
	candidates.push_back(b0[0]);
	candidates.push_back(b0[1]);
	candidates.push_back(b1[0]);
	candidates.push_back(b1[1]);

	// Add 12 distributed street candidates across the full arena (box or circle) so spawns
	// spread across the entire playable district rather than repeating the same few corners.
	const uint32_t mix = (entropySeed * 2654435761u) ^ (static_cast<uint32_t>(playerSlot) * 2246822519u) ^ 0x9E3779B9u;
	const float phaseOffset = static_cast<float>(mix % 360u) * (kTwoPi / 360.0f);
	if(b.useBox){
		const float spanX = std::max(40.0f, (b.maxX - b.minX) - 90.0f);
		const float spanY = std::max(40.0f, (b.maxY - b.minY) - 90.0f);
		const float origX = b.minX + 45.0f;
		const float origY = b.minY + 45.0f;
		for(int k = 0; k < 12; ++k){
			const uint32_t h1 = (mix ^ (static_cast<uint32_t>(k + 1) * 747796405u)) * 2891336453u;
			const uint32_t h2 = (h1 >> 11) * 277803737u;
			const float fx = static_cast<float>(h1 & 0xFFFFu) / 65535.0f;
			const float fy = static_cast<float>(h2 & 0xFFFFu) / 65535.0f;
			candidates.push_back({ origX + fx * spanX, origY + fy * spanY, b.streetZ });
		}
	}else{
		const float maxR = b.openWorld ? 280.0f : std::max(30.0f, b.radiusMeters * 0.78f);
		for(int k = 0; k < 12; ++k){
			const float ang = phaseOffset + (static_cast<float>(k) / 12.0f) * kTwoPi;
			const float frac = (k % 3 == 0) ? 0.35f : ((k % 3 == 1) ? 0.65f : 0.90f);
			candidates.push_back({
				b.centerX + std::cos(ang) * (maxR * frac),
				b.centerY + std::sin(ang) * (maxR * frac),
				b.streetZ
			});
		}
	}

	const size_t n = candidates.size();
	const size_t startIdx = static_cast<size_t>(mix % static_cast<uint32_t>(n));
	if(opponentPositions.empty())
		return candidates[startIdx];

	const float minSafeSq = minSafeDistMeters * minSafeDistMeters;
	std::vector<size_t> safeIndices;
	safeIndices.reserve(n);
	size_t furthestIdx = startIdx;
	float bestMinDistSq = -1.0f;

	for(size_t i = 0; i < n; ++i){
		const size_t idx = (startIdx + i) % n;
		const Vec3 &c = candidates[idx];
		float minDistSq = 1e18f;
		for(const Vec3 &op : opponentPositions){
			const float dx = c.x - op.x;
			const float dy = c.y - op.y;
			const float d2 = dx * dx + dy * dy;
			if(d2 < minDistSq) minDistSq = d2;
		}
		if(minDistSq >= minSafeSq)
			safeIndices.push_back(idx);
		if(minDistSq > bestMinDistSq){
			bestMinDistSq = minDistSq;
			furthestIdx = idx;
		}
	}
	if(!safeIndices.empty()){
		const size_t pick = static_cast<size_t>(((mix >> 7) ^ (static_cast<uint32_t>(playerSlot) * 131u)) %
			static_cast<uint32_t>(safeIndices.size()));
		return candidates[safeIndices[pick]];
	}
	return candidates[furthestIdx];
}

// Selects a tight squad-vicinity spawn/respawn for Wave Survival:
// - When alive teammates exist, respawns 8-15 m near an alive teammate (never far away at a hospital).
// - On initial match start, clusters all squad members tightly (4-7 m ring) around the primary street anchor.
inline Vec3 SelectWaveSurvivalSquadSpawn(ArenaMapId arena, uint8_t playerSlot,
                                         const std::vector<Vec3> &aliveTeammatePositions,
                                         uint32_t entropySeed = 0u)
{
	const ArenaBounds b = GetArenaBounds(arena);
	const auto seeds = GetArenaStreetSeeds(arena);
	Vec3 anchor = seeds[0];
	float radius = 4.5f + static_cast<float>(playerSlot % 4u) * 0.9f;
	if(!aliveTeammatePositions.empty()){
		const uint32_t pick = (entropySeed ^ static_cast<uint32_t>(playerSlot * 37u)) %
			static_cast<uint32_t>(aliveTeammatePositions.size());
		anchor = aliveTeammatePositions[pick];
		radius = 10.0f + static_cast<float>((entropySeed + playerSlot * 17u) % 6u);
	}
	const float ang = (static_cast<float>(playerSlot) * 1.5707963f) +
		static_cast<float>((entropySeed % 360u)) * (kTwoPi / 360.0f);
	Vec3 out{ anchor.x + std::cos(ang) * radius, anchor.y + std::sin(ang) * radius, anchor.z };
	if(!b.openWorld && !b.ContainsXY(out.x, out.y, 12.0f)){
		out = { anchor.x, anchor.y, anchor.z };
	}
	return out;
}

struct SpawnWorldCallbacks {
	void *userData = nullptr;
	void (*ensureSceneLoaded)(const Vec3 &pos, void *user) = nullptr;
	bool (*findClosestPedNode)(const Vec3 &nearPos, float maxRadius, Vec3 &outNode, void *user) = nullptr;
	bool (*findClosestCarNode)(const Vec3 &nearPos, float maxRadius, Vec3 &outNode, void *user) = nullptr;
	bool (*probeGround)(float x, float y, float refZ, float &outGroundZ, float &outNormalZ, void *user) = nullptr;
	bool (*queryWater)(float x, float y, float z, float &outWaterZ, void *user) = nullptr;
	bool (*isCapsuleClear)(const Vec3 &pedCenter, float radius, void *user) = nullptr;
	bool (*hasSkyClearance)(const Vec3 &pedCenter, float heightMeters, void *user) = nullptr;
	bool (*isNearOtherPed)(const Vec3 &pedCenter, float minDistMeters, void *user) = nullptr;
};

struct SpawnResolution {
	bool valid = false;
	bool snappedToPath = false;
	bool openSky = false;
	Vec3 pedCenterPos{};
	float groundZ = 0.0f;
};

// Resolves a guaranteed street-level, non-colliding, dry spawn position inside `arena`.
// Pass 1 (Preferred): snapped to authored PATH_PED/PATH_CAR node + walkable ground + dry +
//   capsule clear + full 45 m open sky (impossible to be inside hollow GTA III buildings!) +
//   separated from other players.
// Pass 2 (Overpass/Crowded): snapped to PATH_PED/PATH_CAR + walkable ground + dry +
//   capsule clear + >= 3.2 m vertical headroom (e.g. sidewalk beneath El-Train tracks).
// Pass 3 (Open-Sky Ground Fallback): raw seed with verified ground + dry + capsule clear +
//   45 m open sky when no path graph node is reachable.
inline SpawnResolution ResolveSafeStreetSpawn(ArenaMapId arena,
                                              uint8_t playerSlot,
                                              const Vec3 *optionalHint,
                                              float pedCenterToFeetOffset,
                                              const SpawnWorldCallbacks &cb)
{
	const ArenaBounds bounds = GetArenaBounds(arena);
	const auto seeds = GetArenaStreetSeeds(arena);
	const float feetOffset = std::max(0.85f, pedCenterToFeetOffset);

	auto clampHintInsideArena = [&](Vec3 p) -> Vec3 {
		if(bounds.openWorld)
			return p;
		if(bounds.useBox){
			p.x = std::clamp(p.x, bounds.minX + 12.0f, bounds.maxX - 12.0f);
			p.y = std::clamp(p.y, bounds.minY + 12.0f, bounds.maxY - 12.0f);
			return p;
		}
		const float dx = p.x - bounds.centerX;
		const float dy = p.y - bounds.centerY;
		const float dist = std::sqrt(dx * dx + dy * dy);
		const float safeMaxR = std::max(10.0f, bounds.radiusMeters * 0.88f);
		if(dist > safeMaxR && dist > 1e-4f){
			const float s = safeMaxR / dist;
			p.x = bounds.centerX + dx * s;
			p.y = bounds.centerY + dy * s;
		}
		return p;
	};

	auto insideArenaWithMargin = [&](const Vec3 &p) -> bool {
		if(bounds.openWorld)
			return p.z >= bounds.minZ && p.z <= bounds.maxZ;
		return bounds.ContainsXY(p.x, p.y, 4.0f) && p.z >= bounds.minZ && p.z <= bounds.maxZ;
	};

	// Build ordered search seeds: optionalHint first, then 4 curated street seeds rotated
	// by playerSlot, then radial search rings (24 m & 52 m) around the primary anchor.
	std::vector<Vec3> searchSeeds;
	searchSeeds.reserve(24);
	Vec3 primaryAnchor = seeds[playerSlot % 4u];
	if(optionalHint != nullptr &&
	   std::isfinite(optionalHint->x) && std::isfinite(optionalHint->y) && std::isfinite(optionalHint->z)){
		primaryAnchor = clampHintInsideArena(*optionalHint);
		searchSeeds.push_back(primaryAnchor);
	}
	for(size_t i = 0; i < seeds.size(); ++i)
		searchSeeds.push_back(seeds[(playerSlot + i) % seeds.size()]);

	const float ringRadii[2] = { 24.0f, 52.0f };
	for(float r : ringRadii){
		for(int k = 0; k < 8; ++k){
			const float ang = (static_cast<float>(k) / 8.0f) * kTwoPi;
			Vec3 cand{
				primaryAnchor.x + std::cos(ang) * r,
				primaryAnchor.y + std::sin(ang) * r,
				primaryAnchor.z
			};
			searchSeeds.push_back(clampHintInsideArena(cand));
		}
	}

	SpawnResolution bestPass2{}; // Path-snapped with >= 3.2 m headroom (e.g. under El-Train)
	SpawnResolution bestPass3{}; // Raw seed with 45 m open sky

	auto evaluateSpot = [&](float x, float y, float refZ, bool fromPathNode, SpawnResolution &exactOut) -> bool {
		if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(refZ))
			return false;

		if(!bounds.openWorld && !bounds.ContainsXY(x, y, 4.0f))
			return false;

		float groundZ = refZ;
		float normalZ = 1.0f;
		if(cb.probeGround != nullptr){
			if(!cb.probeGround(x, y, refZ, groundZ, normalZ, cb.userData))
				return false;
			if(!std::isfinite(groundZ) || normalZ < 0.62f)
				return false;
		}

		if(cb.queryWater != nullptr){
			float waterZ = -1000.0f;
			if(cb.queryWater(x, y, groundZ + 0.5f, waterZ, cb.userData)){
				if(groundZ <= waterZ + 0.40f)
					return false;
			}
		}

		const Vec3 pedCenter{ x, y, groundZ + feetOffset + 0.05f };
		if(!insideArenaWithMargin(pedCenter))
			return false;

		if(cb.isCapsuleClear != nullptr && !cb.isCapsuleClear(pedCenter, 0.45f, cb.userData))
			return false;

		const bool openSky = (cb.hasSkyClearance == nullptr) || cb.hasSkyClearance(pedCenter, 45.0f, cb.userData);
		const bool headroomOk = openSky || (cb.hasSkyClearance != nullptr && cb.hasSkyClearance(pedCenter, 3.2f, cb.userData));
		const bool crowded = (cb.isNearOtherPed != nullptr) && cb.isNearOtherPed(pedCenter, 1.8f, cb.userData);

		if(fromPathNode && openSky && !crowded){
			exactOut = { true, true, true, pedCenter, groundZ };
			return true;
		}
		if(fromPathNode && headroomOk && !bestPass2.valid){
			bestPass2 = { true, true, openSky, pedCenter, groundZ };
		}
		if(!fromPathNode && openSky && !crowded && !bestPass3.valid){
			bestPass3 = { true, false, true, pedCenter, groundZ };
		}
		return false;
	};

	static constexpr float kMicroOffsets[9][2] = {
		{ 0.0f,  0.0f },
		{ 1.8f,  0.0f }, { -1.8f,  0.0f }, { 0.0f,  1.8f }, { 0.0f, -1.8f },
		{ 3.4f,  0.0f }, { -3.4f,  0.0f }, { 0.0f,  3.4f }, { 0.0f, -3.4f }
	};

	std::vector<Vec3> testedNodes;
	testedNodes.reserve(48);
	auto alreadyTestedNode = [&](const Vec3 &n) -> bool {
		for(const auto &t : testedNodes){
			const float dx = n.x - t.x;
			const float dy = n.y - t.y;
			const float dz = n.z - t.z;
			if(dx * dx + dy * dy + dz * dz < 1.5f * 1.5f)
				return true;
		}
		testedNodes.push_back(n);
		return false;
	};

	for(const Vec3 &seed : searchSeeds){
		if(cb.ensureSceneLoaded != nullptr)
			cb.ensureSceneLoaded(seed, cb.userData);

		Vec3 snappedNodes[2]{};
		int snappedCount = 0;
		if(cb.findClosestPedNode != nullptr && cb.findClosestPedNode(seed, 90.0f, snappedNodes[snappedCount], cb.userData))
			++snappedCount;
		if(cb.findClosestCarNode != nullptr && cb.findClosestCarNode(seed, 115.0f, snappedNodes[snappedCount], cb.userData))
			++snappedCount;

		for(int ni = 0; ni < snappedCount; ++ni){
			const Vec3 &node = snappedNodes[ni];
			if(alreadyTestedNode(node))
				continue;
			if(cb.ensureSceneLoaded != nullptr)
				cb.ensureSceneLoaded(node, cb.userData);
			for(const auto &off : kMicroOffsets){
				SpawnResolution exact{};
				if(evaluateSpot(node.x + off[0], node.y + off[1], node.z, /*fromPathNode=*/true, exact))
					return exact;
			}
		}

		// Also record best open-sky raw seed in case path graph has no nodes near this seed.
		if(!bestPass3.valid){
			SpawnResolution ignored{};
			evaluateSpot(seed.x, seed.y, seed.z, /*fromPathNode=*/false, ignored);
		}
	}

	if(bestPass2.valid)
		return bestPass2;
	if(bestPass3.valid)
		return bestPass3;

	// Last-resort safe fallback on the curated street seed elevation.
	const Vec3 fallback = seeds[playerSlot % seeds.size()];
	return {
		false, false, false,
		{ fallback.x, fallback.y, fallback.z + feetOffset + 0.05f },
		fallback.z
	};
}

struct AmbientEntityCandidate {
	int32_t handle = -1;
	bool isVehicle = false;
	bool isLawEnforcement = false;
	Vec3 position{};
};

struct AmbientCullPlan {
	std::vector<int32_t> pedHandlesToCull;
	std::vector<int32_t> vehicleHandlesToCull;
};

// Settings-aware despawn planner for pre-existing single-player ambient pedestrians and cars:
// - TrafficDensityMode::Off -> full 100% despawn of all deletable ambient peds & cars.
// - TrafficDensityMode::Low / Normal -> partial despawn:
//   1. Removes ambient cops/police vehicles when WantedPolicy::Disabled.
//   2. Clears an immediate spawn-pad bubble around playerPos (22 m Low, 14 m Normal) when spawning.
//   3. Removes out-of-arena pre-existing entities on bounded FEM_MA arenas.
//   4. Trims remaining ambient peds and vehicles farthest-first to ComputeClusterSpawnQuota().
inline AmbientCullPlan SelectAmbientEntitiesToCull(
	TrafficDensityMode traffic,
	WantedPolicy wanted,
	ArenaMapId arena,
	const Vec3 &playerPos,
	HostTier lowestTier,
	uint8_t activePlayers,
	bool clearSpawnBubble,
	const std::vector<AmbientEntityCandidate> &candidates)
{
	AmbientCullPlan plan{};
	if(candidates.empty())
		return plan;

	if(traffic == TrafficDensityMode::Off){
		for(const auto &c : candidates){
			if(c.isVehicle)
				plan.vehicleHandlesToCull.push_back(c.handle);
			else
				plan.pedHandlesToCull.push_back(c.handle);
		}
		return plan;
	}

	const ClusterSpawnQuota quota = ComputeClusterSpawnQuota(
		lowestTier, traffic, std::max<uint8_t>(1, activePlayers));
	const ArenaBounds bounds = GetArenaBounds(arena);
	const float bubbleRadius = (traffic == TrafficDensityMode::Low) ? 22.0f : 14.0f;
	const float bubbleRadiusSq = bubbleRadius * bubbleRadius;

	struct RankedCandidate {
		float dist2DSq = 0.0f;
		int32_t handle = -1;
	};
	std::vector<RankedCandidate> survivingPeds;
	std::vector<RankedCandidate> survivingVehicles;
	survivingPeds.reserve(candidates.size());
	survivingVehicles.reserve(candidates.size());

	for(const auto &c : candidates){
		const float dx = c.position.x - playerPos.x;
		const float dy = c.position.y - playerPos.y;
		const float dist2DSq = dx * dx + dy * dy;

		const bool cullLaw = (wanted == WantedPolicy::Disabled) && c.isLawEnforcement;
		const bool cullBubble = clearSpawnBubble && (dist2DSq < bubbleRadiusSq);
		const bool cullOutside = !bounds.openWorld && !EvaluateArenaBoundary(arena, c.position).inside;

		if(cullLaw || cullBubble || cullOutside){
			if(c.isVehicle)
				plan.vehicleHandlesToCull.push_back(c.handle);
			else
				plan.pedHandlesToCull.push_back(c.handle);
			continue;
		}

		if(c.isVehicle)
			survivingVehicles.push_back({ dist2DSq, c.handle });
		else
			survivingPeds.push_back({ dist2DSq, c.handle });
	}

	auto cmpNearFirst = [](const RankedCandidate &a, const RankedCandidate &b) {
		if(a.dist2DSq != b.dist2DSq)
			return a.dist2DSq < b.dist2DSq;
		return a.handle < b.handle;
	};
	std::sort(survivingPeds.begin(), survivingPeds.end(), cmpNearFirst);
	std::sort(survivingVehicles.begin(), survivingVehicles.end(), cmpNearFirst);

	const size_t keepPeds = static_cast<size_t>(quota.perClientPeds);
	for(size_t i = keepPeds; i < survivingPeds.size(); ++i)
		plan.pedHandlesToCull.push_back(survivingPeds[i].handle);

	const size_t keepVehicles = static_cast<size_t>(quota.perClientVehicles);
	for(size_t i = keepVehicles; i < survivingVehicles.size(); ++i)
		plan.vehicleHandlesToCull.push_back(survivingVehicles[i].handle);

	return plan;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_SPAWN_RESOLVER_H
