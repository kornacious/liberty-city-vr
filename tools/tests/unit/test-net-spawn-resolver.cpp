#include "NetProtocol.h"
#include "NetSpawnResolver.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <unordered_set>
#include <vector>

using namespace lcvr::net;

namespace {

void TestAllNineArenasHaveValidInBoundsStreetSeeds()
{
	for(uint8_t a = 0; a <= static_cast<uint8_t>(ArenaMapId::Portland); ++a){
		const auto arena = static_cast<ArenaMapId>(a);
		const ArenaBounds b = GetArenaBounds(arena);
		assert(b.streetZ >= b.minZ && b.streetZ <= b.maxZ);
		assert(b.minZ <= -15.0f && b.maxZ >= 95.0f);

		const auto seeds = GetArenaStreetSeeds(arena);
		for(size_t i = 0; i < seeds.size(); ++i){
			const auto res = EvaluateArenaBoundary(arena, seeds[i]);
			assert(res.inside);
			for(size_t j = i + 1; j < seeds.size(); ++j){
				const float d = std::hypot(seeds[i].x - seeds[j].x, seeds[i].y - seeds[j].y);
				assert(d >= 10.0f); // Distinct multi-player spawn seeds (no player stacking)
			}
		}
	}

	// Verify Portland island zone covers all major Portland landmarks and excludes Staunton Island.
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 892.75f, -425.75f, 14.8f }).inside);  // Red Light
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 995.0f, -690.0f, 14.9f }).inside);    // Chinatown
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 1219.75f, -319.7f, 27.4f }).inside);  // Saint Mark's
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 1272.2f, -92.9f, 13.75f }).inside);   // Harwood / 8-Ball
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 1455.7f, -187.25f, 55.6f }).inside);  // Salvatore's Mansion
	assert(EvaluateArenaBoundary(ArenaMapId::Portland, { 1210.0f, -855.0f, 15.0f }).inside);   // Portland Docks
	assert(!EvaluateArenaBoundary(ArenaMapId::Portland, { 523.7f, -639.0f, 16.0f }).inside);   // Staunton Island (Asuka)

	std::printf("  [PASS] All 9 arenas (8 FEM_MA + Portland) have 4 distinct in-bounds street seeds and valid bounds\n");
}

void TestHollowBuildingRejectionAndOpenSkyPathSnap()
{
	struct MockCity {
		int sceneLoads = 0;
		Vec3 hollowBuildingCenter{ 940.0f, -430.0f, 14.8f };
		Vec3 sidewalkNode{ 892.75f, -425.75f, 14.8f };
	} city;

	SpawnWorldCallbacks cb{};
	cb.userData = &city;
	cb.ensureSceneLoaded = [](const Vec3 &, void *u) {
		static_cast<MockCity *>(u)->sceneLoads++;
	};
	cb.findClosestPedNode = [](const Vec3 &nearPos, float, Vec3 &out, void *u) -> bool {
		const auto *c = static_cast<const MockCity *>(u);
		// If probed right inside the hollow building, return a bad indoor node first if close,
		// else return the real outdoor sidewalk node.
		if(std::hypot(nearPos.x - c->hollowBuildingCenter.x, nearPos.y - c->hollowBuildingCenter.y) < 12.0f){
			out = c->hollowBuildingCenter;
			return true;
		}
		out = c->sidewalkNode;
		return true;
	};
	cb.probeGround = [](float, float, float, float &gz, float &nz, void *) -> bool {
		gz = 14.8f;
		nz = 1.0f;
		return true;
	};
	cb.isCapsuleClear = [](const Vec3 &, float, void *) -> bool {
		// Hollow building has empty interior air so a tiny sphere doesn't touch distant walls!
		return true;
	};
	cb.hasSkyClearance = [](const Vec3 &p, float heightM, void *u) -> bool {
		const auto *c = static_cast<const MockCity *>(u);
		// Inside the 20m x 20m hollow building shell, roof sits overhead blocking upward sky ray!
		const bool insideBuilding =
			std::fabs(p.x - c->hollowBuildingCenter.x) < 15.0f &&
			std::fabs(p.y - c->hollowBuildingCenter.y) < 15.0f;
		if(insideBuilding && heightM > 2.5f)
			return false;
		return true;
	};

	const Vec3 badHint = city.hollowBuildingCenter;
	const auto res = ResolveSafeStreetSpawn(ArenaMapId::RedLight, 0, &badHint, 1.0f, cb);
	assert(res.valid && res.snappedToPath && res.openSky);
	assert(city.sceneLoads > 0);
	assert(std::hypot(res.pedCenterPos.x - city.sidewalkNode.x, res.pedCenterPos.y - city.sidewalkNode.y) < 5.0f);
	assert(std::fabs(res.pedCenterPos.z - (14.8f + 1.0f + 0.05f)) < 0.05f);
	std::printf("  [PASS] Hollow building interior rejected by +45 m sky check; snapped to outdoor sidewalk\n");
}

