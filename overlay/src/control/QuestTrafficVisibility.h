#pragma once

#include <atomic>

// Traffic and pedestrian population use full-circle VR rings decoupled from
// the 2.0x vehicle/world LOD floor so 100% matches stock re3 street density
// without visible pop-in on head turns.
namespace QuestTrafficVisibility {
inline std::atomic<bool> &MultiplayerNoTrafficFlag()
{
	static std::atomic<bool> flag{ false };
	return flag;
}

inline void SetMultiplayerNoTraffic(bool enabled)
{
	MultiplayerNoTrafficFlag().store(enabled, std::memory_order_relaxed);
}

inline bool IsMultiplayerNoTraffic()
{
	return MultiplayerNoTrafficFlag().load(std::memory_order_relaxed);
}

inline std::atomic<bool> &MultiplayerClusterCapsActiveFlag()
{
	static std::atomic<bool> flag{ false };
	return flag;
}

inline std::atomic<int> &MultiplayerMaxCarsCap()
{
	static std::atomic<int> cap{ 0 };
	return cap;
}

inline std::atomic<int> &MultiplayerMaxPedsCap()
{
	static std::atomic<int> cap{ 0 };
	return cap;
}

inline void SetMultiplayerClusterCaps(bool active, int maxCars, int maxPeds)
{
	MultiplayerMaxCarsCap().store(maxCars > 0 ? maxCars : 0, std::memory_order_relaxed);
	MultiplayerMaxPedsCap().store(maxPeds > 0 ? maxPeds : 0, std::memory_order_relaxed);
	MultiplayerClusterCapsActiveFlag().store(active, std::memory_order_relaxed);
}

inline void ClearMultiplayerClusterCaps()
{
	MultiplayerClusterCapsActiveFlag().store(false, std::memory_order_relaxed);
	MultiplayerMaxCarsCap().store(0, std::memory_order_relaxed);
	MultiplayerMaxPedsCap().store(0, std::memory_order_relaxed);
}

inline bool HasMultiplayerClusterCaps()
{
	return MultiplayerClusterCapsActiveFlag().load(std::memory_order_relaxed);
}
static constexpr float kVrLodFloor = 2.0f;
static constexpr float kVehicleRingScale = 1.35f;
static constexpr float kPedRingScale = 1.25f;
static constexpr float kVehicleDensityCalibration = 1.65f;
static constexpr float kPedDensityCalibration = 1.25f;
static constexpr int kVehiclePoolAmbientReserve = 24;

static constexpr float kOccludedSpawnDistance = 75.0f;
static constexpr float kOccludedMinPlayerDistance = 55.0f;
static constexpr float kOccludedMaxPlayerDistance = 115.0f;
static constexpr float kOccludedMinCameraDistance = 50.0f;

inline float Scale(float generationMultiplier)
{
	return generationMultiplier > kVrLodFloor
		? kVehicleRingScale * (generationMultiplier / kVrLodFloor)
		: kVehicleRingScale;
}

inline float PedScale(float generationMultiplier)
{
	return generationMultiplier > kVrLodFloor
		? kPedRingScale * (generationMultiplier / kVrLodFloor)
		: kPedRingScale;
}

inline float SpawnDistance(float generationMultiplier, bool occludedNear = false)
{
	return occludedNear ? kOccludedSpawnDistance : 120.0f * Scale(generationMultiplier);
}

inline float RetentionDistance(float generationMultiplier)
{
	return 130.0f * Scale(generationMultiplier);
}

inline bool CanSpawn(float playerDistance, float cameraDistance, float generationMultiplier,
                     bool occludedByBuilding = false)
{
	if(IsMultiplayerNoTraffic())
		return false;
	const float scale = Scale(generationMultiplier);
	if(playerDistance >= 110.0f * scale && playerDistance <= 130.0f * scale &&
	   cameraDistance >= 90.0f * scale)
		return true;
	return occludedByBuilding &&
		playerDistance >= kOccludedMinPlayerDistance &&
		playerDistance <= kOccludedMaxPlayerDistance &&
		cameraDistance >= kOccludedMinCameraDistance;
}

inline float CarMultiplierFromPercent(int percent)
{
	return (percent / 100.0f) * kVehicleDensityCalibration;
}

inline float PedMultiplierFromPercent(int percent)
{
	return (percent / 100.0f) * kPedDensityCalibration;
}

inline int CarPercentFromMultiplier(float multiplier)
{
	return (int)((multiplier / kVehicleDensityCalibration) * 100.0f + 0.5f);
}

inline int PedPercentFromMultiplier(float multiplier)
{
	return (int)((multiplier / kPedDensityCalibration) * 100.0f + 0.5f);
}

inline int MaxCarsFromPercent(int percent)
{
	if(IsMultiplayerNoTraffic())
		return 0;
	int count = percent <= 0 ? 0 : (int)(12.0f * CarMultiplierFromPercent(percent) + 0.5f);
	if(HasMultiplayerClusterCaps()){
		const int cap = MultiplayerMaxCarsCap().load(std::memory_order_relaxed);
		if(cap <= 0) return 0;
		if(count > cap) count = cap;
	}
	return count;
}

inline int MaxPedsFromPercent(int percent)
{
	if(IsMultiplayerNoTraffic())
		return 0;
	int count = percent <= 0 ? 0 : (int)(25.0f * PedMultiplierFromPercent(percent) + 0.5f);
	if(HasMultiplayerClusterCaps()){
		const int cap = MultiplayerMaxPedsCap().load(std::memory_order_relaxed);
		if(cap <= 0) return 0;
		if(count > cap) count = cap;
	}
	return count;
}
}
