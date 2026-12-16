#pragma once
#ifndef LIBERTYVR_VR_WORLD_INTERACTION_H
#define LIBERTYVR_VR_WORLD_INTERACTION_H

#include <algorithm>
#include <cmath>

namespace VrWorldInteraction {

struct Vec3 {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
};

struct DroppedBounceResult {
	Vec3 position;
	Vec3 velocity;
	float angularSpeed = 0.0f;
	bool resting = false;
};

// Resolves a world collision impact for a dropped/thrown VR weapon, applying
// restitution along the surface normal, tangential friction, spin damping, and
// rest settling when vertical speed drops below threshold on a floor-like surface.
inline DroppedBounceResult
ResolveDroppedWeaponImpact(const Vec3 &hitPoint, const Vec3 &hitNormal,
                           const Vec3 &velocity, float angularSpeed,
                           float restitution = 0.36f, float friction = 0.58f)
{
	DroppedBounceResult out{};
	const float nLen = std::sqrt(hitNormal.x * hitNormal.x +
	                             hitNormal.y * hitNormal.y +
	                             hitNormal.z * hitNormal.z);
	Vec3 n = nLen > 1e-4f ? Vec3{ hitNormal.x / nLen, hitNormal.y / nLen, hitNormal.z / nLen }
	                      : Vec3{ 0.0f, 0.0f, 1.0f };
	// Offset slightly out of the surface to avoid re-penetration on next sweep.
	out.position = {
		hitPoint.x + n.x * 0.035f,
		hitPoint.y + n.y * 0.035f,
		hitPoint.z + n.z * 0.035f
	};
	const float vn = velocity.x * n.x + velocity.y * n.y + velocity.z * n.z;
	const float bounceVn = vn < 0.0f ? -vn * std::max(0.0f, std::min(0.95f, restitution)) : 0.0f;
	const float tx = (velocity.x - n.x * vn) * std::max(0.0f, std::min(1.0f, friction));
	const float ty = (velocity.y - n.y * vn) * std::max(0.0f, std::min(1.0f, friction));
	const float tz = (velocity.z - n.z * vn) * std::max(0.0f, std::min(1.0f, friction));
	out.velocity = {
		tx + n.x * bounceVn,
		ty + n.y * bounceVn,
		tz + n.z * bounceVn
	};
	out.angularSpeed = std::max(0.0f, angularSpeed * 0.45f);
	const float speedSq = out.velocity.x * out.velocity.x +
	                      out.velocity.y * out.velocity.y +
	                      out.velocity.z * out.velocity.z;
	if(n.z > 0.55f && speedSq < 0.25f){
		out.velocity = { 0.0f, 0.0f, 0.0f };
		out.angularSpeed = 0.0f;
		out.resting = true;
	}
	return out;
}

inline bool ShouldThrowStunPed(float throwSpeedMps)
{
	return std::isfinite(throwSpeedMps) && throwSpeedMps >= 3.2f;
}

inline float ComputeMeleeSurfaceHapticScale(float swingSpeedMps)
{
	if(!std::isfinite(swingSpeedMps) || swingSpeedMps <= 0.5f)
		return 0.28f;
	return std::max(0.28f, std::min(1.0f, (swingSpeedMps - 1.0f) / 3.8f));
}

inline bool ShouldTriggerHandShove(float pushSpeedMps, float distanceMeters,
                                   float pushTravelMeters = 0.14f)
{
	return std::isfinite(pushSpeedMps) && std::isfinite(distanceMeters) &&
	       std::isfinite(pushTravelMeters) &&
	       pushSpeedMps >= 3.4f && pushTravelMeters >= 0.10f &&
	       distanceMeters <= 0.38f;
}

inline bool ShouldTriggerTwoHandShove(float leftPushSpeedMps, float rightPushSpeedMps,
                                      float leftDistanceMeters, float rightDistanceMeters,
                                      float combinedPushTravelMeters)
{
	return std::isfinite(leftPushSpeedMps) && std::isfinite(rightPushSpeedMps) &&
	       std::isfinite(leftDistanceMeters) && std::isfinite(rightDistanceMeters) &&
	       std::isfinite(combinedPushTravelMeters) &&
	       leftPushSpeedMps >= 1.6f && rightPushSpeedMps >= 1.6f &&
	       (leftPushSpeedMps + rightPushSpeedMps) >= 3.8f &&
	       combinedPushTravelMeters >= 0.12f &&
	       leftDistanceMeters <= 0.52f && rightDistanceMeters <= 0.52f;
}

inline bool ShouldPickupHandGrab(bool gripEdge, float distanceMeters)
{
	return gripEdge && std::isfinite(distanceMeters) && distanceMeters <= 0.45f;
}

} // namespace VrWorldInteraction

#endif
