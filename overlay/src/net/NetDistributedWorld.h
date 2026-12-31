#pragma once
#ifndef LIBERTYVR_NET_DISTRIBUTED_WORLD_H
#define LIBERTYVR_NET_DISTRIBUTED_WORLD_H

#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lcvr::net {

// ============================================================================
// 1. Replica Range Hysteresis & Unbuilt-Spot Collision Guard
// ============================================================================
// Replicas beyond kReplicaDropDistMeters destroy their local CPed/CVehicle pool
// object (freeing native GTA III density counters so distant players generate
// full local crowds), while retaining their lightweight network metadata row.

constexpr float kReplicaBuildDistMeters = 160.0f;
constexpr float kReplicaDropDistMeters = 200.0f;

constexpr float kUnbuiltCarSpanMeters = 3.0f;
constexpr float kUnbuiltPedSpanMeters = 1.0f;
constexpr float kUnbuiltCarNoteMeters = 300.0f;
constexpr float kUnbuiltPedNoteMeters = 150.0f;
constexpr size_t kMaxUnbuiltNotedSpots = 64u;

inline bool ReplicaInRange(bool wasBuilt, float dx, float dy)
{
	const float d2 = dx * dx + dy * dy;
	const float limit = wasBuilt ? kReplicaDropDistMeters : kReplicaBuildDistMeters;
	return d2 <= limit * limit;
}

inline bool UnbuiltWorthNoting(bool isVehicle, float dx, float dy)
{
	const float limit = isVehicle ? kUnbuiltCarNoteMeters : kUnbuiltPedNoteMeters;
	return (dx * dx + dy * dy) <= (limit * limit);
}

inline bool SpotTakenByUnbuilt(const Vec3 &at, float radius,
                               bool checkVehicles, bool checkPeds,
                               const Vec3 *unbuiltCars, size_t carCount,
                               const Vec3 *unbuiltPeds, size_t pedCount)
{
	if(!(radius >= 0.0f))
		return false;
	auto touches = [&](const Vec3 &p, float reach) -> bool {
		const float dx = p.x - at.x;
		const float dy = p.y - at.y;
		return (dx * dx + dy * dy) < (reach * reach);
	};
	if(checkVehicles && unbuiltCars != nullptr){
		for(size_t i = 0; i < carCount; ++i){
			if(touches(unbuiltCars[i], radius + kUnbuiltCarSpanMeters))
				return true;
		}
	}
	if(checkPeds && unbuiltPeds != nullptr){
		for(size_t i = 0; i < pedCount; ++i){
			if(touches(unbuiltPeds[i], radius + kUnbuiltPedSpanMeters))
				return true;
		}
	}
	return false;
}

// ============================================================================
// 2. Credit-Based Round-Robin Ambient Stream Scheduler (StreamPick)
// ============================================================================
// Ranks hosted ambient peds & cars by distance to the NEAREST OTHER PLAYER so
// close entities stream every tick and mid/far entities take fair turns without
// blowing through mobile/Quest Wi-Fi bandwidth.

struct AmbientStreamCandidate {
	uint16_t entityId = kInvalidEntityId;
	Vec3 position{};
	float credit = 0.0f;
	bool neverSent = true;
	bool urgentStateChanged = false; // seat, siren, horn, fire, health, death
	bool lowPriority = false;        // seated ped or dead corpse
};

inline float ComputeAmbientStreamWeight(const Vec3 &entityPos,
                                        bool lowPriority,
                                        const std::vector<Vec3> &otherPlayerPositions)
{
	if(lowPriority || otherPlayerPositions.empty())
		return 1.0f;
	float minDistSq = 1e20f;
	for(const Vec3 &p : otherPlayerPositions){
		const float dx = entityPos.x - p.x;
		const float dy = entityPos.y - p.y;
		const float d2 = dx * dx + dy * dy;
		if(d2 < minDistSq)
			minDistSq = d2;
	}
	const float dist = std::sqrt(minDistSq);
	if(dist <= 40.0f)
		return 8.0f;
	return std::clamp(320.0f / dist, 1.0f, 8.0f);
}

