#include "VrHapticProfiles.h"

#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace VrHapticProfiles;

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

int main()
{
	const HapticPulse light = GetHapticPulse(HAPTIC_WEAPON_LIGHT);
	const HapticPulse med = GetHapticPulse(HAPTIC_WEAPON_MEDIUM);
	const HapticPulse heavy = GetHapticPulse(HAPTIC_WEAPON_HEAVY);
	check(light.amplitude < med.amplitude && med.amplitude < heavy.amplitude, "recoil amplitude scales by weapon class");
	check(light.durationMs < med.durationMs && med.durationMs < heavy.durationMs, "recoil duration scales by weapon class");
	check(light.frequencyHz > med.frequencyHz && med.frequencyHz > heavy.frequencyHz, "heavier weapons use lower rumble frequency");

	const HapticPulse hover = GetHapticPulse(HAPTIC_UI_HOVER);
	const HapticPulse click = GetHapticPulse(HAPTIC_UI_CLICK);
	check(hover.amplitude < click.amplitude && hover.durationMs < click.durationMs, "UI click stronger and longer than hover");

	check(ClassifyWeaponHaptic(2) == HAPTIC_WEAPON_LIGHT, "Colt45 classified light");
	check(ClassifyWeaponHaptic(5) == HAPTIC_WEAPON_MEDIUM, "AK47 classified medium");
	check(ClassifyWeaponHaptic(4) == HAPTIC_WEAPON_HEAVY, "Shotgun classified heavy");
	check(ClassifyWeaponHaptic(8) == HAPTIC_WEAPON_HEAVY, "Rocket launcher classified heavy");

	// Clamping and NaN safety.
	const HapticPulse zero = GetHapticPulse(HAPTIC_WEAPON_HEAVY, 0.0f);
	check(zero.amplitude == 0.0f, "zero scale produces zero amplitude");
	const HapticPulse clamped = GetHapticPulse(HAPTIC_WEAPON_HEAVY, 5.0f);
	check(clamped.amplitude <= 1.0f && clamped.amplitude > 0.9f, "amplitude clamped to [0, 1]");
	const HapticPulse nanScale = GetHapticPulse(HAPTIC_WEAPON_HEAVY, std::numeric_limits<float>::quiet_NaN());
	check(nanScale.amplitude == 0.0f, "NaN scale safely clamps to 0");

	std::printf("PASS test-vr-haptic-profiles\n");
	return 0;
}
