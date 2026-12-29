#pragma once
#ifndef LIBERTYVR_NET_OWNERSHIP_H
#define LIBERTYVR_NET_OWNERSHIP_H

#include "NetManifest.h"
#include "NetProtocol.h"
#include "NetQuantize.h"
#include "QuestTrafficVisibility.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace lcvr::net {

enum class NetEntityKind : uint8_t {
	Vehicle = 0,
	AmbientPed = 1,
	Pickup = 2,
	ThrownWeapon = 3
};

enum class OwnershipTier : uint8_t {
	CruiseOwned = 0,         // 5-10 Hz ambient rail/walk updates
	PromotedActive = 1,      // 20-30 Hz interacted/combat/carjack/police chase updates
	Despawned = 2,
	MissionAuthoritative = 3 // Story Co-op main.scm entity: never distance-reaped, Lead-owned
};

struct ClusterSpawnQuota {
	uint8_t maxVehicles = 0;
	uint8_t maxPeds = 0;
	uint8_t perClientVehicles = 0;
	uint8_t perClientPeds = 0;
};

// Computes safe ambient spawn caps bounded by lobby density setting and the lowest
// connected device tier (protecting Quest/Pico XR2 CPU and VrRuntimePools headroom).
inline ClusterSpawnQuota ComputeClusterSpawnQuota(HostTier lowestConnectedTier,
                                                  TrafficDensityMode density,
                                                  uint8_t playersInCluster)
{
	if(density == TrafficDensityMode::Off || playersInCluster == 0)
		return {};

	int densityPct = 0;
	switch(density){
	case TrafficDensityMode::Off:    densityPct = 0; break;
	case TrafficDensityMode::Low:    densityPct = 40; break;
	case TrafficDensityMode::Normal: densityPct = 80; break;
	}

	const int baseCars = densityPct <= 0
		? 0
		: static_cast<int>(12.0f * QuestTrafficVisibility::CarMultiplierFromPercent(densityPct) + 0.5f);
	const int basePeds = densityPct <= 0
		? 0
		: static_cast<int>(16.0f * QuestTrafficVisibility::PedMultiplierFromPercent(densityPct) + 0.5f);

	int tierMaxCars = 20;
	int tierMaxPeds = 30;
	switch(lowestConnectedTier){
	case HostTier::StandaloneHeadset:
		tierMaxCars = 20;
		tierMaxPeds = 30;
		break;
	case HostTier::DesktopPcvr:
		tierMaxCars = 36;
		tierMaxPeds = 52;
		break;
	case HostTier::DedicatedServer:
		tierMaxCars = 48;
		tierMaxPeds = 68;
		break;
	}

	const uint8_t clusterCars = static_cast<uint8_t>(std::clamp(baseCars + (playersInCluster - 1) * 4, 0, tierMaxCars));
	const uint8_t clusterPeds = static_cast<uint8_t>(std::clamp(basePeds + (playersInCluster - 1) * 6, 0, tierMaxPeds));
	const uint8_t perClientCars = static_cast<uint8_t>(std::max(1, static_cast<int>(clusterCars) / playersInCluster));
	const uint8_t perClientPeds = static_cast<uint8_t>(std::max(1, static_cast<int>(clusterPeds) / playersInCluster));
	return { clusterCars, clusterPeds, perClientCars, perClientPeds };
}

struct PlayerBubbleObserver {
	uint8_t playerId = kInvalidPlayerId;
	uint8_t teamId = 0;
	Vec3 position{};
	Vec3 forwardDir{ 0.0f, 1.0f, 0.0f };
	bool active = true;
};