// Advances credits on all candidates and returns indices of up to `maxBatch`
// candidates to transmit on this tick, resetting selected credits to 0.
inline std::vector<size_t> PickAmbientStreamBatch(std::vector<AmbientStreamCandidate> &candidates,
                                                  const std::vector<Vec3> &otherPlayerPositions,
                                                  size_t maxBatch)
{
	std::vector<size_t> picked;
	if(candidates.empty() || maxBatch == 0u)
		return picked;

	struct ScoredIdx {
		size_t idx = 0;
		bool urgent = false;
		float credit = 0.0f;
	};
	std::vector<ScoredIdx> order;
	order.reserve(candidates.size());
	for(size_t i = 0; i < candidates.size(); ++i){
		auto &c = candidates[i];
		const float w = ComputeAmbientStreamWeight(c.position, c.lowPriority, otherPlayerPositions);
		c.credit += w;
		order.push_back({ i, c.neverSent || c.urgentStateChanged, c.credit });
	}

	std::sort(order.begin(), order.end(), [&](const ScoredIdx &a, const ScoredIdx &b) {
		if(a.urgent != b.urgent) return a.urgent;
		if(a.credit != b.credit) return a.credit > b.credit;
		return candidates[a.idx].entityId < candidates[b.idx].entityId;
	});

	const size_t take = std::min(maxBatch, order.size());
	picked.reserve(take);
	for(size_t k = 0; k < take; ++k){
		const size_t idx = order[k].idx;
		picked.push_back(idx);
		candidates[idx].credit = 0.0f;
		candidates[idx].neverSent = false;
		candidates[idx].urgentStateChanged = false;
	}
	return picked;
}

// ============================================================================
// 3. Ownership Adoption (Handoff on Distance Reap / Leave / Island Change)
// ============================================================================

constexpr float kMaxAmbientAdoptDistMeters = 180.0f;

enum class AmbientPedKind : uint8_t {
	Civilian = 0,
	Cop = 1,
	Medic = 2,
	Fireman = 3,
	WaveEnemy = 4
};

enum class AdoptPlan : uint8_t {
	Convert = 0,       // Turn replica directly into a native hosted entity
	Release = 1,       // Cannot adopt; release / despawn cleanly
	KeepForClaim = 2,  // Local player is already claiming the driver seat
	RebuildAsCop = 3   // Cop replica handed over for our stars: rebuild as native CCopPed
};

struct AdoptPeerCandidate {
	uint8_t playerId = kInvalidPlayerId;
	Vec3 position{};
	bool active = true;
};

inline uint8_t SelectBestAdopter(const Vec3 &entityPos,
                                 uint8_t excludedOwnerId,
                                 const std::vector<AdoptPeerCandidate> &peers,
                                 float maxDistMeters = kMaxAmbientAdoptDistMeters)
{
	uint8_t bestId = kInvalidPlayerId;
	float bestDistSq = maxDistMeters * maxDistMeters;
	for(const auto &p : peers){
		if(!p.active || p.playerId == kInvalidPlayerId || p.playerId == excludedOwnerId)
			continue;
		const float dx = entityPos.x - p.position.x;
		const float dy = entityPos.y - p.position.y;
		const float d2 = dx * dx + dy * dy;
		if(d2 < bestDistSq || (d2 == bestDistSq && p.playerId < bestId)){
			bestDistSq = d2;
			bestId = p.playerId;
		}
	}
	return bestId;
}

inline AdoptPlan PlanPedAdoption(bool haveRow, bool haveBuiltReplica, bool dead,
                                 AmbientPedKind pedKind, bool pursuitHandover = false,
                                 bool allowNonCivConvert = false)
{
	if(!haveRow || !haveBuiltReplica || dead)
		return AdoptPlan::Release;
	if(pursuitHandover && pedKind == AmbientPedKind::Cop)
		return AdoptPlan::RebuildAsCop;
	if(pedKind != AmbientPedKind::Civilian){
		if(allowNonCivConvert && pedKind != AmbientPedKind::WaveEnemy)
			return (pedKind == AmbientPedKind::Cop) ? AdoptPlan::RebuildAsCop : AdoptPlan::Convert;
		return AdoptPlan::Release;
	}
	return AdoptPlan::Convert;
}

