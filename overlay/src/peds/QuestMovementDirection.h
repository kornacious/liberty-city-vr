#pragma once

#include <math.h>

namespace QuestMovementDirection {

// Sample before the HMD yaw rotates the virtual gamepad. Animation direction
// belongs to the headset-facing visual body, not the recenter/gameplay frame.
inline float UpdateAngle(float previous, float right, float forward, float deadzone)
{
	if(right*right + forward*forward <= deadzone*deadzone)
		return previous;
	return atan2f(-right, forward);
}

// Extracts OpenXR play-space yaw (+CCW around +Y up, matching getFirstPersonLocalHeadYaw)
// from a controller orientation quaternion (x, y, z, w) where local forward is -Z.
inline float PlaySpaceYawFromQuaternion(const float q[4])
{
	if(!q)
		return 0.0f;
	const float x = q[0], y = q[1], z = q[2], w = q[3];
	// Rotate local -Z forward vector (0, 0, -1) by unit quaternion q:
	// fx = -2*(x*z + w*y), fz = -(1 - 2*(x*x + y*y))
	const float fx = -2.0f * (x * z + w * y);
	const float fz = -(1.0f - 2.0f * (x * x + y * y));
	if(fx * fx + fz * fz < 1e-5f)
		return 0.0f;
	// In OpenXR play space (+X right, +Y up, -Z forward), yaw=0 faces -Z;
	// turning left (-X) gives positive yaw (matching localHeadYaw convention).
	return atan2f(-fx, -fz);
}

}