// Multi-player anti-pop-in spawn validator:
// Ensures a candidate ambient spawn satisfies QuestTrafficVisibility ring distance for the
// spawning client AND never pops into existence inside ANY other nearby player's exclusion zone.
inline bool CanSpawnAmbientForAllPlayers(const Vec3 &candidatePos,
                                         uint8_t spawnerPlayerId,
                                         const std::vector<PlayerBubbleObserver> &players,
                                         bool occludedByBuilding = false,
                                         float generationMultiplier = QuestTrafficVisibility::kVrLodFloor)
{
	const float scale = QuestTrafficVisibility::Scale(generationMultiplier);
	const float minExclusionDist = occludedByBuilding
		? QuestTrafficVisibility::kOccludedMinPlayerDistance
		: (90.0f * scale);

	bool spawnerSatisfied = false;
	for(const auto &p : players){
		if(!p.active) continue;
		const float dx = candidatePos.x - p.position.x;
		const float dy = candidatePos.y - p.position.y;
		const float dist = std::sqrt(dx * dx + dy * dy);
		if(p.playerId == spawnerPlayerId){
			if(!QuestTrafficVisibility::CanSpawn(dist, dist, generationMultiplier, occludedByBuilding))
				return false;
			spawnerSatisfied = true;
		}else{
			// Never spawn visibly inside a peer's inner ring or forward view frustum cone.
			if(dist < minExclusionDist)
				return false;
			if(dist < 115.0f * scale){
				const float invLen = dist > 1e-4f ? (1.0f / dist) : 0.0f;
				const float fLen = std::sqrt(p.forwardDir.x * p.forwardDir.x + p.forwardDir.y * p.forwardDir.y);
				if(fLen > 1e-4f){
					const float dot = ((dx * invLen) * (p.forwardDir.x / fLen)) +
					                  ((dy * invLen) * (p.forwardDir.y / fLen));
					if(dot > 0.45f) // Within ~63 deg of peer's forward gaze
						return false;
				}
			}
		}
	}
	return spawnerSatisfied;
}

// 120 m 2D spatial hash grid for fast interest culling across up to 32 players & hundreds of entities.
class SpatialGrid2D {
public:
	static constexpr float kCellSizeMeters = 120.0f;

	struct CellKey {
		int32_t cx = 0;
		int32_t cy = 0;
		bool operator==(const CellKey &o) const { return cx == o.cx && cy == o.cy; }
	};

	struct CellKeyHash {
		size_t operator()(const CellKey &k) const noexcept
		{
			const uint64_t a = static_cast<uint32_t>(k.cx);
			const uint64_t b = static_cast<uint32_t>(k.cy);
			return static_cast<size_t>((a * 0x9E3779B97F4A7C15ull) ^ (b * 0xBF58476D1CE4E5B9ull));
		}
	};

	static CellKey ToCell(float x, float y)
	{
		return {
			static_cast<int32_t>(std::floor(x / kCellSizeMeters)),
			static_cast<int32_t>(std::floor(y / kCellSizeMeters))
		};
	}

	void Clear()
	{
		cells_.clear();
		positions_.clear();
	}

	void Upsert(uint32_t id, const Vec3 &pos)
	{
		Remove(id);
		const CellKey cell = ToCell(pos.x, pos.y);
		cells_[cell].push_back(id);
		positions_[id] = { pos, cell };
	}

	void Remove(uint32_t id)
	{
		auto it = positions_.find(id);
		if(it == positions_.end())
			return;
		auto cellIt = cells_.find(it->second.cell);
		if(cellIt != cells_.end()){
			auto &vec = cellIt->second;
			vec.erase(std::remove(vec.begin(), vec.end(), id), vec.end());
			if(vec.empty())
				cells_.erase(cellIt);
		}
		positions_.erase(it);
	}

	void QueryRadius(const Vec3 &center, float radiusMeters, std::vector<uint32_t> &outIds) const
	{
		outIds.clear();
		const int32_t minCx = static_cast<int32_t>(std::floor((center.x - radiusMeters) / kCellSizeMeters));
		const int32_t maxCx = static_cast<int32_t>(std::floor((center.x + radiusMeters) / kCellSizeMeters));
		const int32_t minCy = static_cast<int32_t>(std::floor((center.y - radiusMeters) / kCellSizeMeters));
		const int32_t maxCy = static_cast<int32_t>(std::floor((center.y + radiusMeters) / kCellSizeMeters));
		const float rSq = radiusMeters * radiusMeters;

		for(int32_t cy = minCy; cy <= maxCy; ++cy){
			for(int32_t cx = minCx; cx <= maxCx; ++cx){
				auto cellIt = cells_.find({ cx, cy });
				if(cellIt == cells_.end())
					continue;
				for(uint32_t id : cellIt->second){
					auto pIt = positions_.find(id);
					if(pIt == positions_.end())
						continue;
					const float dx = pIt->second.pos.x - center.x;
					const float dy = pIt->second.pos.y - center.y;
					if(dx * dx + dy * dy <= rSq)
						outIds.push_back(id);
				}
			}
		}
	}

private:
	struct Entry {
		Vec3 pos{};
		CellKey cell{};
	};
	std::unordered_map<CellKey, std::vector<uint32_t>, CellKeyHash> cells_;
	std::unordered_map<uint32_t, Entry> positions_;
};