inline AdoptPlan PlanCarAdoption(bool haveRow, bool haveBuiltReplica,
                                 bool destroyed, bool localPlayerAtWheel)
{
	if(!haveRow || !haveBuiltReplica || destroyed)
		return AdoptPlan::Release;
	if(localPlayerAtWheel)
		return AdoptPlan::KeepForClaim;
	return AdoptPlan::Convert;
}

// ============================================================================
// 4. Native Vehicle Status & AI Suppression Policy (Never STATUS_SIMPLE!)
// ============================================================================

constexpr uint8_t kVehStatusPlayer = 0u;
constexpr uint8_t kVehStatusSimple = 2u;
constexpr uint8_t kVehStatusPhysics = 3u;
constexpr uint8_t kVehStatusAbandoned = 4u;
constexpr uint8_t kVehStatusWrecked = 5u;
constexpr uint8_t kVehStatusPlayerDisabled = 11u;

constexpr uint8_t kCarMissionNone = 0u;
constexpr uint8_t kCarMissionCruise = 1u;
constexpr uint8_t kTempActionNone = 0u;

// Status to leave a vehicle in after seating a ped:
// - Wrecked stays wrecked.
// - Driver seat (seat 0) becomes STATUS_PHYSICS (authentic carjack, brake lights, sirens).
// - Passenger seats (1..3) preserve existing status.
inline constexpr uint8_t StatusAfterSeating(uint8_t beforeStatus, bool isDriverSeat)
{
	if(beforeStatus == kVehStatusWrecked)
		return kVehStatusWrecked;
	return isDriverSeat ? kVehStatusPhysics : beforeStatus;
}

// Returns false for remote-owned STATUS_PHYSICS copies so local CCarAI /
// SteerAICarWithPhysics / SteerAIBoatWithPhysics never fight the owner's inputs.
inline constexpr bool CarAiMayRun(uint8_t status, bool isRemoteCopy, bool localPlayerDrives)
{
	if(status != kVehStatusPhysics)
		return true;
	return !isRemoteCopy || localPlayerDrives;
}

// Returns true when a locally owned vehicle's native AutoPilot (m_nCarMission,
// m_nTempAction, m_nCruiseSpeed, STATUS_PHYSICS) is driven by a mission script,
// garage sequence, or in-game cutscene (e.g. Cipriani's Chauffeur driving out of
// Joey's garage) and must NOT be cleared when a player occupies or owns the car.
// Leftover ambient traffic cruise (MISSION_CRUISE with no temp action during
// normal gameplay) still returns false so hijacked traffic never drives off driverless.
inline constexpr bool ShouldPreserveLocalScriptedAutopilot(
    uint8_t status,
    uint8_t carMission,
    uint8_t tempAction,
    bool isMissionVehicle,
    bool playerControlDisabled,
    bool widescreenOrCutscene)
{
	if(tempAction != kTempActionNone)
		return true;
	if(status == kVehStatusPlayerDisabled)
		return true;
	const bool hasScriptedMission =
		(carMission != kCarMissionNone && carMission != kCarMissionCruise);
	if(hasScriptedMission && (isMissionVehicle || widescreenOrCutscene || playerControlDisabled))
		return true;
	if((widescreenOrCutscene || playerControlDisabled) &&
	   (carMission != kCarMissionNone || isMissionVehicle))
		return true;
	return false;
}

// ============================================================================
// 5. Police Density Counter Room & Cop Handover Policy
// ============================================================================

constexpr float kCopHandoverPeerDistMeters = 30.0f;
constexpr float kCopHandoverHostMarginMeters = 25.0f;
constexpr uint32_t kCopHandoverCooldownMs = 10000u;

struct CopHandoverPeer {
	uint8_t playerId = kInvalidPlayerId;
	Vec3 position{};
	uint8_t wantedStars = 0;
	bool active = true;
};

