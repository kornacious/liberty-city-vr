#pragma once
#ifndef LIBERTYVR_VR_TELEPORT_LOCOMOTION_H
#define LIBERTYVR_VR_TELEPORT_LOCOMOTION_H

#include <algorithm>
#include <cmath>

namespace VrTeleportLocomotion {

struct Vec3 {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
};

constexpr int kArcSegments = 18;
constexpr float kLaunchSpeedMps = 7.6f;
constexpr float kGravityMps2 = 9.81f;
constexpr float kMaxTimeSec = 1.45f;
constexpr float kMinWalkableNormalZ = 0.65f;
constexpr float kMaxTeleportDistanceM = 11.5f;

inline Vec3 ComputeArcPoint(const Vec3 &origin, const Vec3 &dir, float t)
{
	const float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
	const float inv = len > 1e-4f ? 1.0f / len : 0.0f;
	const float vx = dir.x * inv * kLaunchSpeedMps;
	const float vy = dir.y * inv * kLaunchSpeedMps;
	const float vz = dir.z * inv * kLaunchSpeedMps;
	return {
		origin.x + vx * t,
		origin.y + vy * t,
		origin.z + vz * t - 0.5f * kGravityMps2 * t * t
	};
}

inline bool IsWalkableSurfaceNormal(float normalZ)
{
	return std::isfinite(normalZ) && normalZ >= kMinWalkableNormalZ;
}

inline bool IsWithinTeleportRange(const Vec3 &playerPos, const Vec3 &targetPos)
{
	const float dx = targetPos.x - playerPos.x;
	const float dy = targetPos.y - playerPos.y;
	const float dz = targetPos.z - playerPos.z;
	if(!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz))
		return false;
	const float horizSq = dx * dx + dy * dy;
	return horizSq >= 0.16f &&
	       horizSq <= kMaxTeleportDistanceM * kMaxTeleportDistanceM &&
	       std::fabs(dz) <= 4.5f;
}

// Runtime hooks (implemented in VrTeleportLocomotion.cpp).
// Returns true while aiming teleport so smooth forward stick movement is suppressed.
bool Update(bool enabled, bool onFootGameplay, float rawMoveX, float rawMoveY);
void Render(void);
void Reset(void);

} // namespace VrTeleportLocomotion

#endif
