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
// so team modes (TDM, CTF, Domination, Cops & Crooks) never spawn enemies side-by-side.
inline std::array<Vec3, 2> GetArenaTeamBaseSeeds(ArenaMapId arena, uint8_t teamId)
{
	const bool t1 = ((teamId % 2u) == 1u);
	switch(arena){
	case ArenaMapId::LibertyCity:
	case ArenaMapId::Portland:
		return t1
			? std::array<Vec3, 2>{{ { 1210.0f, -822.0f, 15.0f }, { 1142.8f, -675.2f, 14.9f } }} // Docks / Portland Police
			: std::array<Vec3, 2>{{ { 892.75f, -425.75f, 14.8f }, { 906.0f, -405.0f, 14.8f } }}; // Red Light
	case ArenaMapId::Chinatown:
		return t1
			? std::array<Vec3, 2>{{ { 1070.0f, -690.0f, 14.9f }, { 1055.0f, -720.0f, 14.9f } }}
			: std::array<Vec3, 2>{{ { 920.0f,  -690.0f, 14.9f }, { 935.0f,  -660.0f, 14.9f } }};
	case ArenaMapId::TheDocks:
		return t1
			? std::array<Vec3, 2>{{ { 1275.0f, -920.0f, 15.0f }, { 1255.0f, -895.0f, 15.0f } }}
			: std::array<Vec3, 2>{{ { 1145.0f, -790.0f, 15.0f }, { 1165.0f, -815.0f, 15.0f } }};
	case ArenaMapId::Staunton:
		return t1
			? std::array<Vec3, 2>{{ { 340.5f, -1123.5f, 25.9f }, { 310.0f, -1045.0f, 26.0f } }} // Torrington Police
			: std::array<Vec3, 2>{{ { 38.75f, -725.375f, 22.8f }, { 70.0f, -690.0f, 26.0f } }}; // Belleville Park
	case ArenaMapId::TheTower:
		return t1
			? std::array<Vec3, 2>{{ { 155.0f, -1585.0f, 28.3f }, { 130.0f, -1565.0f, 28.3f } }}
			: std::array<Vec3, 2>{{ { 25.0f,  -1490.0f, 28.3f }, { 50.0f,  -1510.0f, 28.3f } }};
	case ArenaMapId::BellevillePark:
		return t1
			? std::array<Vec3, 2>{{ { 110.0f, -805.0f, 26.0f }, { 96.8f, -765.0f, 26.0f } }}
			: std::array<Vec3, 2>{{ { -25.0f, -645.0f, 26.0f }, { 10.0f, -685.0f, 22.8f } }};
	case ArenaMapId::FortStaunton:
		return t1
			? std::array<Vec3, 2>{{ { 265.0f, -195.0f, 16.2f }, { 235.0f, -155.0f, 16.2f } }}
			: std::array<Vec3, 2>{{ { 115.0f, -45.0f,  16.2f }, { 150.0f, -25.0f,  16.2f } }};
	case ArenaMapId::Torrington:
		return t1
			? std::array<Vec3, 2>{{ { 365.0f, -1215.0f, 25.9f }, { 340.5f, -1165.0f, 25.9f } }}
			: std::array<Vec3, 2>{{ { 245.0f, -1025.0f, 26.0f }, { 275.0f, -1045.0f, 26.0f } }};
	case ArenaMapId::Shoreside:
		return t1
			? std::array<Vec3, 2>{{ { -1255.0f, -135.5f, 58.8f }, { -1255.0f, -610.0f, 11.2f } }} // Pike Creek Police / Airport
			: std::array<Vec3, 2>{{ { -720.0f,  180.0f,  59.0f }, { -1042.0f, -195.0f, 39.0f } }}; // Cedar Grove / Wichita
	case ArenaMapId::IndustrialPark:
		return t1
			? std::array<Vec3, 2>{{ { -1175.0f, -125.0f, 59.0f }, { -1145.0f, -95.0f, 59.0f } }}
			: std::array<Vec3, 2>{{ { -985.0f,  10.0f,   59.0f }, { -1015.0f, -20.0f, 59.0f } }};
	case ArenaMapId::FrancisAirport:
		return t1
			? std::array<Vec3, 2>{{ { -1340.0f, -725.0f, 11.2f }, { -1305.0f, -690.0f, 11.2f } }}
			: std::array<Vec3, 2>{{ { -1175.0f, -515.0f, 11.2f }, { -1210.0f, -550.0f, 11.2f } }};
	case ArenaMapId::CochraneDam:
		return t1
			? std::array<Vec3, 2>{{ { -825.0f, 115.0f, 59.0f }, { -790.0f, 140.0f, 59.0f } }}
			: std::array<Vec3, 2>{{ { -625.0f, 235.0f, 59.0f }, { -660.0f, 205.0f, 59.0f } }};
	default: {
		const ArenaBounds b = GetArenaBounds(arena);
		const float off = b.openWorld ? 110.0f : std::min(b.radiusMeters * 0.45f, 110.0f);
		return t1
			? std::array<Vec3, 2>{{ { b.centerX + off, b.centerY, b.streetZ }, { b.centerX + off * 0.8f, b.centerY + 12.0f, b.streetZ } }}
			: std::array<Vec3, 2>{{ { b.centerX - off, b.centerY, b.streetZ }, { b.centerX - off * 0.8f, b.centerY - 12.0f, b.streetZ } }};
	}
	}
}

// Selects the curated street seed furthest from all alive opponents (anti-spawn-camp FFA spawn).
inline Vec3 SelectBestFreeForAllSpawnSeed(ArenaMapId arena, uint8_t playerSlot,
                                          const std::vector<Vec3> &opponentPositions)
{
	const auto seeds = GetArenaStreetSeeds(arena);
	const auto b0 = GetArenaTeamBaseSeeds(arena, 0u);
	const auto b1 = GetArenaTeamBaseSeeds(arena, 1u);
	const std::array<Vec3, 6> candidates = {{
		seeds[0], seeds[1], seeds[2], seeds[3], b0[0], b1[0]
	}};
	if(opponentPositions.empty())
		return candidates[playerSlot % candidates.size()];

	Vec3 best = candidates[playerSlot % candidates.size()];
	float bestMinDistSq = -1.0f;
	for(size_t i = 0; i < candidates.size(); ++i){
		const Vec3 &c = candidates[(playerSlot + i) % candidates.size()];
		float minDistSq = 1e18f;
		for(const Vec3 &op : opponentPositions){
			const float dx = c.x - op.x;
			const float dy = c.y - op.y;
			const float d2 = dx * dx + dy * dy;
			if(d2 < minDistSq) minDistSq = d2;
		}
		if(minDistSq > bestMinDistSq){
			bestMinDistSq = minDistSq;
			best = c;
		}
	}
	return best;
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
		const float dx = p.x - bounds.centerX;
		const float dy = p.y - bounds.centerY;
		const float maxR = std::max(8.0f, bounds.radiusMeters - 4.0f);
		return (dx * dx + dy * dy) <= (maxR * maxR) && p.z >= bounds.minZ && p.z <= bounds.maxZ;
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

		if(!bounds.openWorld){
			const float dx = x - bounds.centerX;
			const float dy = y - bounds.centerY;
			const float maxR = std::max(8.0f, bounds.radiusMeters - 4.0f);
			if(dx * dx + dy * dy > maxR * maxR)
				return false;
		}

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