void TestHighElevationCrossIslandAndWaterAndBlockedSidewalk()
{
	struct MockPikeCreek {
		int sceneLoads = 0;
		Vec3 floodedOrBlockedNode{ -1075.0f, -60.0f, 59.0f };
		Vec3 parkedCarPos{ -1075.0f, -60.0f, 60.05f };
	} world;

	SpawnWorldCallbacks cb{};
	cb.userData = &world;
	cb.ensureSceneLoaded = [](const Vec3 &, void *u) {
		static_cast<MockPikeCreek *>(u)->sceneLoads++;
	};
	cb.findClosestPedNode = [](const Vec3 &, float, Vec3 &out, void *u) -> bool {
		out = static_cast<const MockPikeCreek *>(u)->floodedOrBlockedNode;
		return true;
	};
	cb.probeGround = [](float x, float, float, float &gz, float &nz, void *) -> bool {
		// East micro-offset is a cliff/canal drop, West micro-offset is flat Pike Creek street at Z = 59.2 m.
		if(x > -1074.0f){
			gz = 1.0f; // canal below water
			nz = 1.0f;
			return true;
		}
		gz = 59.2f;
		nz = 0.98f;
		return true;
	};
	cb.queryWater = [](float, float, float, float &waterZ, void *) -> bool {
		waterZ = 2.0f;
		return true;
	};
	cb.isCapsuleClear = [](const Vec3 &p, float, void *u) -> bool {
		const auto *w = static_cast<const MockPikeCreek *>(u);
		// Parked car sits right on top of the exact center node (radius 1.4 m).
		return std::hypot(p.x - w->parkedCarPos.x, p.y - w->parkedCarPos.y) > 1.4f;
	};
	cb.hasSkyClearance = [](const Vec3 &, float, void *) -> bool { return true; };

	// Pass an old wrong Z = 15.0 m hint (44 m underground in Pike Creek!).
	const Vec3 undergroundHint{ -1075.0f, -60.0f, 15.0f };
	const auto res = ResolveSafeStreetSpawn(ArenaMapId::IndustrialPark, 1, &undergroundHint, 1.0f, cb);
	assert(res.valid && res.snappedToPath && res.openSky);
	assert(world.sceneLoads > 0);
	assert(res.groundZ > 58.0f); // Adapted cleanly up to Pike Creek street elevation
	assert(std::fabs(res.pedCenterPos.z - (59.2f + 1.0f + 0.05f)) < 0.05f);
	// Stepped cleanly around the parked car and avoided the flooded east offset.
	assert(std::hypot(res.pedCenterPos.x - world.parkedCarPos.x, res.pedCenterPos.y - world.parkedCarPos.y) > 1.4f);
	std::printf("  [PASS] Cross-island elevation (59.2 m Pike Creek), water rejection, and parked-car step-around\n");
}

void TestElTrainOverpassPass2Fallback()
{
	SpawnWorldCallbacks cb{};
	cb.findClosestPedNode = [](const Vec3 &p, float, Vec3 &out, void *) -> bool {
		out = { p.x, p.y, 14.8f };
		return true;
	};
	cb.probeGround = [](float, float, float refZ, float &gz, float &nz, void *) -> bool {
		// Street-level probe around refZ = 14.8 m hits street pavement, NOT the 24 m El-Train tracks above.
		gz = (refZ < 20.0f) ? 14.8f : 24.0f;
		nz = 1.0f;
		return true;
	};
	cb.isCapsuleClear = [](const Vec3 &, float, void *) -> bool { return true; };
	cb.hasSkyClearance = [](const Vec3 &, float heightM, void *) -> bool {
		// Overpass deck at +6 m blocks 45 m sky ray, but 3.2 m headroom is clear!
		return heightM <= 5.5f;
	};

	const auto res = ResolveSafeStreetSpawn(ArenaMapId::Chinatown, 2, nullptr, 1.0f, cb);
	assert(res.valid && res.snappedToPath && !res.openSky);
	assert(std::fabs(res.groundZ - 14.8f) < 0.05f);
	assert(std::fabs(res.pedCenterPos.z - (14.8f + 1.0f + 0.05f)) < 0.05f);
	std::printf("  [PASS] El-Train overpass Pass-2 fallback stays on street pavement (14.8 m), not roof/tracks\n");
}

