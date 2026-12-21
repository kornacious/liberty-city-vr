#pragma once
#ifndef LIBERTYVR_NET_AOI_RELEVANCY_H
#define LIBERTYVR_NET_AOI_RELEVANCY_H

#include "NetOwnership.h"
#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace lcvr {
namespace net {

struct AoiTierProfile {
	float proximity30HzMeters = 35.0f;   // 30 Hz high-precision active bubble around each player
	float nearRadiusMeters = 65.0f;      // Guaranteed cross-platform parity ring (Quest == PCVR)
	float midRadiusMeters = 155.0f;      // 15 Hz mid-range traffic & street life
	float farRadiusMeters = 260.0f;      // 5 Hz far horizon (PCVR) / culled earlier on Standalone
	float exitHysteresisMeters = 25.0f;  // Hysteresis margin preventing spawn/despawn thrashing
	float highPriorityRadiusMeters = 650.0f; // Player-occupied vehicles, owned entities, pursuits & wave targets
	uint16_t maxAmbientPeds = 44u;
	uint16_t maxAmbientVehicles = 28u;
};

inline AoiTierProfile ComputeAoiTierProfile(HostTier tier)
{
	AoiTierProfile p{};
	if(tier == HostTier::StandaloneHeadset){
		p.proximity30HzMeters = 35.0f;
		p.nearRadiusMeters = 65.0f;
		p.midRadiusMeters = 120.0f;
		p.farRadiusMeters = 150.0f;
		p.exitHysteresisMeters = 25.0f;
		p.highPriorityRadiusMeters = 650.0f;
		p.maxAmbientPeds = 22u;
		p.maxAmbientVehicles = 14u;
	}else if(tier == HostTier::DedicatedServer){
		p.proximity30HzMeters = 35.0f;
		p.nearRadiusMeters = 65.0f;
		p.midRadiusMeters = 165.0f;
		p.farRadiusMeters = 260.0f;
		p.exitHysteresisMeters = 25.0f;
		p.highPriorityRadiusMeters = 650.0f;
		p.maxAmbientPeds = 64u;
		p.maxAmbientVehicles = 40u;
	}else{
		// HostTier::DesktopPcvr
		p.proximity30HzMeters = 35.0f;
		p.nearRadiusMeters = 65.0f;
		p.midRadiusMeters = 155.0f;
		p.farRadiusMeters = 260.0f;
		p.exitHysteresisMeters = 25.0f;
		p.highPriorityRadiusMeters = 650.0f;
		p.maxAmbientPeds = 44u;
		p.maxAmbientVehicles = 28u;
	}
	return p;
}

inline uint32_t ComputeAoiSnapshotIntervalMs(HostTier tier, float distSq, bool highPriorityOrBoosted)
{
	const AoiTierProfile p = ComputeAoiTierProfile(tier);
	if(highPriorityOrBoosted || distSq <= p.proximity30HzMeters * p.proximity30HzMeters)
		return 30u; // ~30 Hz for nearby/active/player-occupied entities
	if(distSq <= p.midRadiusMeters * p.midRadiusMeters)
		return 64u; // ~15 Hz mid-range traffic
	return 195u;    // ~5 Hz far horizon
}

struct AoiCandidate {
	uint16_t entityId = kInvalidEntityId;
	NetEntityKind kind = NetEntityKind::Vehicle;
	Vec3 position{};
	bool highPriority = false; // Player-occupied vehicle, owned by this peer, wave target, or promoted close entity
	bool currentlyKnown = false;
};

struct AoiRelevancyDiff {
	std::vector<uint16_t> toSpawn;
	std::vector<uint16_t> toDespawn;
	std::unordered_set<uint16_t> relevant;
};

inline AoiRelevancyDiff EvaluatePeerAoiRelevancy(HostTier tier,
                                                 const Vec3 &observerPos,
                                                 const std::vector<AoiCandidate> &candidates)
{
	const AoiTierProfile prof = ComputeAoiTierProfile(tier);
	const float nearSq = prof.nearRadiusMeters * prof.nearRadiusMeters;
	const float farEnterSq = prof.farRadiusMeters * prof.farRadiusMeters;
	const float farExitSq = (prof.farRadiusMeters + prof.exitHysteresisMeters) *
	                        (prof.farRadiusMeters + prof.exitHysteresisMeters);
	const float prioEnterSq = prof.highPriorityRadiusMeters * prof.highPriorityRadiusMeters;
	const float prioExitSq = (prof.highPriorityRadiusMeters + prof.exitHysteresisMeters) *
	                         (prof.highPriorityRadiusMeters + prof.exitHysteresisMeters);

	struct ScoredAmbient {
		uint16_t entityId;
		float sortScore;
		bool inNearRing;
	};
	std::vector<ScoredAmbient> ambientVehs;
	std::vector<ScoredAmbient> ambientPeds;
	ambientVehs.reserve(candidates.size());
	ambientPeds.reserve(candidates.size());

	AoiRelevancyDiff diff{};
	diff.relevant.reserve(candidates.size());

	for(const auto &c : candidates){
		const float dx = c.position.x - observerPos.x;
		const float dy = c.position.y - observerPos.y;
		const float distSq = dx * dx + dy * dy;

		if(c.highPriority){
			const float limSq = c.currentlyKnown ? prioExitSq : prioEnterSq;
			if(distSq <= limSq)
				diff.relevant.insert(c.entityId);
			continue;
		}

		const float limSq = c.currentlyKnown ? farExitSq : farEnterSq;
		if(distSq > limSq)
			continue;

		// Give already-known entities a small distance stickiness bonus so boundary swaps don't thrash.
		const float stickiness = c.currentlyKnown ? -225.0f : 0.0f;
		const ScoredAmbient sc{ c.entityId, distSq + stickiness, distSq <= nearSq };
		if(c.kind == NetEntityKind::Vehicle)
			ambientVehs.push_back(sc);
		else if(c.kind == NetEntityKind::AmbientPed)
			ambientPeds.push_back(sc);
		else
			diff.relevant.insert(c.entityId);
	}

	auto selectByBudget = [&](std::vector<ScoredAmbient> &list, uint16_t budget) {
		std::sort(list.begin(), list.end(), [](const ScoredAmbient &a, const ScoredAmbient &b) {
			if(a.inNearRing != b.inNearRing) return a.inNearRing > b.inNearRing;
			if(a.sortScore != b.sortScore) return a.sortScore < b.sortScore;
			return a.entityId < b.entityId;
		});
		const size_t hardNearSafetyCap = static_cast<size_t>(budget) * 2u;
		size_t kept = 0;
		for(const auto &sc : list){
			// Guarantee 100% parity inside the near gameplay ring (0..65 m) across all device tiers
			// while enforcing the tier budget for mid/far ambient traffic.
			if(kept < budget || (sc.inNearRing && kept < hardNearSafetyCap)){
				diff.relevant.insert(sc.entityId);
				++kept;
			}
		}
	};

	selectByBudget(ambientVehs, prof.maxAmbientVehicles);
	selectByBudget(ambientPeds, prof.maxAmbientPeds);

	for(const auto &c : candidates){
		const bool want = diff.relevant.find(c.entityId) != diff.relevant.end();
		if(want && !c.currentlyKnown)
			diff.toSpawn.push_back(c.entityId);
		else if(!want && c.currentlyKnown)
			diff.toDespawn.push_back(c.entityId);
	}
	return diff;
}

} // namespace net
} // namespace lcvr

#endif // LIBERTYVR_NET_AOI_RELEVANCY_H
