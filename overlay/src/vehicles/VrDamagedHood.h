#pragma once

#include <cmath>

namespace VrDamagedHood {

enum eMode {
	MODE_CRACKED_LATCH_BREAKAWAY = 0,
	MODE_INSTANT_BREAKAWAY = 1,
	MODE_VANILLA = 2,
	MODE_COUNT = 3
};

// Cracked-latch angle bounds in radians.
// Standard rear-hinged hoods pivot near the cowl/windshield; keeping them in
// 3.0..10.5 deg shows an unmistakable unlatched/rattling hood and escaping
// smoke while staying below the VR driver's forward sightline across stock PC,
// Tri-Pack III, and original Xbox vehicles.
static constexpr float kCrackedMinAngleRad = 0.05235988f;     // 3.0 deg
static constexpr float kCrackedMaxAngleRad = 0.18325957f;     // 10.5 deg

// Reverse-hinged hoods (HANDLING_REV_BONNET) lift their trailing edge directly
// in front of the windshield, so clamp them tighter (2.5..7.5 deg).
static constexpr float kRevCrackedMinAngleRad = 0.04363323f;  // 2.5 deg
static constexpr float kRevCrackedMaxAngleRad = 0.13089969f;  // 7.5 deg

// Forward ground speed along the vehicle nose in GTA III engine units
// (1.0 ~= 180 km/h). 0.30 ~= 54 km/h (~33.5 mph): slow maneuvering keeps the
// hood visibly cracked and rattling; accelerating down a street tears it off.
static constexpr float kBreakawayForwardSpeed = 0.30f;

// Speed at which airflow starts visibly lifting/fluttering the cracked hood
// against the secondary latch (~18 km/h / 11 mph).
static constexpr float kAirflowLiftStartSpeed = 0.10f;

// Damped metallic stop bounce inside the narrow cracked-latch band (replaces
// the harsh -0.8f vanilla bounce so the hood rattles without buzzing).
static constexpr float kLatchStopBounce = -0.35f;

// Upward clearance kick applied to a bonnet detached by aerodynamic breakaway
// so it sails cleanly over the VR windshield instead of clipping the cabin.
static constexpr float kBreakawayUpOffset = 0.25f;
static constexpr float kBreakawayUpSpeed = 0.18f;
static constexpr float kBreakawayPitchSpin = 0.12f;

inline int ClampMode(int mode)
{
	return (mode >= 0 && mode < MODE_COUNT) ? mode : MODE_CRACKED_LATCH_BREAKAWAY;
}

inline int CycleMode(int mode, int direction)
{
	const int cur = ClampMode(mode);
	const int step = direction < 0 ? -1 : 1;
	return (cur + step + MODE_COUNT) % MODE_COUNT;
}

inline const char *GetModeName(int mode)
{
	switch(ClampMode(mode)){
	case MODE_CRACKED_LATCH_BREAKAWAY:
		return "CRACKED LATCH + BREAKAWAY";
	case MODE_INSTANT_BREAKAWAY:
		return "INSTANT BREAKAWAY";
	case MODE_VANILLA:
	default:
		return "VANILLA";
	}
}

inline bool IsReverseHinged(float doorMinAngle, float doorMaxAngle)
{
	return std::fabs(doorMinAngle) > std::fabs(doorMaxAngle);
}

inline bool ShouldDetachAtSpeed(int mode, float forwardSpeed)
{
	const int clamped = ClampMode(mode);
	if(clamped == MODE_INSTANT_BREAKAWAY)
		return true;
	if(clamped != MODE_CRACKED_LATCH_BREAKAWAY)
		return false;
	return std::isfinite(forwardSpeed) && forwardSpeed >= kBreakawayForwardSpeed;
}

// Called once per simulation tick (CAutomobile::ProcessControl) while
// DOOR_STATUS_SWINGING and MODE_CRACKED_LATCH_BREAKAWAY are active below
// breakaway speed. Gently lifts the unlatched hood toward the upper safety
// catch as speed builds toward breakaway.
inline void ApplyCrackedLatchAirflowTick(
	float &angle, float &angVel,
	float doorMinAngle, float doorMaxAngle,
	float forwardSpeed, float timeStepSeconds)
{
	if(!std::isfinite(angle)) angle = 0.0f;
	if(!std::isfinite(angVel)) angVel = 0.0f;
	if(!std::isfinite(forwardSpeed) || !std::isfinite(timeStepSeconds) ||
	   timeStepSeconds <= 0.0f || forwardSpeed <= kAirflowLiftStartSpeed)
		return;

	const float span = kBreakawayForwardSpeed - kAirflowLiftStartSpeed;
	float t = (forwardSpeed - kAirflowLiftStartSpeed) / span;
	if(t < 0.0f) t = 0.0f;
	if(t > 1.0f) t = 1.0f;

	const bool rev = IsReverseHinged(doorMinAngle, doorMaxAngle);
	const float authoredOpen = std::fabs(rev ? doorMinAngle : doorMaxAngle);
	const float baseMin = rev ? kRevCrackedMinAngleRad : kCrackedMinAngleRad;
	const float baseMax = rev ? kRevCrackedMaxAngleRad : kCrackedMaxAngleRad;
	const float maxMag = (authoredOpen > 0.0f && authoredOpen < baseMax) ? authoredOpen : baseMax;
	const float minMag = baseMin < maxMag ? baseMin : maxMag;

	const float sign = rev ? -1.0f : 1.0f;
	const float targetAngle = sign * (minMag + (maxMag - minMag) * t);
	const float dtScale = timeStepSeconds > 0.1f ? 0.1f : timeStepSeconds;
	angVel += (targetAngle - angle) * (2.5f * dtScale);
}

// Pure, idempotent clamp called in CAutomobile::ProcessSwingingDoor after
// CDoor::Process. Safe when Render() executes more than once per frame
// (stereo eyes or vehicle mirrors) and never overwrites the door's authored
// vanilla min/max bounds so switching back to VANILLA restores full swing.
inline void ClampCrackedLatchDoor(
	float &angle, float &angVel,
	float doorMinAngle, float doorMaxAngle)
{
	if(!std::isfinite(angle)) angle = 0.0f;
	if(!std::isfinite(angVel)) angVel = 0.0f;

	const bool rev = IsReverseHinged(doorMinAngle, doorMaxAngle);
	const float baseMin = rev ? kRevCrackedMinAngleRad : kCrackedMinAngleRad;
	const float baseMax = rev ? kRevCrackedMaxAngleRad : kCrackedMaxAngleRad;

	const float authoredOpen = std::fabs(rev ? doorMinAngle : doorMaxAngle);
	const float clampedMax = (authoredOpen > 0.0f && authoredOpen < baseMax) ? authoredOpen : baseMax;
	const float clampedMin = baseMin < clampedMax ? baseMin : clampedMax;

	const float lo = rev ? -clampedMax : clampedMin;
	const float hi = rev ? -clampedMin : clampedMax;

	if(angle > hi){
		angle = hi;
		if(angVel > 0.0f)
			angVel *= kLatchStopBounce;
	}else if(angle < lo){
		angle = lo;
		if(angVel < 0.0f)
			angVel *= kLatchStopBounce;
	}
}

} // namespace VrDamagedHood
