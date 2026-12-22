#pragma once
#ifndef LIBERTYVR_NET_MULTI_ANCHOR_H
#define LIBERTYVR_NET_MULTI_ANCHOR_H

#include "NetProtocol.h"
#include "NetQuantize.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lcvr {
namespace net {

enum class LibertyIsland : uint8_t {
	Generic = 0,
	Portland = 1,
	Staunton = 2,
	Shoreside = 3
};

inline LibertyIsland ClassifyLibertyIsland(const Vec3 &pos)
{
	if(pos.x >= 550.0f)
		return LibertyIsland::Portland;
	if(pos.x >= -275.0f)
		return LibertyIsland::Staunton;
	return LibertyIsland::Shoreside;
}

inline const char *LibertyIslandName(LibertyIsland island)
{
	switch(island){
	case LibertyIsland::Portland:  return "Portland";
	case LibertyIsland::Staunton:  return "Staunton";
	case LibertyIsland::Shoreside: return "Shoreside";
	default:                       return "Liberty";
	}
}

struct StreamingAnchorCluster {
	uint32_t clusterId = 0;
	Vec3 center{};
	uint8_t playerCount = 0; // 0 = spectator/flycam fallback when no players connected
	LibertyIsland island = LibertyIsland::Portland;
	uint16_t vehicleBudget = 0;
	uint16_t pedBudget = 0;
	uint16_t currentVehicles = 0;
	uint16_t currentPeds = 0;
};

// Safe server-side global ceilings for listen-server / classic 110 vehicle / 140 ped pools.
constexpr uint16_t kSafeServerMaxBridgedVehicles = 44u;
constexpr uint16_t kSafeServerMaxBridgedPeds = 36u;

// Expanded dedicated-server ceilings (backed by VrRuntimePools 512 vehicles / 768 peds)
// giving every active player cluster full single-player street density simultaneously.
constexpr uint16_t kServerFullDensityMaxBridgedVehicles = 240u;
constexpr uint16_t kServerFullDensityMaxBridgedPeds = 360u;

inline std::vector<StreamingAnchorCluster> BuildStreamingClusters(
	const std::vector<Vec3> &playerPositions,
	const Vec3 *fallbackSpectatorPos = nullptr,
	float mergeRadiusMeters = 180.0f)
{
	std::vector<StreamingAnchorCluster> clusters;
	const float mergeSq = mergeRadiusMeters * mergeRadiusMeters;

	for(const Vec3 &p : playerPositions){
		if(!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
			continue;
		int bestIdx = -1;
		float bestDistSq = mergeSq;
		for(size_t i = 0; i < clusters.size(); ++i){
			const float dx = p.x - clusters[i].center.x;
			const float dy = p.y - clusters[i].center.y;
			const float d2 = dx * dx + dy * dy;
			if(d2 <= bestDistSq){
				bestDistSq = d2;
				bestIdx = static_cast<int>(i);
			}
		}
		if(bestIdx >= 0){
			StreamingAnchorCluster &c = clusters[static_cast<size_t>(bestIdx)];
			const float n = static_cast<float>(c.playerCount);
			const float invNext = 1.0f / (n + 1.0f);
			c.center.x = (c.center.x * n + p.x) * invNext;
			c.center.y = (c.center.y * n + p.y) * invNext;
			c.center.z = (c.center.z * n + p.z) * invNext;
			c.playerCount = static_cast<uint8_t>(std::min<unsigned>(255u, c.playerCount + 1u));
			c.island = ClassifyLibertyIsland(c.center);
		}else{
			StreamingAnchorCluster c{};
			c.clusterId = static_cast<uint32_t>(clusters.size());
			c.center = p;
			c.playerCount = 1u;
			c.island = ClassifyLibertyIsland(p);
			clusters.push_back(c);
		}
	}

	if(clusters.empty() && fallbackSpectatorPos != nullptr){
		StreamingAnchorCluster c{};
		c.clusterId = 0u;
		c.center = *fallbackSpectatorPos;
		c.playerCount = 0u;
		c.island = ClassifyLibertyIsland(*fallbackSpectatorPos);
		clusters.push_back(c);
	}
	return clusters;
}

inline void AllocateClusterPoolBudgets(std::vector<StreamingAnchorCluster> &clusters,
                                       HostTier lowestTier,
                                       TrafficDensityMode traffic)
{
	if(clusters.empty())
		return;
	if(traffic == TrafficDensityMode::Off){
		for(auto &c : clusters){
			c.vehicleBudget = 0u;
			c.pedBudget = 0u;
		}
		return;
	}

	uint16_t globalVehCap = 0u;
	uint16_t globalPedCap = 0u;
	if(traffic == TrafficDensityMode::Low){
		globalVehCap = (lowestTier == HostTier::StandaloneHeadset) ? 16u : 24u;
		globalPedCap = (lowestTier == HostTier::StandaloneHeadset) ? 14u : 20u;
	}else{
		globalVehCap = (lowestTier == HostTier::StandaloneHeadset) ? 24u : kSafeServerMaxBridgedVehicles;
		globalPedCap = (lowestTier == HostTier::StandaloneHeadset) ? 20u : kSafeServerMaxBridgedPeds;
	}

	// Single-cluster cap keeps local streets natural without overcrowding one block.
	const uint16_t singleClusterVehCap = (traffic == TrafficDensityMode::Low) ? 12u : 20u;
	const uint16_t singleClusterPedCap = (traffic == TrafficDensityMode::Low) ? 10u : 16u;

	const size_t nClusters = clusters.size();
	const uint16_t floorVeh = static_cast<uint16_t>(std::min<size_t>(4u, globalVehCap / std::max<size_t>(1u, nClusters)));
	const uint16_t floorPed = static_cast<uint16_t>(std::min<size_t>(4u, globalPedCap / std::max<size_t>(1u, nClusters)));

	float totalWeight = 0.0f;
	for(const auto &c : clusters){
		const float extra = (c.playerCount > 1u) ? static_cast<float>(c.playerCount - 1u) * 0.5f : 0.0f;
		totalWeight += 1.0f + extra;
	}
	totalWeight = std::max(1.0f, totalWeight);

	const uint16_t remVeh = (globalVehCap > floorVeh * nClusters)
		? static_cast<uint16_t>(globalVehCap - floorVeh * nClusters) : 0u;
	const uint16_t remPed = (globalPedCap > floorPed * nClusters)
		? static_cast<uint16_t>(globalPedCap - floorPed * nClusters) : 0u;

	uint16_t usedVeh = 0u;
	uint16_t usedPed = 0u;
	for(auto &c : clusters){
		const float extra = (c.playerCount > 1u) ? static_cast<float>(c.playerCount - 1u) * 0.5f : 0.0f;
		const float share = (1.0f + extra) / totalWeight;
		const uint16_t wantVeh = static_cast<uint16_t>(floorVeh + std::lround(static_cast<float>(remVeh) * share));
		const uint16_t wantPed = static_cast<uint16_t>(floorPed + std::lround(static_cast<float>(remPed) * share));
		c.vehicleBudget = std::min<uint16_t>(wantVeh, singleClusterVehCap);
		c.pedBudget = std::min<uint16_t>(wantPed, singleClusterPedCap);
		usedVeh = static_cast<uint16_t>(usedVeh + c.vehicleBudget);
		usedPed = static_cast<uint16_t>(usedPed + c.pedBudget);
	}

	// Trim any rounding overshoot safely to stay strictly within global ceilings.
	for(size_t i = clusters.size(); i > 0 && usedVeh > globalVehCap; --i){
		auto &c = clusters[i - 1];
		if(c.vehicleBudget > 1u){ --c.vehicleBudget; --usedVeh; }
	}
	for(size_t i = clusters.size(); i > 0 && usedPed > globalPedCap; --i){
		auto &c = clusters[i - 1];
		if(c.pedBudget > 1u){ --c.pedBudget; --usedPed; }
	}
}

// Dedicated PC server per-cluster full single-player density allocator:
// Every active player cluster independently receives full SP density (N clusters x SP density),
// bounded only by the expanded dedicated-server pool ceilings (each client still receives only
// its local AOI bubble via NetAoiRelevancy).
inline void AllocateServerFullDensityClusterBudgets(std::vector<StreamingAnchorCluster> &clusters,
                                                    TrafficDensityMode traffic)
{
	if(clusters.empty())
		return;
	if(traffic == TrafficDensityMode::Off){
		for(auto &c : clusters){
			c.vehicleBudget = 0u;
			c.pedBudget = 0u;
		}
		return;
	}
	const uint16_t perClusterVeh = (traffic == TrafficDensityMode::Low) ? 12u : 20u;
	const uint16_t perClusterPed = (traffic == TrafficDensityMode::Low) ? 14u : 26u;
	const uint16_t maxGlobalVeh = (traffic == TrafficDensityMode::Low) ? 144u : kServerFullDensityMaxBridgedVehicles;
	const uint16_t maxGlobalPed = (traffic == TrafficDensityMode::Low) ? 180u : kServerFullDensityMaxBridgedPeds;

	const uint16_t effVeh = static_cast<uint16_t>(
		std::min<size_t>(perClusterVeh, maxGlobalVeh / std::max<size_t>(1u, clusters.size())));
	const uint16_t effPed = static_cast<uint16_t>(
		std::min<size_t>(perClusterPed, maxGlobalPed / std::max<size_t>(1u, clusters.size())));
	for(auto &c : clusters){
		c.vehicleBudget = std::max<uint16_t>(4u, effVeh);
		c.pedBudget = std::max<uint16_t>(4u, effPed);
	}
}

inline int FindOwningClusterIndex(const Vec3 &pos,
                                  const std::vector<StreamingAnchorCluster> &clusters,
                                  float maxRadiusMeters = 205.0f)
{
	int bestIdx = -1;
	float bestSq = maxRadiusMeters * maxRadiusMeters;
	for(size_t i = 0; i < clusters.size(); ++i){
		const float dx = pos.x - clusters[i].center.x;
		const float dy = pos.y - clusters[i].center.y;
		const float d2 = dx * dx + dy * dy;
		if(d2 <= bestSq){
			bestSq = d2;
			bestIdx = static_cast<int>(i);
		}
	}
	return bestIdx;
}

inline bool ShouldPruneFromAllClusters(const Vec3 &pos,
                                       const std::vector<StreamingAnchorCluster> &clusters,
                                       float pruneRadiusMeters = 235.0f)
{
	if(clusters.empty())
		return false;
	const float r2 = pruneRadiusMeters * pruneRadiusMeters;
	for(const auto &c : clusters){
		const float dx = pos.x - c.center.x;
		const float dy = pos.y - c.center.y;
		if(dx * dx + dy * dy <= r2)
			return false;
	}
	return true;
}

class MultiAnchorScheduler {
public:
	explicit MultiAnchorScheduler(uint32_t rotateIntervalMs = 1000u)
		: rotateIntervalMs_(rotateIntervalMs)
	{}

	void Reset()
	{
		activeIdx_ = 0u;
		lastRotateMs_ = 0u;
		hasRotated_ = false;
	}

	int SelectActiveClusterIndex(const std::vector<StreamingAnchorCluster> &clusters, uint32_t nowMs)
	{
		if(clusters.empty())
			return -1;
		if(clusters.size() == 1u){
			activeIdx_ = 0u;
			lastRotateMs_ = nowMs;
			hasRotated_ = true;
			return 0;
		}
		if(activeIdx_ >= clusters.size())
			activeIdx_ = 0u;

		if(!hasRotated_){
			hasRotated_ = true;
			lastRotateMs_ = nowMs;
			return static_cast<int>(activeIdx_);
		}

		auto clusterNeedsSpawns = [](const StreamingAnchorCluster &c) {
			return (c.vehicleBudget > 0u && c.currentVehicles < c.vehicleBudget) ||
			       (c.pedBudget > 0u && c.currentPeds < c.pedBudget);
		};
		auto clusterStarving = [](const StreamingAnchorCluster &c) {
			return (c.vehicleBudget > 0u && c.currentVehicles == 0u) ||
			       (c.pedBudget > 0u && c.currentPeds == 0u);
		};

		const uint32_t elapsed = (nowMs >= lastRotateMs_) ? (nowMs - lastRotateMs_) : rotateIntervalMs_;
		const bool activeFull = !clusterNeedsSpawns(clusters[activeIdx_]);

		// If the active cluster has already met both budgets, yield quickly (250 ms) to any other
		// cluster that still needs spawns; if all clusters are full, dwell calmly (>= 2000 ms) so
		// StreamZoneModels does not ping-pong across islands needlessly.
		if(activeFull){
			if(elapsed >= std::min<uint32_t>(250u, rotateIntervalMs_)){
				for(size_t offset = 1; offset < clusters.size(); ++offset){
					const size_t cand = (activeIdx_ + offset) % clusters.size();
					if(clusterNeedsSpawns(clusters[cand])){
						activeIdx_ = cand;
						lastRotateMs_ = nowMs;
						return static_cast<int>(activeIdx_);
					}
				}
			}
			const uint32_t idleRotateMs = std::max<uint32_t>(rotateIntervalMs_ * 2u, 2000u);
			if(elapsed >= idleRotateMs){
				activeIdx_ = (activeIdx_ + 1u) % clusters.size();
				lastRotateMs_ = nowMs;
			}
			return static_cast<int>(activeIdx_);
		}

		// Active cluster is still populating: give it at least 600 ms to stream & spawn before
		// fast-tracking another completely starving cluster (prevents rapid cross-island thrashing).
		const uint32_t fastTrackMs = std::min<uint32_t>(600u, rotateIntervalMs_);
		if(elapsed >= fastTrackMs){
			for(size_t offset = 1; offset < clusters.size(); ++offset){
				const size_t cand = (activeIdx_ + offset) % clusters.size();
				if(clusterStarving(clusters[cand])){
					activeIdx_ = cand;
					lastRotateMs_ = nowMs;
					return static_cast<int>(activeIdx_);
				}
			}
		}

		if(elapsed >= rotateIntervalMs_){
			for(size_t offset = 1; offset < clusters.size(); ++offset){
				const size_t cand = (activeIdx_ + offset) % clusters.size();
				if(clusterNeedsSpawns(clusters[cand])){
					activeIdx_ = cand;
					lastRotateMs_ = nowMs;
					return static_cast<int>(activeIdx_);
				}
			}
			activeIdx_ = (activeIdx_ + 1u) % clusters.size();
			lastRotateMs_ = nowMs;
		}
		return static_cast<int>(activeIdx_);
	}

	size_t ActiveIndex() const { return activeIdx_; }

private:
	uint32_t rotateIntervalMs_ = 1000u;
	size_t activeIdx_ = 0u;
	uint32_t lastRotateMs_ = 0u;
	bool hasRotated_ = false;
};

} // namespace net
} // namespace lcvr

#endif // LIBERTYVR_NET_MULTI_ANCHOR_H
