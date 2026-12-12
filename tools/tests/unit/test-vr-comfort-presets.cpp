#include "VrComfortPresets.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace VrComfortPresets;

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

int main()
{
	const ComfortPresetValues seated = GetComfortPreset(COMFORT_PRESET_SEATED);
	const ComfortPresetValues standard = GetComfortPreset(COMFORT_PRESET_STANDARD);
	const ComfortPresetValues physical = GetComfortPreset(COMFORT_PRESET_FULL_PHYSICAL);

	check(seated.seatedMode && seated.snapTurn && seated.vignetteEnabled && !seated.physicalDriving, "seated preset maximizes comfort");
	check(!standard.seatedMode && standard.snapTurn && standard.vignetteEnabled && standard.physicalDriving, "standard preset balances comfort and immersion");
	check(!physical.seatedMode && !physical.snapTurn && !physical.vignetteEnabled && physical.physicalDriving && !physical.bodyRelativeMovement, "full physical preset disables artificial comfort guards and uses head-relative movement");

	check(MatchComfortPreset(seated) == COMFORT_PRESET_SEATED, "matches seated preset");
	check(MatchComfortPreset(standard) == COMFORT_PRESET_STANDARD, "matches standard preset");
	check(MatchComfortPreset(physical) == COMFORT_PRESET_FULL_PHYSICAL, "matches full physical preset");

	ComfortPresetValues custom = standard;
	custom.vignetteStrengthPercent = 42;
	check(MatchComfortPreset(custom) == -1, "custom modified preset returns -1");

	check(ClampPreset(-5) == COMFORT_PRESET_STANDARD, "negative preset clamps to standard");
	check(ClampPreset(99) == COMFORT_PRESET_STANDARD, "out-of-range preset clamps to standard");
	check(std::strcmp(ComfortPresetName(COMFORT_PRESET_SEATED), "COMFORT / SEATED") == 0, "seated preset display name");

	std::printf("PASS test-vr-comfort-presets\n");
	return 0;
}