struct ManagedNetEntity {
	uint16_t entityId = kInvalidEntityId;
	NetEntityKind kind = NetEntityKind::Vehicle;
	uint16_t modelId = 0;
	uint8_t ownerPlayerId = kInvalidPlayerId;
	uint16_t leaseEpoch = 1;
	OwnershipTier tier = OwnershipTier::CruiseOwned;
	Vec3 position{};
	// Seat occupancy for vehicles: seat 0 = driver, seats 1..3 = passengers.
	std::array<uint8_t, 4> seatOccupants{ kInvalidPlayerId, kInvalidPlayerId, kInvalidPlayerId, kInvalidPlayerId };
	uint32_t lastSeatClaimTick = 0;
	uint8_t lastSeatClaimant = kInvalidPlayerId;
	uint16_t health = 100;
	bool destroyed = false;
	uint8_t colour1 = 0xFFu; // 0xFF = model default
	uint8_t colour2 = 0xFFu;
	int8_t extra0 = -2;      // -2 = model default/random, -1 = none, 0..5 = specific extra
	int8_t extra1 = -2;
	// V3 Distributed World fields:
	uint8_t custodianPlayerId = kInvalidPlayerId; // Short-lived physics owner of a rolling driverless vehicle
	bool isSessionVehicle = false;                // Promoted in-place when any player claims seat 0
	uint8_t pedType = 0;                          // 0=civ, 1=cop, 2=medic, 3=fireman
	uint32_t damagePanels = 0;
	uint16_t damageDoors = 0;
	uint16_t deathAnimId = 0xFFFFu;
	uint8_t radioStation = 0xFFu; // 0xFF = unset, else GTA III car radio station index (0..11)
	uint32_t radioTrackPosMs = 0u;
	uint32_t radioSyncedServerMs = 0u;
	uint32_t radioCustomTrackHash = 0u;
	uint8_t bombType = 0u;        // CARBOMB_NONE..CARBOMB_ONIGNITIONACTIVE
	bool isMissionEntity = false; // Story Co-op MISSION_CHAR / MISSION_VEHICLE (never distance-reaped)
	std::array<uint16_t, 3> npcPassengerModels{ 0u, 0u, 0u }; // NPC passengers in seats 1..3 (e.g. 8-Ball, Misty)
	uint8_t npcPassengerDeadMask = 0u;
	uint8_t npcPassengerMissionMask = 0u;

	bool IsSeatBlockedByNpc(uint8_t seat) const
	{
		return seat >= 1u && seat <= 3u && npcPassengerModels[seat - 1u] != 0u;
	}
};

struct SeatClaimOutcome {
	bool granted = false;
	uint8_t assignedSeat = 7;
	uint8_t ejectedPlayerId = kInvalidPlayerId; // Non-invalid when PvP carjack displaces driver
	uint16_t newLeaseEpoch = 0;
};

class OwnershipLeaseManager {
public:
	static constexpr float kMigrateOwnerOutDist = 175.0f;
	static constexpr float kMigrateCandidateInDist = 130.0f;
	static constexpr float kDespawnAllPlayersDist = 185.0f;

	void Reset()
	{
		entities_.clear();
		grid_.Clear();
		nextEntityId_ = 1;
	}

	uint16_t SpawnEntity(NetEntityKind kind, uint16_t modelId, uint8_t ownerPlayerId,
	                     const Vec3 &pos, OwnershipTier initialTier = OwnershipTier::CruiseOwned)
	{
		const uint16_t id = nextEntityId_++;
		if(nextEntityId_ == kInvalidEntityId) nextEntityId_ = 1;
		ManagedNetEntity e{};
		e.entityId = id;
		e.kind = kind;
		e.modelId = modelId;
		e.ownerPlayerId = ownerPlayerId;
		e.leaseEpoch = 1;
		e.tier = initialTier;
		e.isMissionEntity = (initialTier == OwnershipTier::MissionAuthoritative);
		e.position = pos;
		e.health = (kind == NetEntityKind::Vehicle) ? 1000u : 100u;
		e.destroyed = false;
		entities_[id] = e;
		grid_.Upsert(id, pos);
		return id;
	}