void TestAmbientCullTrafficOffDespawnsAll()
{
	const Vec3 spawnPos{ 892.75f, -425.75f, 14.8f };
	std::vector<AmbientEntityCandidate> cands;
	for(int i = 0; i < 12; ++i){
		cands.push_back({ i, false, (i % 4) == 0, { spawnPos.x + 10.0f * i, spawnPos.y, 14.8f } });
	}
	for(int i = 0; i < 10; ++i){
		cands.push_back({ 100 + i, true, (i % 5) == 0, { spawnPos.x, spawnPos.y + 12.0f * i, 14.8f } });
	}

	const AmbientCullPlan plan = SelectAmbientEntitiesToCull(
		TrafficDensityMode::Off, WantedPolicy::SharedCoop, ArenaMapId::RedLight,
		spawnPos, HostTier::DesktopPcvr, 1, /*clearSpawnBubble=*/true, cands);
	assert(plan.pedHandlesToCull.size() == 12u);
	assert(plan.vehicleHandlesToCull.size() == 10u);
	std::printf("  [PASS] TrafficDensityMode::Off despawns 100%% of pre-existing ambient peds and vehicles\n");
}

void TestAmbientCullPartialLowAndNormalQuotas()
{
	// Verify ComputeClusterSpawnQuota is pure and immune to global QuestTrafficVisibility caps.
	QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
	QuestTrafficVisibility::SetMultiplayerClusterCaps(true, 2, 2);
	const ClusterSpawnQuota low1p = ComputeClusterSpawnQuota(HostTier::DesktopPcvr, TrafficDensityMode::Low, 1);
	const ClusterSpawnQuota normal1p = ComputeClusterSpawnQuota(HostTier::DesktopPcvr, TrafficDensityMode::Normal, 1);
	const ClusterSpawnQuota low4pQuest = ComputeClusterSpawnQuota(HostTier::StandaloneHeadset, TrafficDensityMode::Low, 4);
	QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
	QuestTrafficVisibility::ClearMultiplayerClusterCaps();

	assert(low1p.perClientVehicles == 8 && low1p.perClientPeds == 8);
	assert(normal1p.perClientVehicles == 16 && normal1p.perClientPeds == 16);
	assert(low4pQuest.perClientVehicles == 5 && low4pQuest.perClientPeds == 6);

	const ArenaBounds redLight = GetArenaBounds(ArenaMapId::RedLight);
	const Vec3 spawnPos{ redLight.centerX, redLight.centerY, redLight.streetZ };
	std::vector<AmbientEntityCandidate> cands;

	// 3 peds + 2 cars inside 12 m spawn bubble (handles 0..2 peds, 100..101 cars)
	for(int i = 0; i < 3; ++i)
		cands.push_back({ i, false, false, { spawnPos.x + 3.0f + i * 2.5f, spawnPos.y, spawnPos.z } });
	for(int i = 0; i < 2; ++i)
		cands.push_back({ 100 + i, true, false, { spawnPos.x, spawnPos.y + 5.0f + i * 4.0f, spawnPos.z } });

	// 2 peds + 2 cars between 16 m and 20 m (handles 10..11 peds, 110..111 cars)
	cands.push_back({ 10, false, false, { spawnPos.x + 16.0f, spawnPos.y, spawnPos.z } });
	cands.push_back({ 11, false, false, { spawnPos.x + 19.0f, spawnPos.y, spawnPos.z } });
	cands.push_back({ 110, true, false, { spawnPos.x - 16.0f, spawnPos.y, spawnPos.z } });
	cands.push_back({ 111, true, false, { spawnPos.x - 19.5f, spawnPos.y, spawnPos.z } });

	// 2 cops + 2 police cars inside arena at 35..40 m (handles 20..21 peds, 120..121 cars)
	cands.push_back({ 20, false, true, { spawnPos.x + 35.0f, spawnPos.y, spawnPos.z } });
	cands.push_back({ 21, false, true, { spawnPos.x + 38.0f, spawnPos.y, spawnPos.z } });
	cands.push_back({ 120, true, true, { spawnPos.x - 35.0f, spawnPos.y, spawnPos.z } });
	cands.push_back({ 121, true, true, { spawnPos.x - 39.0f, spawnPos.y, spawnPos.z } });

	// 3 peds + 2 cars outside bounded Red Light District radius (handles 30..32 peds, 130..131 cars)
	for(int i = 0; i < 3; ++i)
		cands.push_back({ 30 + i, false, false, { spawnPos.x + redLight.radiusMeters + 30.0f + i * 5.0f, spawnPos.y, spawnPos.z } });
	for(int i = 0; i < 2; ++i)
		cands.push_back({ 130 + i, true, false, { spawnPos.x, spawnPos.y + redLight.radiusMeters + 40.0f + i * 5.0f, spawnPos.z } });

	// 20 civilian peds (handles 40..59) + 16 civilian cars (handles 140..155) from 28 m to 145 m inside arena
	for(int i = 0; i < 20; ++i)
		cands.push_back({ 40 + i, false, false, { spawnPos.x + 28.0f + i * 5.5f, spawnPos.y + 4.0f, spawnPos.z } });
	for(int i = 0; i < 16; ++i)
		cands.push_back({ 140 + i, true, false, { spawnPos.x - (28.0f + i * 6.5f), spawnPos.y - 4.0f, spawnPos.z } });

	// Low density (1p Desktop): 30 total peds -> keep 8 closest valid (handles 40..47), cull 22;
	// 24 total cars -> keep 8 closest valid (handles 140..147), cull 16.
	const AmbientCullPlan lowPlan = SelectAmbientEntitiesToCull(
		TrafficDensityMode::Low, WantedPolicy::Disabled, ArenaMapId::RedLight,
		spawnPos, HostTier::DesktopPcvr, 1, /*clearSpawnBubble=*/true, cands);
	assert(lowPlan.pedHandlesToCull.size() == 30u - 8u);
	assert(lowPlan.vehicleHandlesToCull.size() == 24u - 8u);

	std::unordered_set<int32_t> lowCulledPeds(lowPlan.pedHandlesToCull.begin(), lowPlan.pedHandlesToCull.end());
	std::unordered_set<int32_t> lowCulledCars(lowPlan.vehicleHandlesToCull.begin(), lowPlan.vehicleHandlesToCull.end());
	// Bubble (<22 m), cops, out-of-arena, and farthest beyond quota must all be culled:
	assert(lowCulledPeds.count(0) && lowCulledPeds.count(10) && lowCulledPeds.count(20) && lowCulledPeds.count(30) && lowCulledPeds.count(59));
	assert(!lowCulledPeds.count(40) && !lowCulledPeds.count(47) && lowCulledPeds.count(48));
	assert(lowCulledCars.count(100) && lowCulledCars.count(110) && lowCulledCars.count(120) && lowCulledCars.count(130) && lowCulledCars.count(155));
	assert(!lowCulledCars.count(140) && !lowCulledCars.count(147));

	// Low density (4p StandaloneHeadset): trims further to 6 peds and 5 cars.
	const AmbientCullPlan low4pPlan = SelectAmbientEntitiesToCull(
		TrafficDensityMode::Low, WantedPolicy::Disabled, ArenaMapId::RedLight,
		spawnPos, HostTier::StandaloneHeadset, 4, /*clearSpawnBubble=*/true, cands);
	assert(low4pPlan.pedHandlesToCull.size() == 30u - 6u);
	assert(low4pPlan.vehicleHandlesToCull.size() == 24u - 5u);

	// Normal density (1p Desktop): 14 m bubble (0..2, 100..101), cops (20..21, 120..121),
	// out-of-arena (30..32, 130..131) culled; 16..20 m ring (10..11, 110..111) survives;
	// surviving pool: 22 peds (> 16 quota -> 6 farthest culled) and 18 cars (> 16 quota -> 2 farthest culled).
	const AmbientCullPlan normalPlan = SelectAmbientEntitiesToCull(
		TrafficDensityMode::Normal, WantedPolicy::Disabled, ArenaMapId::RedLight,
		spawnPos, HostTier::DesktopPcvr, 1, /*clearSpawnBubble=*/true, cands);
	assert(normalPlan.pedHandlesToCull.size() == 30u - 16u);
	assert(normalPlan.vehicleHandlesToCull.size() == 24u - 16u);
	std::unordered_set<int32_t> normalCulledPeds(normalPlan.pedHandlesToCull.begin(), normalPlan.pedHandlesToCull.end());
	std::unordered_set<int32_t> normalCulledCars(normalPlan.vehicleHandlesToCull.begin(), normalPlan.vehicleHandlesToCull.end());
	assert(!normalCulledPeds.count(10) && !normalCulledPeds.count(53) && normalCulledPeds.count(54) && !normalCulledCars.count(110));
	assert(normalCulledCars.count(154) && normalCulledCars.count(155));

	std::printf("  [PASS] Partial Low/Normal ambient despawn honors spawn bubble, cops, arena bounds, and tier quotas\n");
}

} // namespace

int main()
{
	std::printf("Running street-level safe spawn resolver tests...\n");
	TestAllNineArenasHaveValidInBoundsStreetSeeds();
	TestHollowBuildingRejectionAndOpenSkyPathSnap();
	TestHighElevationCrossIslandAndWaterAndBlockedSidewalk();
	TestElTrainOverpassPass2Fallback();
	TestAmbientCullTrafficOffDespawnsAll();
	TestAmbientCullPartialLowAndNormalQuotas();
	std::printf("All street-level safe spawn resolver tests PASSED.\n");
	return 0;
}
