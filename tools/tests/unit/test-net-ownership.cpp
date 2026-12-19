#include "NetOwnership.h"

#include <cassert>
#include <cstdio>
#include <vector>

using namespace lcvr::net;

namespace {

void TestClusterSpawnQuotas()
{
	// Off mode must yield zero ambient spawns across all tiers.
	const auto offQ = ComputeClusterSpawnQuota(HostTier::DedicatedServer, TrafficDensityMode::Off, 8);
	assert(offQ.maxVehicles == 0 && offQ.maxPeds == 0);

	// Standalone headset caps overlapping cluster strictly <= 20 cars / <= 30 peds.
	const auto questQ = ComputeClusterSpawnQuota(HostTier::StandaloneHeadset, TrafficDensityMode::Normal, 4);
	assert(questQ.maxVehicles > 0 && questQ.maxVehicles <= 20);
	assert(questQ.maxPeds > 0 && questQ.maxPeds <= 30);

	// PCVR & Dedicated tiers scale cleanly above standalone caps.
	const auto pcvrQ = ComputeClusterSpawnQuota(HostTier::DesktopPcvr, TrafficDensityMode::Normal, 8);
	const auto dedQ = ComputeClusterSpawnQuota(HostTier::DedicatedServer, TrafficDensityMode::Normal, 12);
	assert(pcvrQ.maxVehicles >= questQ.maxVehicles && pcvrQ.maxVehicles <= 36);
	assert(dedQ.maxVehicles >= pcvrQ.maxVehicles && dedQ.maxVehicles <= 48);
}

void TestMultiPlayerAntiPopInRings()
{
	// Player 0 at origin, Player 1 at (160, 0) looking toward (160, 100).
	const std::vector<PlayerBubbleObserver> players = {
		{ 0, 0, { 0.0f, 0.0f, 15.0f }, { 0.0f, 1.0f, 0.0f }, true },
		{ 1, 0, { 160.0f, 0.0f, 15.0f }, { 0.0f, 1.0f, 0.0f }, true }
	};

	// Valid ring for Player 0 (~162m away along -X, far from Player 1).
	assert(CanSpawnAmbientForAllPlayers({ -162.0f, 0.0f, 15.0f }, 0, players, false));

	// Valid distance from Player 0 (+162m along +X), BUT right on top of Player 1! MUST REJECT.
	assert(!CanSpawnAmbientForAllPlayers({ 162.0f, 0.0f, 15.0f }, 0, players, false));

	// Inside Player 1's forward gaze cone (~130m in front of Player 1, ~162m from Player 0) -> REJECT.
	assert(!CanSpawnAmbientForAllPlayers({ 125.0f, 105.0f, 15.0f }, 0, players, false));
}

void TestLeaseMigrationEpochAndDespawn()
{
	OwnershipLeaseManager mgr;
	const uint16_t carId = mgr.SpawnEntity(NetEntityKind::Vehicle, 90, /*owner=*/0, { 100.0f, 0.0f, 15.0f });
	const auto *e = mgr.Find(carId);
	assert(e != nullptr && e->ownerPlayerId == 0 && e->leaseEpoch == 1);
	assert(e->tier == OwnershipTier::CruiseOwned);

	// Valid update from owner 0 at epoch 1 succeeds; wrong owner fails.
	assert(mgr.AcceptOwnerUpdate(carId, 0, 1, { 105.0f, 0.0f, 15.0f }));
	assert(!mgr.AcceptOwnerUpdate(carId, 1, 1, { 106.0f, 0.0f, 15.0f }));

	// Owner 0 drives 200 m away while Player 1 stands 40 m from the car -> lease migrates to Player 1!
	std::vector<PlayerBubbleObserver> players = {
		{ 0, 0, { -100.0f, 0.0f, 15.0f }, { -1.0f, 0.0f, 0.0f }, true },
		{ 1, 0, { 145.0f, 0.0f, 15.0f }, { -1.0f, 0.0f, 0.0f }, true }
	};
	auto ev = mgr.UpdateLeases(players);
	assert(ev.migratedEntities.size() == 1 && ev.migratedEntities[0] == carId);
	assert(ev.despawnedEntities.empty());

	e = mgr.Find(carId);
	assert(e != nullptr && e->ownerPlayerId == 1 && e->leaseEpoch == 2);

	// Stale snapshot from old owner 0 (epoch 1) MUST be rejected.
	assert(!mgr.AcceptOwnerUpdate(carId, 0, 1, { 999.0f, 0.0f, 15.0f }));
	assert(mgr.AcceptOwnerUpdate(carId, 1, 2, { 110.0f, 0.0f, 15.0f }));

	// Both players leave > 185 m away -> unoccupied entity despawns cleanly.
	players[0].position = { -500.0f, 0.0f, 15.0f };
	players[1].position = { 600.0f, 0.0f, 15.0f };
	ev = mgr.UpdateLeases(players);
	assert(ev.despawnedEntities.size() == 1 && ev.despawnedEntities[0] == carId);
	assert(mgr.Find(carId) == nullptr);
}

void TestVehicleSeatAndDoorGrabArbitration()
{
	OwnershipLeaseManager mgr;
	const uint16_t carId = mgr.SpawnEntity(NetEntityKind::Vehicle, 110, /*owner=*/0, { 0.0f, 0.0f, 15.0f });

	// Player 0 claims driver seat (seat 0).
	auto res0 = mgr.TryClaimVehicleSeat(carId, 0, /*claimant=*/0, /*team=*/0, /*occTeam=*/0, false, 100);
	assert(res0.granted && res0.assignedSeat == 0 && res0.ejectedPlayerId == kInvalidPlayerId);
	assert(mgr.Find(carId)->tier == OwnershipTier::PromotedActive);

	// Same-tick tie-breaker: Player 2 tries to grab seat 0 on the exact same tick 100 -> rejected (0 < 2).
	auto tie = mgr.TryClaimVehicleSeat(carId, 0, /*claimant=*/2, /*team=*/1, /*occTeam=*/0, true, 100);
	assert(!tie.granted);

	// Co-op friendly Player 1 pulls driver door handle on tick 101 -> routed to open passenger seat 1!
	auto coopPass = mgr.TryClaimVehicleSeat(carId, 0, /*claimant=*/1, /*team=*/0, /*occTeam=*/0, false, 101);
	assert(coopPass.granted && coopPass.assignedSeat == 1 && coopPass.ejectedPlayerId == kInvalidPlayerId);

	// PvP enemy Player 2 carjacks driver seat on tick 102 -> ejects Player 0 & transfers ownership lease!
	const uint16_t epochBefore = mgr.Find(carId)->leaseEpoch;
	auto jack = mgr.TryClaimVehicleSeat(carId, 0, /*claimant=*/2, /*team=*/1, /*occTeam=*/0, true, 102);
	assert(jack.granted && jack.assignedSeat == 0 && jack.ejectedPlayerId == 0);
	assert(jack.newLeaseEpoch == epochBefore + 1);
	assert(mgr.Find(carId)->ownerPlayerId == 2);
}

} // namespace

int main()
{
	std::printf("Running test-net-ownership...\n");
	TestClusterSpawnQuotas();
	TestMultiPlayerAntiPopInRings();
	TestLeaseMigrationEpochAndDespawn();
	TestVehicleSeatAndDoorGrabArbitration();
	std::printf("test-net-ownership PASS\n");
	return 0;
}