	bool SetEntityVisualAppearance(uint16_t entityId,
	                               uint8_t colour1,
	                               uint8_t colour2,
	                               int8_t extra0,
	                               int8_t extra1)
	{
		auto it = entities_.find(entityId);
		if(it == entities_.end())
			return false;
		it->second.colour1 = colour1;
		it->second.colour2 = colour2;
		it->second.extra0 = extra0;
		it->second.extra1 = extra1;
		return true;
	}

	const ManagedNetEntity *Find(uint16_t entityId) const
	{
		auto it = entities_.find(entityId);
		return it != entities_.end() ? &it->second : nullptr;
	}

	ManagedNetEntity *FindMutable(uint16_t entityId)
	{
		auto it = entities_.find(entityId);
		return it != entities_.end() ? &it->second : nullptr;
	}

	size_t ActiveCount() const { return entities_.size(); }

	size_t CountByKind(NetEntityKind kind, OwnershipTier filterTier) const
	{
		size_t n = 0;
		for(const auto &kv : entities_){
			if(kv.second.kind == kind && kv.second.tier == filterTier)
				++n;
		}
		return n;
	}

	bool RemoveEntity(uint16_t entityId)
	{
		auto it = entities_.find(entityId);
		if(it == entities_.end())
			return false;
		grid_.Remove(entityId);
		entities_.erase(it);
		return true;
	}

	uint8_t FindSeatOccupant(uint16_t vehicleId, uint8_t seatIndex) const
	{
		if(seatIndex >= 4)
			return kInvalidPlayerId;
		auto it = entities_.find(vehicleId);
		if(it == entities_.end() || it->second.kind != NetEntityKind::Vehicle)
			return kInvalidPlayerId;
		return it->second.seatOccupants[seatIndex];
	}

	bool ReleaseVehicleSeat(uint16_t vehicleId, uint8_t playerId, uint8_t *releasedSeatOut = nullptr)
	{
		auto it = entities_.find(vehicleId);
		if(it == entities_.end() || it->second.kind != NetEntityKind::Vehicle)
			return false;
		for(uint8_t s = 0; s < 4; ++s){
			if(it->second.seatOccupants[s] == playerId){
				it->second.seatOccupants[s] = kInvalidPlayerId;
				if(releasedSeatOut != nullptr)
					*releasedSeatOut = s;
				return true;
			}
		}
		return false;
	}

	// Validates owner & leaseEpoch before accepting state updates; stale epochs are dropped.
	bool AcceptOwnerUpdate(uint16_t entityId, uint8_t senderPlayerId, uint16_t leaseEpoch, const Vec3 &newPos)
	{
		auto it = entities_.find(entityId);
		if(it == entities_.end())
			return false;
		if(it->second.ownerPlayerId != senderPlayerId || it->second.leaseEpoch != leaseEpoch)
			return false;
		it->second.position = newPos;
		grid_.Upsert(entityId, newPos);
		return true;
	}

	bool PromoteEntity(uint16_t entityId, uint8_t preferredOwner = kInvalidPlayerId)
	{
		auto it = entities_.find(entityId);
		if(it == entities_.end())
			return false;
		it->second.tier = OwnershipTier::PromotedActive;
		if(preferredOwner != kInvalidPlayerId && preferredOwner != it->second.ownerPlayerId){
			it->second.ownerPlayerId = preferredOwner;
			++it->second.leaseEpoch;
		}
		return true;
	}

	bool TransferOwner(uint16_t entityId, uint8_t newOwnerPlayerId, uint16_t *newEpochOut = nullptr)
	{
		auto it = entities_.find(entityId);
		if(it == entities_.end() || newOwnerPlayerId == kInvalidPlayerId)
			return false;
		if(it->second.ownerPlayerId != newOwnerPlayerId){
			it->second.ownerPlayerId = newOwnerPlayerId;
			++it->second.leaseEpoch;
		}
		if(newEpochOut != nullptr)
			*newEpochOut = it->second.leaseEpoch;
		return true;
	}

