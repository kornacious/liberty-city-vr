#include <cassert>
#include <cmath>
#include <initializer_list>
#include "../../../overlay/src/control/QuestTrafficVisibility.h"

int main()
{
	using namespace QuestTrafficVisibility;
	for(float multiplier : {0.5f, 1.0f, 1.5f, 2.0f, 3.0f}){
		const float scale = multiplier > kVrLodFloor
			? kVehicleRingScale * (multiplier / kVrLodFloor)
			: kVehicleRingScale;
		const float pedScale = multiplier > kVrLodFloor
			? kPedRingScale * (multiplier / kVrLodFloor)
			: kPedRingScale;
		assert(std::fabs(Scale(multiplier) - scale) < 1e-5f);
		assert(std::fabs(PedScale(multiplier) - pedScale) < 1e-5f);
		assert(std::fabs(SpawnDistance(multiplier) - 120.0f * scale) < 1e-4f);
		assert(SpawnDistance(multiplier, true) == kOccludedSpawnDistance);

		// Unoccluded near spawns are never allowed, even on head turns.
		assert(!CanSpawn(40.0f, 40.0f, multiplier, false));
		assert(!CanSpawn(75.0f, 75.0f, multiplier, false));
		assert(!CanSpawn(109.0f * scale, 120.0f * scale, multiplier, false));
		assert(!CanSpawn(131.0f * scale, 120.0f * scale, multiplier, false));
		assert(!CanSpawn(120.0f * scale, 89.0f * scale, multiplier, false));

		// Visible full-circle spawn ring.
		assert(CanSpawn(110.0f * scale, 90.0f * scale, multiplier, false));
		assert(CanSpawn(130.0f * scale, 90.0f * scale, multiplier, false));
		for(int degrees = 0; degrees < 360; ++degrees){
			const float angle = degrees * 0.01745329252f;
			const float x = SpawnDistance(multiplier) * std::cos(angle);
			const float y = SpawnDistance(multiplier) * std::sin(angle);
			const float distance = std::sqrt(x*x + y*y);
			assert(CanSpawn(distance, distance, multiplier, false));
			assert(distance < RetentionDistance(multiplier));
		}

		// Building-occluded near spawns require safe distance and true occlusion.
		assert(CanSpawn(75.0f, 75.0f, multiplier, true));
		assert(CanSpawn(55.0f, 50.0f, multiplier, true));
		assert(CanSpawn(115.0f, 50.0f, multiplier, true));
		assert(!CanSpawn(54.0f, 60.0f, multiplier, true));
		assert(!CanSpawn(75.0f, 49.0f, multiplier, true));
		assert(!CanSpawn(116.0f, 116.0f, multiplier, true));

		// Retention stays above stock 130 m and below the old 260 m dilution at 2.0x.
		assert(RetentionDistance(multiplier) >= 130.0f);
		if(multiplier <= kVrLodFloor)
			assert(RetentionDistance(multiplier) < 200.0f);
	}

	// 100% calibration matches stock re3 spatial density in the calibrated rings
	// and round-trips cleanly through the profiler percentage helpers.
	assert(MaxCarsFromPercent(0) == 0);
	assert(MaxPedsFromPercent(0) == 0);
	assert(MaxCarsFromPercent(100) == 20);
	assert(MaxPedsFromPercent(100) == 31);
	assert(CarPercentFromMultiplier(CarMultiplierFromPercent(100)) == 100);
	assert(PedPercentFromMultiplier(PedMultiplierFromPercent(100)) == 100);
	assert(CarPercentFromMultiplier(CarMultiplierFromPercent(0)) == 0);
	assert(PedPercentFromMultiplier(PedMultiplierFromPercent(0)) == 0);
	// 300% stays within NUMVEHICLES (110) / NUMPEDS (140) with ambient reserves.
	assert(MaxCarsFromPercent(300) <= 110 - kVehiclePoolAmbientReserve);
	assert(MaxPedsFromPercent(300) <= 140 - 24);
}
