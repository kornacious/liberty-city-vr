#include "NetCoopDifficulty.h"

#include <cassert>
#include <cmath>
#include <cstdio>

int main()
{
	using namespace lcvr::net;

	// Classic stays strictly 1.0x for 1..4 players.
	for(uint8_t p = 1; p <= 4; ++p){
		const auto s = ComputeCoopDifficultyScaling(CoopDifficultyPreset::Classic, p);
		assert(std::fabs(s.enemyHealthMul - 1.0f) < 1e-4f);
		assert(std::fabs(s.incomingNpcDmgMul - 1.0f) < 1e-4f);
		assert(s.defaultSharedLives == 4u);
	}

	// Co-op Balanced scales monotonically from 1p -> 4p.
	const auto b1 = ComputeCoopDifficultyScaling(CoopDifficultyPreset::CoopBalanced, 1);
	const auto b2 = ComputeCoopDifficultyScaling(CoopDifficultyPreset::CoopBalanced, 2);
	const auto b3 = ComputeCoopDifficultyScaling(CoopDifficultyPreset::CoopBalanced, 3);
	const auto b4 = ComputeCoopDifficultyScaling(CoopDifficultyPreset::CoopBalanced, 4);
	assert(b1.enemyHealthMul < b2.enemyHealthMul);
	assert(b2.enemyHealthMul < b3.enemyHealthMul);
	assert(b3.enemyHealthMul < b4.enemyHealthMul);
	assert(b4.enemyHealthMul >= 1.9f && b4.enemyHealthMul <= 2.0f);
	assert(b1.defaultSharedLives == 3u);

	// Liberty Nightmare is strictly harder than Hard, with 1 shared life.
	const auto h4 = ComputeCoopDifficultyScaling(CoopDifficultyPreset::Hard, 4);
	const auto n4 = ComputeCoopDifficultyScaling(CoopDifficultyPreset::LibertyNightmare, 4);
	assert(n4.enemyHealthMul > h4.enemyHealthMul);
	assert(n4.incomingNpcDmgMul > h4.incomingNpcDmgMul);
	assert(n4.defaultSharedLives == 1u);

	// Accuracy and health clamp safely.
	assert(ScaleMissionPedAccuracy(90u, n4) <= 95u);
	assert(ScaleMissionPedHealth(100.0f, n4) <= 600.0f);

	// Hostile-only filter never scales friendly/escort NPCs or player proxies.
	assert(!ShouldScaleMissionPedForDifficulty(true, false, true, true, true));   // friendly escort
	assert(!ShouldScaleMissionPedForDifficulty(true, true, false, true, true));   // player proxy
	assert(!ShouldScaleMissionPedForDifficulty(false, false, false, true, true)); // non-mission ped
	assert(ShouldScaleMissionPedForDifficulty(true, false, false, true, false));  // hostile mission target

	std::printf("PASS test-coop-difficulty\n");
	return 0;
}