	bool SetVehicleCustodian(uint16_t vehicleId, uint8_t custodianPlayerId)
	{
		auto it = entities_.find(vehicleId);
		if(it == entities_.end() || it->second.kind != NetEntityKind::Vehicle)
			return false;
		it->second.custodianPlayerId = custodianPlayerId;
		if(custodianPlayerId != kInvalidPlayerId && it->second.ownerPlayerId != custodianPlayerId){
			it->second.ownerPlayerId = custodianPlayerId;
			++it->second.leaseEpoch;
		}
		return true;
	}

	bool ClearVehicleCustodian(uint16_t vehicleId)
	{
		auto it = entities_.find(vehicleId);
		if(it == entities_.end() || it->second.kind != NetEntityKind::Vehicle)
			return false;
		it->second.custodianPlayerId = kInvalidPlayerId;
		return true;
	}

	bool PromoteAmbientCarToSession(uint16_t vehicleId, uint8_t driverPlayerId, uint16_t *newEpochOut = nullptr)
	{
		auto it = entities_.find(vehicleId);
		if(it == entities_.end() || it->second.kind != NetEntityKind::Vehicle)
			return false;
		it->second.isSessionVehicle = true;
		it->second.custodianPlayerId = kInvalidPlayerId;
		it->second.tier = OwnershipTier::PromotedActive;
		if(driverPlayerId != kInvalidPlayerId && it->second.ownerPlayerId != driverPlayerId){
			it->second.ownerPlayerId = driverPlayerId;
			++it->second.leaseEpoch;
		}
		if(newEpochOut != nullptr)
			*newEpochOut = it->second.leaseEpoch;
		return true;
	}

	// Deterministic arbitration for driver/passenger physical DoorGrabGesture claims.
	// - In team/co-op modes, grabbing a friendly-occupied driver door routes to an open passenger seat.
	// - In PvP modes, grabbing an enemy-occupied driver door carjacks and transfers ownership lease.
	// - Same-tick ties break deterministically by lowest playerId.
	SeatClaimOutcome TryClaimVehicleSeat(uint16_t vehicleId,
	                                     uint8_t requestedSeat,
	                                     uint8_t claimantPlayerId,
	                                     uint8_t claimantTeamId,
	                                     uint8_t occupantTeamId,
	                                     bool friendlyFireAllowed,
	                                     uint32_t serverTick,
	                                     uint8_t maxSeats = 4)
	{
		SeatClaimOutcome out{};
		const uint8_t seatLimit = std::clamp<uint8_t>(maxSeats, 1u, 4u);
		auto it = entities_.find(vehicleId);
		if(it == entities_.end() || it->second.kind != NetEntityKind::Vehicle || requestedSeat >= 4)
			return out;
		if(requestedSeat >= seatLimit){
			if(seatLimit <= 1u)
				return out;
			requestedSeat = 1u;
		}
		ManagedNetEntity &v = it->second;

		// Same-tick tie-breaker on the exact same seat: lower claimantPlayerId wins deterministically.
		if(v.lastSeatClaimTick == serverTick && v.seatOccupants[requestedSeat] != kInvalidPlayerId &&
		   v.seatOccupants[requestedSeat] == v.lastSeatClaimant &&
		   claimantPlayerId > v.lastSeatClaimant){
			return out;
		}

		// Remove claimant from any previous seat in this vehicle first.
		for(uint8_t s = 0; s < 4; ++s){
			if(v.seatOccupants[s] == claimantPlayerId)
				v.seatOccupants[s] = kInvalidPlayerId;
		}

		uint8_t targetSeat = requestedSeat;
		// Never seat a player on top of an occupying story/ambient NPC passenger; route to the
		// next open seat or deny boarding cleanly if all passenger seats are already occupied.
		if(targetSeat >= 1u && v.IsSeatBlockedByNpc(targetSeat)){
			bool foundAlt = false;
			for(uint8_t s = 1; s < seatLimit; ++s){
				if(v.seatOccupants[s] == kInvalidPlayerId && !v.IsSeatBlockedByNpc(s)){
					targetSeat = s;
					foundAlt = true;
					break;
				}
			}
			if(!foundAlt)
				return out;
		}
		const uint8_t existing = v.seatOccupants[targetSeat];
		if(existing != kInvalidPlayerId && existing != claimantPlayerId){
			const bool sameTeam = (claimantTeamId == occupantTeamId) && !friendlyFireAllowed;
			if(sameTeam){
				// Co-op / TDM friendly grab: automatically route to the first free passenger seat
				// within this vehicle's real seat capacity (e.g. max 2 seats on a 2-door Banshee).
				bool foundAlt = false;
				for(uint8_t s = 1; s < seatLimit; ++s){
					if(v.seatOccupants[s] == kInvalidPlayerId && !v.IsSeatBlockedByNpc(s)){
						targetSeat = s;
						foundAlt = true;
						break;
					}
				}
				if(!foundAlt)
					return out;
			}else{
				// PvP carjack: eject existing occupant (client applies comfort curb-eject transition).
				out.ejectedPlayerId = existing;
			}
		}

		v.seatOccupants[targetSeat] = claimantPlayerId;
		v.lastSeatClaimTick = serverTick;
		v.lastSeatClaimant = claimantPlayerId;
		if(!v.isMissionEntity)
			v.tier = OwnershipTier::PromotedActive;
		if(targetSeat == 0 && v.ownerPlayerId != claimantPlayerId){
			v.ownerPlayerId = claimantPlayerId;
			++v.leaseEpoch;
		}
		out.granted = true;
		out.assignedSeat = targetSeat;
		out.newLeaseEpoch = v.leaseEpoch;
		return out;
	}

