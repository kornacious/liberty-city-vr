#pragma once

#include "common.h"

#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "ModelIndices.h"
#include "Vehicle.h"

namespace OculusVR {

enum {
	VR_DRIVING_HAND_COUNT = 2,
	VEHICLE_CALIBRATION_VALUE_SCALE = 2,
	VR_BIKE_MODEL_COUNT = 1,
	VR_CAR_MODEL_COUNT = MI_LAST_VEHICLE-MI_FIRST_VEHICLE+1,
	VR_CAR_WHEEL_DEFAULT_RADIUS_CM = 18,
	VR_CAR_WHEEL_MIN_RADIUS_CM = 8,
	VR_CAR_WHEEL_MAX_RADIUS_CM = 40,
	VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG = 180
};

enum eVrVehicleCategory
{
	VR_VEHICLE_CATEGORY_CAR = 0,
	VR_VEHICLE_CATEGORY_BIKE,
	VR_VEHICLE_CATEGORY_BOAT,
	VR_VEHICLE_CATEGORY_HELI,
	VR_VEHICLE_CATEGORY_COUNT,
	VR_VEHICLE_CATEGORY_INVALID = -1
};

enum eDefaultVehicleViewType
{
	VR_DEFAULT_VIEW_CAR = 0,
	VR_DEFAULT_VIEW_BIKE,
	// A helm seat is its own thing: neither a car cabin nor a saddle.
	VR_DEFAULT_VIEW_BOAT,
	VR_DEFAULT_VIEW_COUNT
};

struct HandleCalibration
{
	int offsetX, offsetY, offsetZ;
	int rotationX, rotationY, rotationZ;
	bool valid;

	HandleCalibration() :
		offsetX(0), offsetY(0), offsetZ(0),
		rotationX(0), rotationY(0), rotationZ(0), valid(false)
	{}
};

struct VehicleViewCalibration
{
	int seatDistanceCm;
	int seatHeightCm;
	// DEFAULT driving keeps its own per-model height. The physical seat
	// above belongs to the immersive layers, where the eye sits behind a
	// wheel the player is holding; the two are not the same measurement.
	int defaultSeatHeightCm;
	int defaultSeatDistanceCm;
	int wheelCenterXCm, wheelCenterYCm, wheelCenterZCm;
	int carWheelRadiusCm;
	int wheelRadiusCm;
	int carWheelPitchHalfDeg, carWheelYawHalfDeg, carWheelRollHalfDeg;
	int carWheelVisibilityOverride;
	bool valid;

	VehicleViewCalibration() : seatDistanceCm(0), seatHeightCm(0),
		defaultSeatHeightCm(0), defaultSeatDistanceCm(0),
		wheelCenterXCm(0), wheelCenterYCm(0), wheelCenterZCm(0),
		carWheelRadiusCm(0), wheelRadiusCm(0),
		carWheelPitchHalfDeg(0), carWheelYawHalfDeg(0),
		carWheelRollHalfDeg(0), carWheelVisibilityOverride(-1),
		valid(false) {}
};

struct VehicleCategoryCalibration
{
	int seatDistanceCm;
	int seatHeightCm;
	int wheelCenterXCm, wheelCenterYCm, wheelCenterZCm;
	int carWheelRadiusCm;
	int wheelRadiusCm;
	int carWheelPitchHalfDeg, carWheelYawHalfDeg, carWheelRollHalfDeg;
	bool valid;
	VehicleCategoryCalibration() : seatDistanceCm(0), seatHeightCm(15),
		wheelCenterXCm(0), wheelCenterYCm(0), wheelCenterZCm(0),
		carWheelRadiusCm(VR_CAR_WHEEL_DEFAULT_RADIUS_CM), wheelRadiusCm(0),
		carWheelPitchHalfDeg(0), carWheelYawHalfDeg(0),
		carWheelRollHalfDeg(0), valid(false) {}
};

struct DefaultVehicleViewOffset
{
	int seatDistanceCm;
	int seatHeightCm;
	DefaultVehicleViewOffset() : seatDistanceCm(0), seatHeightCm(15) {}
};

struct BikeLeanCalibration
{
	int wheelieHeightCm;
	int standHeightCm;
	bool valid;

	BikeLeanCalibration() :
		wheelieHeightCm(20), standHeightCm(20), valid(false)
	{}
};

extern DefaultVehicleViewOffset gDefaultVehicleViewOffset[VR_DEFAULT_VIEW_COUNT];

// Helpers provided by QuestDrivingVR.cpp
void LoadDrivingSettings();
int GetBikeModelIndex(int model);
int GetCarModelIndex(int model);

// Calibration & placement helpers provided by QuestDrivingCalibration.cpp
HandleCalibration *GetBikeCalibration(int model, int hand);
HandleCalibration *GetCarCalibration(int model, int hand);
BikeLeanCalibration *GetBikeLeanCalibration(int model);
int GetVehicleCategory(CVehicle *vehicle);
VehicleCategoryCalibration *GetCategoryCalibration(CVehicle *vehicle);
void ReloadVehicleCalibration();
void SaveCategoryCalibrationValue(int category, const char *suffix, int value);
VehicleViewCalibration *GetViewCalibration(int model);
void SaveViewCalibrationValue(int model, const char *name, int value);
void SaveCalibrationValue(const char *prefix, int model, int hand,
                          const char *name, int value);
void SaveBikeLeanValue(int model, const char *name, int value);

} // namespace OculusVR

#endif
