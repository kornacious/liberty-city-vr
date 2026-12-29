#include "NetCoopDowned.h"

#include <cassert>
#include <cstdio>

int main()
{
	using namespace lcvr::net;

	CoopDownedController ctrl;
	ctrl.BeginMission({ 0u, 1u }, 1u); // 2 players, 1 shared life
	assert(ctrl.ShouldSuppressMissionDeathArrest());
	assert(!ctrl.IsTeamWiped());

	// 1. Lead (P0) goes down while P1 is alive -> bleedout starts, NO mission failure!
	assert(ctrl.OnPlayerDowned(0u, { 100.0f, 200.0f, 15.0f }));
	assert(ctrl.ShouldSuppressMissionDeathArrest());
	assert(!ctrl.IsTeamWiped());

	CoopPlayerDownedState p0{};
	assert(ctrl.GetPlayerState(0u, p0));
	assert(p0.lifeState == CoopPlayerLifeState::Downed);
	assert(p0.bleedoutRemainingMs == CoopDownedController::kDefaultBleedoutMs);

	// 2. P1 approaches within 2.2m and holds revive for 2.5s -> P0 revived!
	CoopReviveActionInput rev{};
	rev.helperPlayerId = 1u;
	rev.targetPlayerId = 0u;
	rev.helperPos = { 101.0f, 200.5f, 15.0f };
	rev.holdingRevive = true;

	bool revivedP0 = false;
	for(int step = 0; step < 30; ++step){
		const auto ev = ctrl.Step(100u, { rev });
		if(!ev.revivedPlayers.empty()){
			assert(ev.revivedPlayers[0] == 0u);
			revivedP0 = true;
			break;
		}
	}
	assert(revivedP0);
	assert(ctrl.GetPlayerState(0u, p0));
	assert(p0.lifeState == CoopPlayerLifeState::Alive);
	assert(ctrl.SharedLivesRemaining() == 1u);

	// 3. P1 bleeds out -> consumes the 1 shared life and enters Respawning -> Alive after 5s.
	assert(ctrl.OnPlayerDowned(1u, { 105.0f, 200.0f, 15.0f }));
	auto ev = ctrl.Step(30000u, {});
	assert(ctrl.SharedLivesRemaining() == 0u);
	CoopPlayerDownedState p1{};
	assert(ctrl.GetPlayerState(1u, p1));
	assert(p1.lifeState == CoopPlayerLifeState::Respawning);

	ev = ctrl.Step(5000u, {});
	assert(ev.respawnedPlayers.size() == 1u && ev.respawnedPlayers[0] == 1u);
	assert(ctrl.GetPlayerState(1u, p1));
	assert(p1.lifeState == CoopPlayerLifeState::Alive);

	// 4. With 0 shared lives left, P0 busted -> Spectating, still alive P1 prevents wipe.
	assert(ctrl.OnPlayerBusted(0u, { 100.0f, 200.0f, 15.0f }));
	assert(ctrl.GetPlayerState(0u, p0));
	assert(p0.lifeState == CoopPlayerLifeState::Spectating);
	assert(!ctrl.IsTeamWiped());
	assert(ctrl.ShouldSuppressMissionDeathArrest());

	// 5. P1 goes down with 0 lives and nobody alive -> immediate Team Wipe -> deatharrest released!
	assert(ctrl.OnPlayerDowned(1u, { 110.0f, 200.0f, 15.0f }));
	assert(ctrl.IsTeamWiped());
	assert(!ctrl.ShouldSuppressMissionDeathArrest());

	std::printf("PASS test-coop-downed\n");
	return 0;
}
