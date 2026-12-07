#pragma once

#include "common.h"

#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "Matrix.h"
#include "WeaponType.h"

namespace OculusVR {

enum {
	VR_HAND_COUNT = 2,
	WEAPON_VALUE_SCALE = 2,
	SUPPORT_GRIP_LEGACY_VERSION = 3,
	SUPPORT_GRIP_MODEL_BOUND_V4 = 4,
	SUPPORT_GRIP_MODEL_BOUND_V5 = 5,
	SUPPORT_GRIP_POSE_VERSION = 6,
	WEAPON_AIM_ALIGNMENT_SCALE = 1000000
};

enum SupportGripType {
	SUPPORT_GRIP_MAGAZINE = 0,
	SUPPORT_GRIP_FROM_BELOW,
	SUPPORT_GRIP_TYPE_COUNT
};

enum { SUPPORT_GRIP_FROM_BELOW_ROLL_HALF_DEG = -292 };

struct WeaponCalibration
{
	int offsetX, offsetY, offsetZ;
	int aimOffsetX, aimOffsetY, aimOffsetZ;
	int aimRotationX, aimRotationY, aimRotationZ;
	int rotationX, rotationY, rotationZ;
	int supportX, supportY, supportZ;
	int supportRotationX, supportRotationY, supportRotationZ;
	int supportGripType, supportPoseVersion;
	bool valid;

	WeaponCalibration() :
		offsetX(0), offsetY(2), offsetZ(-10),
		aimOffsetX(0), aimOffsetY(8), aimOffsetZ(0),
		aimRotationX(0), aimRotationY(0), aimRotationZ(0),
		rotationX(0), rotationY(18), rotationZ(14),
		supportX(0), supportY(60), supportZ(-10),
		supportRotationX(0), supportRotationY(360), supportRotationZ(0),
		supportGripType(SUPPORT_GRIP_MAGAZINE),
		supportPoseVersion(SUPPORT_GRIP_POSE_VERSION), valid(false)
	{}
};

void GetWeaponModelRotation(const WeaponCalibration &calibration, CMatrix *rotation);
void GetDefaultCalibration(int weaponType, int hand, WeaponCalibration *calibration);
WeaponCalibration *GetCalibration(int hand, int weaponType);
int ReadWeaponLaserOverride(int weaponType);
void WriteWeaponLaserOverride(int weaponType, int value);

} // namespace OculusVR

#endif
