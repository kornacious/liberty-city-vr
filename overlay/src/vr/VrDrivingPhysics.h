#pragma once
#ifndef LIBERTYVR_VR_DRIVING_PHYSICS_H
#define LIBERTYVR_VR_DRIVING_PHYSICS_H

#include <algorithm>
#include <cmath>

namespace VrDrivingPhysics {

// Smooth speed-proportional caster return torque for a released steering wheel.
// Replaces instantaneous 0-degree snap with natural unwinding proportional to
// vehicle speed (faster return while driving, gentle relaxation when stopped).
inline float
StepSteeringSelfCenter(float currentAngleRad, float maxAngleRad,
                       float vehicleSpeedUnits, float dtSeconds)
{
	if(!std::isfinite(currentAngleRad) || !std::isfinite(maxAngleRad) || maxAngleRad <= 0.01f)
		return 0.0f;
	const float clamped = std::max(-maxAngleRad, std::min(maxAngleRad, currentAngleRad));
	if(!std::isfinite(dtSeconds) || dtSeconds <= 0.0f)
		return clamped;
	const float dt = std::min(dtSeconds, 0.12f);
	const float speed = std::isfinite(vehicleSpeedUnits) ? std::fabs(vehicleSpeedUnits) : 0.0f;
	// GTA III car move speed is roughly 0..0.9 units/tick (~0..45 m/s).
	// Base return rate 2.2 rad/s at rest, rising smoothly up to 8.5 rad/s at speed.
	const float speedFactor = std::min(1.0f, speed / 0.55f);
	const float rate = 2.2f + speedFactor * 6.3f;
	const float next = clamped * std::exp(-rate * dt);
	return std::fabs(next) < 0.008f ? 0.0f : next;
}

// Maps physical fore/aft yoke displacement (meters along vehicle forward axis
// relative to the neutral grab position) onto normalized Dodo elevator pitch
// in [-1, +1] (push forward -> positive/nose-down, pull back -> negative/nose-up).
inline float
ComputeDodoYokePitch(float forwardDeltaMeters,
                     float deadzoneMeters = 0.025f,
                     float maxTravelMeters = 0.16f)
{
	if(!std::isfinite(forwardDeltaMeters) || maxTravelMeters <= deadzoneMeters)
		return 0.0f;
	const float mag = std::fabs(forwardDeltaMeters);
	if(mag <= deadzoneMeters)
		return 0.0f;
	const float norm = std::min(1.0f, (mag - deadzoneMeters) / (maxTravelMeters - deadzoneMeters));
	return forwardDeltaMeters > 0.0f ? norm : -norm;
}

// Physical IRL crouch detector using HMD local eye height with hysteresis.
// Tracks standing baseline height (automatically rising if the player stands
// taller) and triggers crouch when dropping >= enterDropMeters below standing,
// releasing cleanly once rising above -exitDropMeters.
struct PhysicalCrouchDetector {
	bool baselineValid = false;
	bool crouching = false;
	float standingHeightMeters = 1.60f;
	float crouchDropMeters = 0.0f;

	static constexpr float kEnterDropMeters = 0.32f;
	static constexpr float kExitDropMeters = 0.22f;
	static constexpr float kMaxDropMeters = 0.85f;

	void Reset()
	{
		baselineValid = false;
		crouching = false;
		crouchDropMeters = 0.0f;
	}

	bool Update(float hmdLocalHeightMeters, bool enabled, bool seatedMode, bool inVehicle)
	{
		if(!enabled || seatedMode || inVehicle || !std::isfinite(hmdLocalHeightMeters)){
			crouching = false;
			crouchDropMeters = 0.0f;
			return false;
		}
		if(!baselineValid){
			standingHeightMeters = hmdLocalHeightMeters;
			baselineValid = true;
			crouching = false;
			crouchDropMeters = 0.0f;
			return false;
		}
		// Gently track upward standing height changes so slouching -> standing
		// calibrates naturally without requiring manual recenter.
		if(hmdLocalHeightMeters > standingHeightMeters)
			standingHeightMeters = hmdLocalHeightMeters;

		const float drop = standingHeightMeters - hmdLocalHeightMeters;
		crouchDropMeters = drop > 0.0f ? (drop > kMaxDropMeters ? kMaxDropMeters : drop) : 0.0f;
		if(!crouching){
			if(drop >= kEnterDropMeters)
				crouching = true;
		}else{
			if(drop <= kExitDropMeters)
				crouching = false;
		}
		return crouching;
	}
};

// Wraps an angle in radians to [-pi, +pi].
inline float WrapAnglePi(float angle)
{
	if(!std::isfinite(angle))
		return 0.0f;
	constexpr float kPi = 3.14159265358979323846f;
	constexpr float kTwoPi = 6.28318530717958647692f;
	float wrapped = std::fmod(angle + kPi, kTwoPi);
	if(wrapped < 0.0f)
		wrapped += kTwoPi;
	return wrapped - kPi;
}

// Converts a vehicle-local unit aim direction (+X right, +Y forward, +Z up)
// into turret yaw (+right clockwise from forward, matching FireTruck/Tank
// conventions via sign) and elevation pitch (+up) in radians.
inline bool ComputeTurretAimAngles(float localRight, float localForward, float localUp,
                                   float &outYawRightRad, float &outPitchRad)
{
	if(!std::isfinite(localRight) || !std::isfinite(localForward) || !std::isfinite(localUp))
		return false;
	const float len = std::sqrt(localRight * localRight +
	                            localForward * localForward +
	                            localUp * localUp);
	if(len < 1e-4f)
		return false;
	const float invLen = 1.0f / len;
	const float x = localRight * invLen;
	const float y = localForward * invLen;
	const float z = std::max(-1.0f, std::min(1.0f, localUp * invLen));
	outYawRightRad = std::atan2(x, y);
	outPitchRad = std::asin(z);
	return true;
}

// Smoothly slews an angle (radians) along the shortest arc toward targetRad
// by at most maxStepRad per step.
inline float SlewAngleShortest(float currentRad, float targetRad, float maxStepRad)
{
	if(!std::isfinite(currentRad) || !std::isfinite(targetRad))
		return 0.0f;
	const float step = (std::isfinite(maxStepRad) && maxStepRad > 0.0f) ? maxStepRad : 0.0f;
	const float delta = WrapAnglePi(targetRad - currentRad);
	if(std::fabs(delta) <= step)
		return targetRad;
	return currentRad + (delta > 0.0f ? step : -step);
}

} // namespace VrDrivingPhysics

#endif
