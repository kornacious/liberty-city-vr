#pragma once
#ifndef LIBERTYVR_VR_HAPTIC_PROFILES_H
#define LIBERTYVR_VR_HAPTIC_PROFILES_H

#include <algorithm>
#include <cmath>

namespace VrHapticProfiles {

enum HapticEvent
{
	HAPTIC_WEAPON_LIGHT   = 0, // Pistol, Uzi, melee swing
	HAPTIC_WEAPON_MEDIUM  = 1, // AK47, M16, Flamethrower
	HAPTIC_WEAPON_HEAVY   = 2, // Shotgun, Sniper, Rocket Launcher
	HAPTIC_WEAPON_RELOAD  = 3, // Magazine / chamber click
	HAPTIC_UI_HOVER       = 4, // PDA / Radio soft hover detent
	HAPTIC_UI_CLICK       = 5, // PDA / Radio tactile press detent
	HAPTIC_HOLSTER_SNAP   = 6, // Holster draw / stow snap
	HAPTIC_VEHICLE_GRAB   = 7, // Steering wheel grab / release
	HAPTIC_VEHICLE_IMPACT = 8, // Vehicle collision thud
	HAPTIC_EVENT_COUNT    = 9
};

struct HapticPulse
{
	float amplitude;   // [0.0, 1.0]
	float frequencyHz; // [40.0, 320.0]
	float durationMs;  // [8.0, 250.0]
};

inline float ClampFloat(float v, float lo, float hi)
{
	if(!std::isfinite(v))
		return lo;
	return std::max(lo, std::min(hi, v));
}

inline HapticPulse GetHapticPulse(HapticEvent event, float intensityScale = 1.0f)
{
	static constexpr HapticPulse kTable[HAPTIC_EVENT_COUNT] = {
		/* HAPTIC_WEAPON_LIGHT   */ { 0.48f, 165.0f,  40.0f },
		/* HAPTIC_WEAPON_MEDIUM  */ { 0.74f, 120.0f,  65.0f },
		/* HAPTIC_WEAPON_HEAVY   */ { 0.96f,  75.0f, 110.0f },
		/* HAPTIC_WEAPON_RELOAD  */ { 0.36f, 210.0f,  26.0f },
		/* HAPTIC_UI_HOVER       */ { 0.14f, 240.0f,  14.0f },
		/* HAPTIC_UI_CLICK       */ { 0.32f, 185.0f,  26.0f },
		/* HAPTIC_HOLSTER_SNAP   */ { 0.42f, 150.0f,  34.0f },
		/* HAPTIC_VEHICLE_GRAB   */ { 0.30f, 110.0f,  32.0f },
		/* HAPTIC_VEHICLE_IMPACT */ { 0.85f,  65.0f,  95.0f },
	};

	const int idx = (event >= 0 && event < HAPTIC_EVENT_COUNT) ? static_cast<int>(event) : 0;
	HapticPulse p = kTable[idx];
	const float scale = ClampFloat(intensityScale, 0.0f, 2.0f);
	p.amplitude = ClampFloat(p.amplitude * scale, 0.0f, 1.0f);
	p.frequencyHz = ClampFloat(p.frequencyHz, 40.0f, 320.0f);
	p.durationMs = ClampFloat(p.durationMs, 8.0f, 250.0f);
	return p;
}

// Maps GTA III eWeaponType integer IDs to differentiated recoil profiles:
// 0=Unarmed, 1=Bat, 2=Colt45, 3=Uzi, 4=Shotgun, 5=AK47, 6=M16, 7=Sniper,
// 8=Rocket, 9=Flamethrower, 10=Molotov, 11=Grenade, 12=Detonator.
inline HapticEvent ClassifyWeaponHaptic(int weaponType)
{
	switch(weaponType){
	case 4: // WEAPONTYPE_SHOTGUN
	case 7: // WEAPONTYPE_SNIPERRIFLE
	case 8: // WEAPONTYPE_ROCKETLAUNCHER
		return HAPTIC_WEAPON_HEAVY;
	case 5: // WEAPONTYPE_CHAINGUN / AK47
	case 6: // WEAPONTYPE_M16
	case 9: // WEAPONTYPE_FLAMETHROWER
		return HAPTIC_WEAPON_MEDIUM;
	case 0: // WEAPONTYPE_UNARMED
	case 1: // WEAPONTYPE_BASEBALLBAT
	case 2: // WEAPONTYPE_COLT45
	case 3: // WEAPONTYPE_UZI
	case 10: // WEAPONTYPE_MOLOTOV
	case 11: // WEAPONTYPE_GRENADE
	case 12: // WEAPONTYPE_DETONATOR
	default:
		return HAPTIC_WEAPON_LIGHT;
	}
}

// Returns true for events that benefit from Meta Touch Pro's localized thumb
// actuator (HAPTIC_LOCATION_THUMB) in addition to main-motor feedback.
inline bool EventPrefersThumbActuator(HapticEvent event)
{
	switch(event){
	case HAPTIC_WEAPON_RELOAD:
	case HAPTIC_UI_HOVER:
	case HAPTIC_UI_CLICK:
	case HAPTIC_HOLSTER_SNAP:
		return true;
	default:
		return false;
	}
}

inline constexpr float kDefaultPcmSampleRateHz = 4000.0f;
inline constexpr unsigned int kMaxPcmSamples = 512u;

// Synthesizes a procedural PCM haptic waveform ([-1, 1]) for XR_FB_haptic_pcm
// with multi-stage mechanical envelopes (muzzle impulse + slide/bolt click,
// dual-click mag detent, chassis shockwave). Returns sample count written.
inline unsigned int SynthesizeEventPcm(HapticEvent event, float intensityScale,
                                       float sampleRateHz, float *outSamples,
                                       unsigned int maxSamples)
{
	if(!outSamples || maxSamples == 0u)
		return 0u;
	const float rate = ClampFloat(sampleRateHz > 0.0f ? sampleRateHz : kDefaultPcmSampleRateHz,
	                              200.0f, 8000.0f);
	const HapticPulse base = GetHapticPulse(event, intensityScale);
	if(base.amplitude <= 0.001f)
		return 0u;

	const float durationSec = base.durationMs * 0.001f;
	unsigned int count = static_cast<unsigned int>(std::lround(durationSec * rate));
	if(count < 8u) count = 8u;
	if(count > maxSamples) count = maxSamples;

	constexpr float kTwoPi = 6.283185307179586f;
	const float invRate = 1.0f / rate;
	const float invDur = 1.0f / (durationSec > 1e-4f ? durationSec : 1e-4f);

	for(unsigned int i = 0; i < count; ++i){
		const float t = static_cast<float>(i) * invRate;
		const float u = t * invDur; // [0, 1]
		float s = 0.0f;
		switch(event){
		case HAPTIC_WEAPON_LIGHT: {
			// Sharp muzzle snap + metallic slide return click near 55% duration.
			const float attack = std::exp(-t * 95.0f) * std::sin(kTwoPi * 215.0f * t);
			const float dtSlide = t - 0.020f;
			const float slide = dtSlide >= 0.0f ?
				0.48f * std::exp(-dtSlide * 140.0f) * std::sin(kTwoPi * 175.0f * dtSlide) : 0.0f;
			s = attack + slide;
			break;
		}
		case HAPTIC_WEAPON_MEDIUM: {
			// Crisp rifle recoil punch + secondary bolt-carrier cycle thump.
			const float kick = std::exp(-t * 52.0f) *
				(0.75f * std::sin(kTwoPi * 135.0f * t) + 0.25f * std::sin(kTwoPi * 240.0f * t));
			const float dtBolt = t - 0.028f;
			const float bolt = dtBolt >= 0.0f ?
				0.45f * std::exp(-dtBolt * 95.0f) * std::sin(kTwoPi * 108.0f * dtBolt) : 0.0f;
			s = kick + bolt;
			break;
		}
		case HAPTIC_WEAPON_HEAVY: {
			// Deep shotgun/sniper/rocket shockwave with sub-harmonic punch.
			const float boom = std::exp(-t * 24.0f) *
				(0.65f * std::sin(kTwoPi * 72.0f * t) + 0.35f * std::sin(kTwoPi * 44.0f * t));
			const float dtAction = t - 0.052f;
			const float snap = dtAction >= 0.0f ?
				0.32f * std::exp(-dtAction * 110.0f) * std::sin(kTwoPi * 165.0f * dtAction) : 0.0f;
			s = boom + snap;
			break;
		}
		case HAPTIC_WEAPON_RELOAD: {
			// Crisp dual-click magazine seat & latch detent.
			const float click1 = std::exp(-t * 220.0f) * std::sin(kTwoPi * 210.0f * t);
			const float dt2 = t - 0.011f;
			const float click2 = dt2 >= 0.0f ?
				0.85f * std::exp(-dt2 * 240.0f) * std::sin(kTwoPi * 260.0f * dt2) : 0.0f;
			s = click1 + click2;
			break;
		}
		case HAPTIC_UI_HOVER: {
			// Smooth cosine-windowed micro-detent.
			const float win = 0.5f - 0.5f * std::cos(kTwoPi * u);
			s = win * std::sin(kTwoPi * 235.0f * t);
			break;
		}
		case HAPTIC_UI_CLICK: {
			// Sharp tactile switch click.
			s = std::exp(-t * 160.0f) * std::sin(kTwoPi * 195.0f * t);
			break;
		}
		case HAPTIC_HOLSTER_SNAP: {
			// Holster seat thump followed by retention click.
			const float seat = std::exp(-t * 110.0f) * std::sin(kTwoPi * 145.0f * t);
			const float dtLock = t - 0.014f;
			const float lock = dtLock >= 0.0f ?
				0.65f * std::exp(-dtLock * 190.0f) * std::sin(kTwoPi * 230.0f * dtLock) : 0.0f;
			s = seat + lock;
			break;
		}
		case HAPTIC_VEHICLE_GRAB: {
			const float env = std::sin(3.14159265f * u) * std::exp(-t * 55.0f);
			s = env * std::sin(kTwoPi * 110.0f * t);
			break;
		}
		case HAPTIC_VEHICLE_IMPACT:
		default: {
			// Chassis jolt + damped metallic crunch.
			const float thud = std::exp(-t * 28.0f) *
				(0.70f * std::sin(kTwoPi * 58.0f * t) + 0.30f * std::sin(kTwoPi * 96.0f * t));
			s = thud;
			break;
		}
		}
		// Smooth tail fade in the final 10% so buffers never click at end.
		const float tail = u > 0.90f ? (1.0f - u) * 10.0f : 1.0f;
		outSamples[i] = ClampFloat(s * base.amplitude * tail, -1.0f, 1.0f);
	}
	return count;
}

// Synthesizes a subtle, phase-continuous steering-wheel engine & road texture
// chunk for XR_FB_haptic_pcm (append=true) while gripping the wheel.
inline unsigned int SynthesizeEngineRoadPcm(float speedNorm, float throttle,
                                            bool offRoad, float sampleRateHz,
                                            float *outSamples,
                                            unsigned int sampleCount,
                                            float &phaseInOut)
{
	if(!outSamples || sampleCount == 0u)
		return 0u;
	const float rate = ClampFloat(sampleRateHz > 0.0f ? sampleRateHz : kDefaultPcmSampleRateHz,
	                              200.0f, 8000.0f);
	const float spd = ClampFloat(speedNorm, 0.0f, 1.0f);
	const float thr = ClampFloat(throttle, 0.0f, 1.0f);
	// Engine purr frequency rises smoothly from idle (~46 Hz) to high RPM (~98 Hz).
	const float engFreq = 46.0f + 52.0f * ClampFloat(spd * 0.65f + thr * 0.45f, 0.0f, 1.0f);
	const float roadFreq = offRoad ? (32.0f + 44.0f * spd) : (64.0f + 55.0f * spd);
	// Keep continuous feedback intentionally gentle so long drives never fatigue hands.
	const float engAmp = 0.032f + 0.048f * thr + 0.025f * spd;
	const float roadAmp = spd * (offRoad ? 0.075f : 0.028f);

	constexpr float kTwoPi = 6.283185307179586f;
	const float invRate = 1.0f / rate;
	float phase = std::isfinite(phaseInOut) ? phaseInOut : 0.0f;
	for(unsigned int i = 0; i < sampleCount; ++i){
		const float eng = std::sin(phase);
		const float road = std::sin(phase * (roadFreq / engFreq) + 0.7f);
		outSamples[i] = ClampFloat(eng * engAmp + road * roadAmp, -0.18f, 0.18f);
		phase += kTwoPi * engFreq * invRate;
		if(phase >= kTwoPi)
			phase -= kTwoPi * std::floor(phase / kTwoPi);
	}
	phaseInOut = phase;
	return sampleCount;
}

} // namespace VrHapticProfiles

#endif
