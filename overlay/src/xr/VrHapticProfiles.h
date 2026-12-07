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

} // namespace VrHapticProfiles

#endif
