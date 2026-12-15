#pragma once
#ifndef LIBERTYVR_VR_LATE_LATCH_H
#define LIBERTYVR_VR_LATE_LATCH_H

#include <algorithm>
#include <cmath>

namespace VrLateLatch {

// Validates that a freshly queried OpenXR pose is close enough to the
// start-of-frame pose to safely late-latch without visual pops or frustum
// culling holes (rejects tracking resets / teleports).
inline bool ValidatePoseDelta(const float origPos[3], const float origQuat[4],
                              const float newPos[3], const float newQuat[4],
                              float maxDistMeters = 0.35f,
                              float maxAngleRad = 0.45f)
{
	if(!origPos || !origQuat || !newPos || !newQuat)
		return false;

	const float dx = newPos[0] - origPos[0];
	const float dy = newPos[1] - origPos[1];
	const float dz = newPos[2] - origPos[2];
	const float dist2 = dx * dx + dy * dy + dz * dz;
	if(!std::isfinite(dist2) || dist2 > maxDistMeters * maxDistMeters)
		return false;

	const float dot = std::fabs(
		origQuat[0] * newQuat[0] +
		origQuat[1] * newQuat[1] +
		origQuat[2] * newQuat[2] +
		origQuat[3] * newQuat[3]);
	if(!std::isfinite(dot))
		return false;
	const float clampedDot = std::clamp(dot, 0.0f, 1.0f);
	const float angle = 2.0f * std::acos(clampedDot);
	return angle <= maxAngleRad;
}

// Validates both stereo eye views together.
inline bool ValidateStereoDelta(const float origPos[2][3], const float origQuat[2][4],
                                const float newPos[2][3], const float newQuat[2][4],
                                float maxDistMeters = 0.35f,
                                float maxAngleRad = 0.45f)
{
	return ValidatePoseDelta(origPos[0], origQuat[0], newPos[0], newQuat[0],
	                         maxDistMeters, maxAngleRad) &&
	       ValidatePoseDelta(origPos[1], origQuat[1], newPos[1], newQuat[1],
	                         maxDistMeters, maxAngleRad);
}

} // namespace VrLateLatch
#endif // LIBERTYVR_VR_LATE_LATCH_H