	struct MaintenanceEvents {
		std::vector<uint16_t> migratedEntities;
		std::vector<uint16_t> despawnedEntities;
	};

	// Migrates leases when owners drive away (>175m) while another player is close (<130m),
	// and despawns entities >185m from all connected players.
	MaintenanceEvents UpdateLeases(const std::vector<PlayerBubbleObserver> &players)
	{
		MaintenanceEvents ev{};
		std::vector<uint16_t> toErase;

		for(auto &kv : entities_){
			ManagedNetEntity &e = kv.second;
			if(e.ownerPlayerId == kServerWorldOwnerId || e.isMissionEntity)
				continue; // Managed by server world or Story Co-op Script Lead (never distance-reaped)
			float ownerDist = 1e9f;
			float nearestDist = 1e9f;
			uint8_t nearestPlayer = kInvalidPlayerId;

			for(const auto &p : players){
				if(!p.active) continue;
				const float dx = e.position.x - p.position.x;
				const float dy = e.position.y - p.position.y;
				const float d = std::sqrt(dx * dx + dy * dy);
				if(p.playerId == e.ownerPlayerId)
					ownerDist = d;
				if(d < nearestDist){
					nearestDist = d;
					nearestPlayer = p.playerId;
				}
			}

			// Never despawn an occupied vehicle.
			bool hasOccupant = false;
			if(e.kind == NetEntityKind::Vehicle){
				for(uint8_t occ : e.seatOccupants){
					if(occ != kInvalidPlayerId){ hasOccupant = true; break; }
				}
			}

			if(!hasOccupant && (nearestPlayer == kInvalidPlayerId || nearestDist > kDespawnAllPlayersDist)){
				toErase.push_back(e.entityId);
				ev.despawnedEntities.push_back(e.entityId);
				continue;
			}

			if(!hasOccupant && ownerDist > kMigrateOwnerOutDist &&
			   nearestPlayer != kInvalidPlayerId && nearestPlayer != e.ownerPlayerId &&
			   nearestDist < kMigrateCandidateInDist){
				e.ownerPlayerId = nearestPlayer;
				++e.leaseEpoch;
				ev.migratedEntities.push_back(e.entityId);
			}
		}

		for(uint16_t id : toErase){
			grid_.Remove(id);
			entities_.erase(id);
		}
		return ev;
	}

	void QueryInterest(const Vec3 &center, float radiusMeters, std::vector<uint32_t> &outIds) const
	{
		grid_.QueryRadius(center, radiusMeters, outIds);
	}

	const std::unordered_map<uint16_t, ManagedNetEntity> &Entities() const
	{
		return entities_;
	}

private:
	uint16_t nextEntityId_ = 1;
	std::unordered_map<uint16_t, ManagedNetEntity> entities_;
	SpatialGrid2D grid_;
};

} // namespace lcvr::net

#endif // LIBERTYVR_NET_OWNERSHIP_H