// Decides whether a cop / police car hosted by `hostId` should be handed over to
// a wanted peer standing close to it so that peer's native CCopPed chases them.
inline uint8_t DecideCopHandoverTarget(const Vec3 &copPos,
                                       uint8_t hostId,
                                       uint8_t hostWantedStars,
                                       const Vec3 &hostPos,
                                       const std::vector<CopHandoverPeer> &peers,
                                       uint32_t lastHandoverMs,
                                       uint32_t nowMs)
{
	if(lastHandoverMs != 0u && nowMs >= lastHandoverMs &&
	   (nowMs - lastHandoverMs) < kCopHandoverCooldownMs)
		return kInvalidPlayerId;

	const float hostDist = std::hypot(copPos.x - hostPos.x, copPos.y - hostPos.y);
	uint8_t bestPeer = kInvalidPlayerId;
	float bestDist = kCopHandoverPeerDistMeters;

	for(const auto &p : peers){
		if(!p.active || p.playerId == kInvalidPlayerId || p.playerId == hostId)
			continue;
		if(p.wantedStars == 0u)
			continue;
		const float d = std::hypot(copPos.x - p.position.x, copPos.y - p.position.y);
		if(d > kCopHandoverPeerDistMeters)
			continue;
		if(hostWantedStars > 0u && hostDist <= d + kCopHandoverHostMarginMeters)
			continue;
		if(d < bestDist || (d == bestDist && p.playerId < bestPeer)){
			bestDist = d;
			bestPeer = p.playerId;
		}
	}
	return bestPeer;
}

inline int32_t CopsTheGateSees(int32_t ownCops, uint32_t builtCopReplicas)
{
	const int32_t safeOwn = std::max<int32_t>(0, ownCops);
	const uint32_t clamped = std::min<uint32_t>(builtCopReplicas, 1024u);
	return safeOwn + static_cast<int32_t>(clamped);
}

inline bool PoliceCarDue(int32_t wantedLevel, int32_t lawCars, uint8_t maxLawCars,
                         uint8_t currentCops, uint8_t maxCops,
                         uint32_t nowMs, uint32_t lastLawCarMs)
{
	if(wantedLevel <= 1)
		return false;
	if(lawCars >= static_cast<int32_t>(maxLawCars))
		return false;
	if(currentCops >= maxCops)
		return false;
	if(wantedLevel > 3)
		return true;
	if(wantedLevel > 2 && nowMs > lastLawCarMs + 5000u)
		return true;
	return nowMs > lastLawCarMs + 8000u;
}

struct TrafficRoomForPoliceAdjustment {
	int32_t randomDelta = 0;
	int32_t lawDelta = 0;
	int32_t capDelta = 0;
	bool Any() const { return randomDelta != 0 || lawDelta != 0 || capDelta != 0; }
};

inline TrafficRoomForPoliceAdjustment ComputeTrafficRoomForPolice(int32_t replicaRandomCars,
                                                                  int32_t replicaLawCars,
                                                                  int32_t numRandomCars,
                                                                  int32_t numLawCars,
                                                                  int32_t wantedLevel,
                                                                  uint8_t maxLawCars,
                                                                  uint8_t currentCops,
                                                                  uint8_t maxCops,
                                                                  uint32_t nowMs,
                                                                  uint32_t lastLawCarMs)
{
	TrafficRoomForPoliceAdjustment out{};
	if(replicaRandomCars <= 0 && replicaLawCars <= 0)
		return out;
	const int32_t law = std::clamp(replicaLawCars, 0, std::max<int32_t>(0, numLawCars));
	if(!PoliceCarDue(wantedLevel, numLawCars - law, maxLawCars, currentCops, maxCops, nowMs, lastLawCarMs))
		return out;
	out.randomDelta = std::clamp(replicaRandomCars, 0, std::max<int32_t>(0, numRandomCars));
	out.lawDelta = law;
	out.capDelta = out.randomDelta + out.lawDelta;
	return out;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_DISTRIBUTED_WORLD_H
