#pragma once
#ifndef LIBERTYVR_VR_WEAPON_RELOAD_H
#define LIBERTYVR_VR_WEAPON_RELOAD_H

#include <cmath>
#include <cstdint>

namespace VrWeaponReload {

// GTA III eWeaponType values mirrored cleanly so this header is host-testable
// without pulling in re3 engine headers.
constexpr int kWeaponColt45         = 2;
constexpr int kWeaponUzi            = 3;
constexpr int kWeaponShotgun        = 4;
constexpr int kWeaponAk47           = 5;
constexpr int kWeaponM16            = 6;
constexpr int kWeaponSniperRifle    = 7;
constexpr int kWeaponRocketLauncher = 8;

enum ReloadKind
{
	RELOAD_NONE = 0,
	RELOAD_MAGAZINE = 1,               // Colt45, Uzi
	RELOAD_SHOTGUN_SHELL_AND_PUMP = 2, // Shotgun: breech shell insert + pump rack
	RELOAD_RIFLE_MAG_AND_BOLT = 3,     // AK47, M16: receiver mag + charging handle
	RELOAD_SNIPER_MAG_AND_BOLT = 4,    // Sniper: mag + bolt cycle
	RELOAD_ROCKET_REAR_LOAD = 5,       // Rocket launcher: warhead tube insert
};

inline ReloadKind ClassifyReloadKind(int weaponType)
{
	switch(weaponType){
	case kWeaponColt45:
	case kWeaponUzi:
		return RELOAD_MAGAZINE;
	case kWeaponShotgun:
		return RELOAD_SHOTGUN_SHELL_AND_PUMP;
	case kWeaponAk47:
	case kWeaponM16:
		return RELOAD_RIFLE_MAG_AND_BOLT;
	case kWeaponSniperRifle:
		return RELOAD_SNIPER_MAG_AND_BOLT;
	case kWeaponRocketLauncher:
		return RELOAD_ROCKET_REAR_LOAD;
	default:
		return RELOAD_NONE;
	}
}

inline bool IsManualReloadWeapon(int weaponType, bool inVehicle = false)
{
	const ReloadKind kind = ClassifyReloadKind(weaponType);
	if(kind == RELOAD_NONE)
		return false;
	if(inVehicle)
		return kind == RELOAD_MAGAZINE;
	return true;
}

inline bool RequiresActionCycle(int weaponType)
{
	const ReloadKind kind = ClassifyReloadKind(weaponType);
	return kind == RELOAD_SHOTGUN_SHELL_AND_PUMP ||
	       kind == RELOAD_RIFLE_MAG_AND_BOLT ||
	       kind == RELOAD_SNIPER_MAG_AND_BOLT;
}

// Per-weapon magazine/shell/warhead insertion socket offset in weapon aim basis
// (meters along right, up, forward from gAimMatrix origin).
inline void GetMagSocketOffset(int weaponType, float &outRight, float &outUp, float &outFwd)
{
	switch(weaponType){
	case kWeaponUzi:
		outRight = 0.0f; outUp = -0.068f; outFwd = 0.022f; break;
	case kWeaponShotgun:
		outRight = 0.0f; outUp = -0.025f; outFwd = 0.145f; break;
	case kWeaponAk47:
		outRight = 0.0f; outUp = -0.055f; outFwd = 0.165f; break;
	case kWeaponM16:
		outRight = 0.0f; outUp = -0.052f; outFwd = 0.155f; break;
	case kWeaponSniperRifle:
		outRight = 0.0f; outUp = -0.045f; outFwd = 0.140f; break;
	case kWeaponRocketLauncher:
		outRight = 0.0f; outUp = 0.015f; outFwd = 0.280f; break;
	case kWeaponColt45:
	default:
		outRight = 0.0f; outUp = -0.060f; outFwd = 0.020f; break;
	}
}

inline float GetSocketSnapRadius(int weaponType)
{
	switch(weaponType){
	case kWeaponRocketLauncher:
		return 0.185f;
	case kWeaponShotgun:
	case kWeaponAk47:
	case kWeaponM16:
	case kWeaponSniperRifle:
		return 0.140f;
	default:
		return 0.115f;
	}
}

// Per-weapon charging handle / pump foregrip / bolt handle anchor in aim basis.
inline void GetActionHandleOffset(int weaponType, float &outRight, float &outUp, float &outFwd)
{
	switch(weaponType){
	case kWeaponShotgun:
		// Pump foregrip along lower barrel
		outRight = 0.0f; outUp = -0.030f; outFwd = 0.340f; break;
	case kWeaponAk47:
		// Right-side AK charging handle
		outRight = 0.045f; outUp = 0.028f; outFwd = 0.140f; break;
	case kWeaponM16:
		// Top-rear T-handle / bolt catch
		outRight = 0.0f; outUp = 0.048f; outFwd = 0.045f; break;
	case kWeaponSniperRifle:
		// Right-side bolt handle
		outRight = 0.048f; outUp = 0.032f; outFwd = 0.085f; break;
	default:
		outRight = 0.0f; outUp = 0.020f; outFwd = 0.120f; break;
	}
}

inline float GetActionPullStroke(int weaponType)
{
	switch(weaponType){
	case kWeaponShotgun:     return 0.055f;
	case kWeaponAk47:        return 0.055f;
	case kWeaponM16:         return 0.052f;
	case kWeaponSniperRifle: return 0.048f;
	default:                 return 0.050f;
	}
}

// Visual geometry descriptor for sculpted per-weapon reload props.
enum MagazineShape
{
	SHAPE_STRAIGHT_MAG = 0, // Pistol / Uzi / M16 / Sniper box mag with baseplate + brass cartridge top
	SHAPE_CURVED_MAG   = 1, // AK-47 2-segment curved banana magazine
	SHAPE_SHOTGUN_SHELL = 2, // 12-gauge red hull + brass head
	SHAPE_ROCKET_WARHEAD = 3, // RPG booster shaft + olive warhead + nose cone
};

struct MagazineVisualSpec
{
	MagazineShape shape;
	float halfRight;
	float halfUp;
	float halfForward;
	uint8_t bodyRgb[3];
	uint8_t accentRgb[3];
	uint8_t baseRgb[3];
};

inline MagazineVisualSpec GetMagazineVisualSpec(int weaponType, bool held)
{
	const uint8_t lift = held ? 16u : 0u;
	auto clampU8 = [](int v) -> uint8_t {
		return v < 0 ? 0u : (v > 255 ? 255u : static_cast<uint8_t>(v));
	};
	switch(weaponType){
	case kWeaponUzi:
		return {
			SHAPE_STRAIGHT_MAG, 0.015f, 0.072f, 0.012f,
			{ clampU8(42 + lift), clampU8(46 + lift), clampU8(52 + lift) },
			{ clampU8(186 + lift), clampU8(146 + lift), clampU8(56 + lift) },
			{ clampU8(28 + lift), clampU8(30 + lift), clampU8(34 + lift) },
		};
	case kWeaponShotgun:
		return {
			SHAPE_SHOTGUN_SHELL, 0.011f, 0.032f, 0.011f,
			{ clampU8(178 + lift), clampU8(32 + lift), clampU8(28 + lift) },
			{ clampU8(206 + lift), clampU8(168 + lift), clampU8(64 + lift) },
			{ clampU8(214 + lift), clampU8(182 + lift), clampU8(78 + lift) },
		};
	case kWeaponAk47:
		return {
			SHAPE_CURVED_MAG, 0.015f, 0.088f, 0.026f,
			{ clampU8(74 + lift), clampU8(56 + lift), clampU8(42 + lift) },
			{ clampU8(192 + lift), clampU8(152 + lift), clampU8(58 + lift) },
			{ clampU8(48 + lift), clampU8(38 + lift), clampU8(32 + lift) },
		};
	case kWeaponM16:
		return {
			SHAPE_STRAIGHT_MAG, 0.014f, 0.076f, 0.028f,
			{ clampU8(52 + lift), clampU8(56 + lift), clampU8(62 + lift) },
			{ clampU8(194 + lift), clampU8(156 + lift), clampU8(60 + lift) },
			{ clampU8(34 + lift), clampU8(38 + lift), clampU8(42 + lift) },
		};
	case kWeaponSniperRifle:
		return {
			SHAPE_STRAIGHT_MAG, 0.014f, 0.048f, 0.034f,
			{ clampU8(44 + lift), clampU8(48 + lift), clampU8(54 + lift) },
			{ clampU8(200 + lift), clampU8(162 + lift), clampU8(62 + lift) },
			{ clampU8(30 + lift), clampU8(32 + lift), clampU8(36 + lift) },
		};
	case kWeaponRocketLauncher:
		return {
			SHAPE_ROCKET_WARHEAD, 0.034f, 0.165f, 0.034f,
			{ clampU8(66 + lift), clampU8(82 + lift), clampU8(52 + lift) },
			{ clampU8(188 + lift), clampU8(146 + lift), clampU8(54 + lift) },
			{ clampU8(44 + lift), clampU8(52 + lift), clampU8(42 + lift) },
		};
	case kWeaponColt45:
	default:
		return {
			SHAPE_STRAIGHT_MAG, 0.013f, 0.045f, 0.010f,
			{ clampU8(46 + lift), clampU8(50 + lift), clampU8(56 + lift) },
			{ clampU8(190 + lift), clampU8(150 + lift), clampU8(58 + lift) },
			{ clampU8(30 + lift), clampU8(32 + lift), clampU8(36 + lift) },
		};
	}
}

// Pure math tracker for Stage 2 charging-handle / pump / bolt pull detection.
struct ActionCycleTracker
{
	bool gripping = false;
	float startProj = 0.0f;

	void Reset()
	{
		gripping = false;
		startProj = 0.0f;
	}

	// Returns true once the gripping hand has pulled rearward along barrelFwd
	// by at least `requiredStrokeMeters` since grabbing the action handle.
	bool Update(bool gripHeld, float handProjAlongBarrelFwd, float requiredStrokeMeters)
	{
		if(!std::isfinite(handProjAlongBarrelFwd) || !std::isfinite(requiredStrokeMeters)){
			Reset();
			return false;
		}
		if(!gripHeld){
			Reset();
			return false;
		}
		if(!gripping){
			gripping = true;
			startProj = handProjAlongBarrelFwd;
			return false;
		}
		// Allow forward follow-through without fighting initial grab overshoot.
		if(handProjAlongBarrelFwd > startProj)
			startProj = handProjAlongBarrelFwd;
		const float pullBack = startProj - handProjAlongBarrelFwd;
		if(pullBack >= requiredStrokeMeters){
			Reset();
			return true;
		}
		return false;
	}
};

} // namespace VrWeaponReload

#endif
