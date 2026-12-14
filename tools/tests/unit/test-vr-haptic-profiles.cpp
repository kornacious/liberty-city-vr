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

	// Thumb actuator routing for Touch Pro.
	check(EventPrefersThumbActuator(HAPTIC_UI_CLICK), "UI click prefers thumb actuator");
	check(EventPrefersThumbActuator(HAPTIC_UI_HOVER), "UI hover prefers thumb actuator");
	check(EventPrefersThumbActuator(HAPTIC_WEAPON_RELOAD), "Reload prefers thumb actuator");
	check(EventPrefersThumbActuator(HAPTIC_HOLSTER_SNAP), "Holster snap prefers thumb actuator");
	check(!EventPrefersThumbActuator(HAPTIC_WEAPON_HEAVY), "Heavy weapon stays off thumb actuator");

	// Procedural PCM waveform synthesis for XR_FB_haptic_pcm.
	float lightPcm[kMaxPcmSamples] = {};
	float heavyPcm[kMaxPcmSamples] = {};
	const unsigned int lightN = SynthesizeEventPcm(
		HAPTIC_WEAPON_LIGHT, 1.0f, kDefaultPcmSampleRateHz, lightPcm, kMaxPcmSamples);
	const unsigned int heavyN = SynthesizeEventPcm(
		HAPTIC_WEAPON_HEAVY, 1.0f, kDefaultPcmSampleRateHz, heavyPcm, kMaxPcmSamples);
	check(lightN >= 8u && heavyN > lightN, "heavy weapon PCM longer than light weapon PCM");
	float lightEnergy = 0.0f, heavyEnergy = 0.0f;
	for(unsigned int i = 0; i < lightN; ++i){
		check(std::isfinite(lightPcm[i]) && lightPcm[i] >= -1.0f && lightPcm[i] <= 1.0f, "light PCM finite and bounded");
		lightEnergy += lightPcm[i] * lightPcm[i];
	}
	for(unsigned int i = 0; i < heavyN; ++i){
		check(std::isfinite(heavyPcm[i]) && heavyPcm[i] >= -1.0f && heavyPcm[i] <= 1.0f, "heavy PCM finite and bounded");
		heavyEnergy += heavyPcm[i] * heavyPcm[i];
	}
	check(heavyEnergy > lightEnergy * 2.0f, "heavy weapon PCM carries higher energy than light weapon");
	check(std::fabs(heavyPcm[heavyN - 1u]) <= 0.12f, "PCM tail fades cleanly near end");

	// Verify all haptic events synthesize cleanly and zero scale returns 0 samples.
	for(int e = 0; e < HAPTIC_EVENT_COUNT; ++e){
		float buf[kMaxPcmSamples] = {};
		const unsigned int n = SynthesizeEventPcm(
			static_cast<HapticEvent>(e), 1.0f, kDefaultPcmSampleRateHz, buf, kMaxPcmSamples);
		check(n >= 8u && n <= kMaxPcmSamples, "every event produces valid PCM buffer");
	}
	check(SynthesizeEventPcm(HAPTIC_WEAPON_HEAVY, 0.0f, kDefaultPcmSampleRateHz, heavyPcm, kMaxPcmSamples) == 0u,
	      "zero scale produces empty PCM");

	// Continuous steering-wheel engine/road texture PCM.
	float phase = 0.0f;
	float paved[160] = {};
	float rough[160] = {};
	check(SynthesizeEngineRoadPcm(0.6f, 0.5f, false, kDefaultPcmSampleRateHz, paved, 160u, phase) == 160u,
	      "engine/road PCM writes requested samples");
	check(phase >= 0.0f && phase < 6.3f, "engine/road phase wraps cleanly");
	float pavedPeak = 0.0f, roughPeak = 0.0f;
	float phase2 = 0.0f;
	SynthesizeEngineRoadPcm(0.6f, 0.5f, true, kDefaultPcmSampleRateHz, rough, 160u, phase2);
	for(unsigned int i = 0; i < 160u; ++i){
		check(std::fabs(paved[i]) <= 0.18f && std::fabs(rough[i]) <= 0.18f, "engine/road texture stays gentle");
		if(std::fabs(paved[i]) > pavedPeak) pavedPeak = std::fabs(paved[i]);
		if(std::fabs(rough[i]) > roughPeak) roughPeak = std::fabs(rough[i]);
	}
	check(roughPeak > pavedPeak, "heavy/off-road texture stronger than smooth paved");

	std::printf("PASS test-vr-haptic-profiles\n");
	return 0;
}
