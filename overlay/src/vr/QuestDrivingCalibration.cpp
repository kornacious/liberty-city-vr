#include "common.h"

#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "QuestDrivingCalibration.h"
#include "OculusVR.h"
#include "Automobile.h"
#include "Bike.h"
#include "ModelInfo.h"
#include "ModelSets.h"
#include "VehicleModelInfo.h"
#include "VehiclePlacement.h"
#include "World.h"
#include "platform_android.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

extern const char *GetVrVehicleModelName(int modelIndex);

template<typename T, typename U, typename V>
static inline T clamp(T val, U low, V high) {
	return val < (T)low ? (T)low : (val > (T)high ? (T)high : val);
}

namespace OculusVR {

DefaultVehicleViewOffset gDefaultVehicleViewOffset[VR_DEFAULT_VIEW_COUNT];

namespace {

enum { VR_HAND_COUNT = VR_DRIVING_HAND_COUNT };

static const char *const kSettingsPath = ".\\vr_settings.ini";

static int PlacementSet(int model) { return ModelSets::GetVehiclePlacementSet(model); }
static float PlacementValue(int model, const char *key, float fallback) {
	return VehiclePlacement::runtime().value(PlacementSet(model), model, key, fallback);
}

static HandleCalibration
	gBikeCalibration[VR_BIKE_MODEL_COUNT][VR_HAND_COUNT];
static HandleCalibration
	gCarCalibration[VR_CAR_MODEL_COUNT][VR_HAND_COUNT];
static VehicleViewCalibration
	gVehicleViewCalibration[VR_CAR_MODEL_COUNT];
static VehicleViewCalibration gLegacyVehicleViewCalibration[VR_CAR_MODEL_COUNT];
static VehicleCategoryCalibration
	gVehicleCategoryCalibration[VR_VEHICLE_CATEGORY_COUNT];
static BikeLeanCalibration
	gBikeLeanCalibration[VR_BIKE_MODEL_COUNT];

static CBike *
GetActivePlayerBike()
{
	return nil;
}

static CVehicle *
GetActivePlayerCar()
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle)
		return nil;
	if(vehicle->IsBoat())
		return vehicle;
	return vehicle->IsCar() &&
		!vehicle->IsRealHeli() && !vehicle->IsRealPlane() ?
			vehicle : nil;
}

} // namespace
static int
GetDefaultBikeHandleOffsetX(int bikeIndex, int hand)
{
	static const int halfWidthCm[VR_BIKE_MODEL_COUNT] = {
		30
	};
	if(bikeIndex < 0 || bikeIndex >= VR_BIKE_MODEL_COUNT ||
	   hand < 0 || hand >= VR_HAND_COUNT)
		return 0;
	return halfWidthCm[bikeIndex]*
		VEHICLE_CALIBRATION_VALUE_SCALE*
		(hand == 0 ? -1 : 1);
}

struct BuiltInBikeHandleDefaults
{
	int model;
	ModelSets::eModelSet modelSet;
	int hand[VR_HAND_COUNT][6];
};

static const BuiltInBikeHandleDefaults gBuiltInBikeHandleDefaults[1] = {
	{ -1, ModelSets::MODEL_SET_CLASSIC, {} }
};

static bool
GetBuiltInBikeHandleCalibration(int model, int hand,
	HandleCalibration *calibration)
{
	if(!calibration || hand < 0 || hand >= VR_HAND_COUNT)
		return false;
	// Prefer the row measured for the set in use, then the classic baseline.
	const ModelSets::eModelSet active = ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES);
	for(int pass = 0; pass < 2; pass++){
		const ModelSets::eModelSet wanted = pass == 0 ? active :
			ModelSets::MODEL_SET_CLASSIC;
		for(int index = 0;
		    index < (int)ARRAY_SIZE(gBuiltInBikeHandleDefaults); index++){
			const BuiltInBikeHandleDefaults &defaults =
				gBuiltInBikeHandleDefaults[index];
			if(defaults.model != model || defaults.modelSet != wanted)
				continue;
			const int *value = defaults.hand[hand];
			calibration->offsetX = value[0];
			calibration->offsetY = value[1];
			calibration->offsetZ = value[2];
			calibration->rotationX = value[3];
			calibration->rotationY = value[4];
			calibration->rotationZ = value[5];
			calibration->valid = true;
			return true;
		}
		if(active == ModelSets::MODEL_SET_CLASSIC)
			break;
	}
	return false;
}

HandleCalibration *
GetBikeCalibration(int model, int hand)
{
	const int bikeIndex = GetBikeModelIndex(model);
	if(bikeIndex < 0 || hand < 0 || hand >= VR_HAND_COUNT)
		return nil;
	HandleCalibration &calibration = gBikeCalibration[bikeIndex][hand];
	if(calibration.valid)
		return &calibration;
	char section[64];
	sprintf(section, ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN ?
		"BikeHandleModern_%d_%s" : "BikeHandle_%d_%s", model,
		hand == 0 ? "Left" : "Right");
	HandleCalibration defaults;
	if(!GetBuiltInBikeHandleCalibration(model, hand, &defaults))
		defaults.offsetX = GetDefaultBikeHandleOffsetX(bikeIndex, hand);
	calibration.offsetX = clamp((int)(int32)GetPrivateProfileIntA(
		section, "OffsetX",
		defaults.offsetX, kSettingsPath),
		-300, 300);
	calibration.offsetY = clamp((int)(int32)GetPrivateProfileIntA(
		section, "OffsetY", defaults.offsetY, kSettingsPath), -300, 300);
	calibration.offsetZ = clamp((int)(int32)GetPrivateProfileIntA(
		section, "OffsetZ", defaults.offsetZ, kSettingsPath), -300, 300);
	calibration.rotationX = clamp((int)(int32)GetPrivateProfileIntA(
		section, "RotationX", defaults.rotationX, kSettingsPath),
		-720, 720);
	calibration.rotationY = clamp((int)(int32)GetPrivateProfileIntA(
		section, "RotationY", defaults.rotationY, kSettingsPath),
		-720, 720);
	calibration.rotationZ = clamp((int)(int32)GetPrivateProfileIntA(
		section, "RotationZ", defaults.rotationZ, kSettingsPath),
		-720, 720);
	calibration.valid = true;
	return &calibration;
}

HandleCalibration *
GetCarCalibration(int model, int hand)
{
	const int carIndex = GetCarModelIndex(model);
	if(carIndex < 0 || hand < 0 || hand >= VR_HAND_COUNT)
		return nil;
	HandleCalibration &calibration = gCarCalibration[carIndex][hand];
	if(calibration.valid)
		return &calibration;
	char section[64];
	sprintf(section, ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN ?
		"CarWheelV2Modern_%d_%s" : "CarWheelV2_%d_%s", model,
		hand == 0 ? "Left" : "Right");
	const int defaultX = 18*VEHICLE_CALIBRATION_VALUE_SCALE*
		(hand == 0 ? -1 : 1);
	calibration.offsetX = clamp((int)(int32)GetPrivateProfileIntA(
		section, "OffsetX", defaultX, kSettingsPath), -300, 300);
	calibration.offsetY = clamp((int)(int32)GetPrivateProfileIntA(
		section, "OffsetY", 0, kSettingsPath), -300, 300);
	calibration.offsetZ = clamp((int)(int32)GetPrivateProfileIntA(
		section, "OffsetZ", 0, kSettingsPath), -300, 300);
	calibration.rotationX = clamp((int)(int32)GetPrivateProfileIntA(
		section, "RotationX", 0, kSettingsPath), -720, 720);
	calibration.rotationY = clamp((int)(int32)GetPrivateProfileIntA(
		section, "RotationY", 0, kSettingsPath), -720, 720);
	calibration.rotationZ = clamp((int)(int32)GetPrivateProfileIntA(
		section, "RotationZ", 0, kSettingsPath), -720, 720);
	calibration.valid = true;
	return &calibration;
}

BikeLeanCalibration *
GetBikeLeanCalibration(int model)
{
	const int bikeIndex = GetBikeModelIndex(model);
	if(bikeIndex < 0)
		return nil;
	BikeLeanCalibration &calibration = gBikeLeanCalibration[bikeIndex];
	if(calibration.valid)
		return &calibration;
	char section[64];
	sprintf(section, ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN ?
		"BikeControlModern_%d" : "BikeControl_%d", model);
	calibration.wheelieHeightCm = clamp((int)(int32)
		GetPrivateProfileIntA(section, "WheelieHeightCm", 20,
			kSettingsPath), 5, 100);
	calibration.standHeightCm = clamp((int)(int32)
		GetPrivateProfileIntA(section, "StandHeightCm", 20,
			kSettingsPath), 5, 100);
	calibration.valid = true;
	return &calibration;
}

int
GetVehicleCategory(CVehicle *vehicle)
{
	if(!vehicle) return VR_VEHICLE_CATEGORY_INVALID;
	if(vehicle->IsBike()) return VR_VEHICLE_CATEGORY_BIKE;
	if(vehicle->IsBoat()) return VR_VEHICLE_CATEGORY_BOAT;
	if(vehicle->IsHeli() || vehicle->IsRealHeli())
		return VR_VEHICLE_CATEGORY_HELI;
	if(vehicle->IsCar() && !vehicle->IsRealPlane())
		return VR_VEHICLE_CATEGORY_CAR;
	return VR_VEHICLE_CATEGORY_INVALID;
}

VehicleCategoryCalibration *
GetCategoryCalibration(CVehicle *vehicle)
{
	const int category = GetVehicleCategory(vehicle);
	return category >= 0 && category < VR_VEHICLE_CATEGORY_COUNT ?
		&gVehicleCategoryCalibration[category] : nil;
}

// Shipped defaults live in the portable placement module, shared with the editor.
static void
GetDefaultCategoryCalibration(ModelSets::eModelSet modelSet, int category,
    VehicleCategoryCalibration *calibration)
{
    if(!calibration) return;
    *calibration=VehicleCategoryCalibration();
    if(category==VR_VEHICLE_CATEGORY_BIKE){
        calibration->seatHeightCm=modelSet==ModelSets::MODEL_SET_XBOX?15:0;
        return;
    }
    const VehiclePlacement::Values v=VehiclePlacement::legacyDefaults((int)modelSet,-1,
        category==VR_VEHICLE_CATEGORY_BOAT || category==VR_VEHICLE_CATEGORY_HELI);
    calibration->seatDistanceCm=(int)v.at("SeatDistance");
    calibration->seatHeightCm=(int)v.at("SeatHeight");
    calibration->wheelCenterXCm=(int)v.at("WheelX");
    calibration->wheelCenterYCm=(int)v.at("WheelY");
    calibration->wheelCenterZCm=(int)v.at("WheelZ");
    calibration->carWheelRadiusCm=(int)v.at("WheelRadius");
    calibration->carWheelPitchHalfDeg=(int)(v.at("WheelPitch")*2);
    calibration->carWheelYawHalfDeg=(int)(v.at("WheelYaw")*2);
    calibration->carWheelRollHalfDeg=(int)(v.at("WheelRoll")*2);
}

static bool
ReadProfileInt(const char *section, const char *name, int *value)
{
	char text[32] = {};
	if(!value || GetPrivateProfileStringA(section, name, "", text,
	   sizeof(text), kSettingsPath) == 0 || text[0] == '\0')
		return false;
	*value = atoi(text);
	return true;
}

static const char *const gCategoryPrefixes[VR_VEHICLE_CATEGORY_COUNT] = {
	"Car", "Bike", "Boat", "Heli"
};

static int
ReadCategoryValue(int category, const char *suffix, int fallback,
	int minimum, int maximum)
{
	char key[64];
	int value;
	if(ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_VEHICLES) ==
	   ModelSets::MODEL_SET_MODERN){
		sprintf(key, "%s%s", gCategoryPrefixes[category], suffix);
		if(ReadProfileInt("VR", key, &value)) fallback = value;
		sprintf(key, "Modern%s%s", gCategoryPrefixes[category], suffix);
		if(ReadProfileInt("VR", key, &value)) fallback = value;
	}else{
		sprintf(key, "%s%s", gCategoryPrefixes[category], suffix);
		if(ReadProfileInt("VR", key, &value)) fallback = value;
	}
	return clamp(fallback, minimum, maximum);
}

void
ReloadVehicleCalibration()
{
	int legacyHeight = 15;
	const bool hasLegacyHeight =
		ReadProfileInt("VR", "DrivingYOffsetCm", &legacyHeight);
	legacyHeight = clamp(legacyHeight, -100, 150);
	static const char *heightKeys[VR_DEFAULT_VIEW_COUNT] = {
		"DefaultCarSeatHeightCm", "DefaultBikeSeatHeightCm",
		"DefaultBoatSeatHeightCm"
	};
	static const char *distanceKeys[VR_DEFAULT_VIEW_COUNT] = {
		"DefaultCarSeatDistanceCm", "DefaultBikeSeatDistanceCm",
		"DefaultBoatSeatDistanceCm"
	};
	for(int type = 0; type < VR_DEFAULT_VIEW_COUNT; type++){
		gDefaultVehicleViewOffset[type].seatHeightCm = clamp(
			(int)(int32)GetPrivateProfileIntA("VR", heightKeys[type],
				type == VR_DEFAULT_VIEW_CAR && ModelSets::GetCalibrationSetForCategory(
					ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_XBOX ?
					0 : legacyHeight, kSettingsPath), -100, 150);
		gDefaultVehicleViewOffset[type].seatDistanceCm = clamp(
			(int)(int32)GetPrivateProfileIntA("VR", distanceKeys[type],
				0, kSettingsPath), -100, 100);
	}
	const ModelSets::eModelSet modelSet = ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES);
	for(int category = 0; category < VR_VEHICLE_CATEGORY_COUNT; category++){
		VehicleCategoryCalibration defaults;
		GetDefaultCategoryCalibration(modelSet, category, &defaults);
		VehicleCategoryCalibration &calibration =
			gVehicleCategoryCalibration[category];
		calibration.seatDistanceCm = ReadCategoryValue(category,
			"SeatDistanceCm", defaults.seatDistanceCm, -100, 100);
		// Only a genuine old settings file overrides the table.
		calibration.seatHeightCm = ReadCategoryValue(category,
			"SeatHeightCm",
			hasLegacyHeight ? legacyHeight : defaults.seatHeightCm,
			-100, 150);
		calibration.wheelCenterXCm = ReadCategoryValue(category,
			"WheelCenterXCm", defaults.wheelCenterXCm, -100, 100);
		calibration.wheelCenterYCm = ReadCategoryValue(category,
			"WheelCenterYCm", defaults.wheelCenterYCm, -100, 100);
		calibration.wheelCenterZCm = ReadCategoryValue(category,
			"WheelCenterZCm", defaults.wheelCenterZCm, -100, 100);
		calibration.carWheelRadiusCm = ReadCategoryValue(category,
			"WheelRadiusV2Cm", defaults.carWheelRadiusCm,
			VR_CAR_WHEEL_MIN_RADIUS_CM, VR_CAR_WHEEL_MAX_RADIUS_CM);
		calibration.wheelRadiusCm = ReadCategoryValue(category,
			"WheelRadiusCm", defaults.wheelRadiusCm, -20, 40);
		calibration.carWheelPitchHalfDeg = ReadCategoryValue(category,
			"WheelPitchHalfDeg", defaults.carWheelPitchHalfDeg,
			-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
			 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
		calibration.carWheelYawHalfDeg = ReadCategoryValue(category,
			"WheelYawHalfDeg", defaults.carWheelYawHalfDeg,
			-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
			 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
		calibration.carWheelRollHalfDeg = ReadCategoryValue(category,
			"WheelRollHalfDeg", defaults.carWheelRollHalfDeg,
			-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
			 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
		calibration.valid = true;
	}
}

void
SaveCategoryCalibrationValue(int category, const char *suffix, int value)
{
	if(category < 0 || category >= VR_VEHICLE_CATEGORY_COUNT || !suffix)
		return;
	char key[64], text[32];
	sprintf(key, "%s%s%s",
		ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_VEHICLES) ==
			ModelSets::MODEL_SET_MODERN ? "Modern" : "",
		gCategoryPrefixes[category], suffix);
	sprintf(text, "%d", value);
	WritePrivateProfileStringA("VR", key, text, kSettingsPath);
}

static VehicleViewCalibration
GetDefaultViewCalibration(int model)
{
    VehicleViewCalibration out;
    const int set=PlacementSet(model);
    CVehicleModelInfo *info=(CVehicleModelInfo*)CModelInfo::GetModelInfo(model);
    const bool boat=info && info->m_vehicleType==VEHICLE_TYPE_BOAT;
    const VehiclePlacement::Values base=VehiclePlacement::legacyDefaults(set,-1,boat);
    const VehiclePlacement::Values v=VehiclePlacement::legacyDefaults(set,model,boat);
    out.seatDistanceCm=(int)(v.at("SeatDistance")-base.at("SeatDistance"));
    out.seatHeightCm=(int)(v.at("SeatHeight")-base.at("SeatHeight"));
    out.wheelCenterXCm=(int)(v.at("WheelX")-base.at("WheelX"));
    out.wheelCenterYCm=(int)(v.at("WheelY")-base.at("WheelY"));
    out.wheelCenterZCm=(int)(v.at("WheelZ")-base.at("WheelZ"));
    out.carWheelRadiusCm=v.at("WheelRadius")==base.at("WheelRadius")?0:(int)v.at("WheelRadius");
    out.carWheelPitchHalfDeg=(int)((v.at("WheelPitch")-base.at("WheelPitch"))*2);
    out.carWheelYawHalfDeg=(int)((v.at("WheelYaw")-base.at("WheelYaw"))*2);
    out.carWheelRollHalfDeg=(int)((v.at("WheelRoll")-base.at("WheelRoll"))*2);
    out.carWheelVisibilityOverride=v.at("WheelVisible")==0?0:-1;
    return out;
}

static int
ReadViewValue(int model, const char *name, int fallback)
{
	char classic[64], active[64];
	sprintf(classic, "VehicleView_%d", model);
	sprintf(active, ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN ?
		"VehicleViewModern_%d" : "VehicleView_%d", model);
	int value;
	if(strcmp(active, classic) != 0 && ReadProfileInt(classic, name, &value))
		fallback = value;
	if(ReadProfileInt(active, name, &value)) fallback = value;
	return fallback;
}

static void
RefreshViewPlacement(int model,VehicleViewCalibration &calibration)
{
	VehicleCategoryCalibration *category=GetCategoryCalibration(FindPlayerVehicle());
	VehiclePlacement::Store &store=VehiclePlacement::runtime();
	const int set=PlacementSet(model);
	const std::string section=VehiclePlacement::section(set,model);
	if(set != VehiclePlacement::TriPackSet && !store.personal.entries.count(section) &&
	   !store.templates.entries.count(section) && !store.bundled.entries.count(section))return;
	if(category){
		int *fields[]={&calibration.wheelCenterXCm,&calibration.wheelCenterYCm,&calibration.wheelCenterZCm,
			&calibration.carWheelPitchHalfDeg,&calibration.carWheelYawHalfDeg,&calibration.carWheelRollHalfDeg,
			&calibration.seatHeightCm,&calibration.seatDistanceCm};
		const int base[]={category->wheelCenterXCm,category->wheelCenterYCm,category->wheelCenterZCm,
			category->carWheelPitchHalfDeg,category->carWheelYawHalfDeg,category->carWheelRollHalfDeg,
			category->seatHeightCm,category->seatDistanceCm};
		const char *keys[]={"WheelX","WheelY","WheelZ","WheelPitch","WheelYaw","WheelRoll","SeatHeight","SeatDistance"};
		for(int i=0;i<8;i++){float scale=i>=3&&i<=5?.5f:1.f;
			int source=0;float value=store.value(set,model,keys[i],0,&source);
			if(source)*fields[i]=(int)roundf(value/scale)-base[i];}
		int source=0;float value=store.value(set,model,"WheelRadius",0,&source);
		if(source)calibration.carWheelRadiusCm=(int)roundf(value);
		value=store.value(set,model,"WheelVisible",0,&source);
		if(source)calibration.carWheelVisibilityOverride=value==0?0:-1;
		CVehicle *active=FindPlayerVehicle();const int type=active&&active->IsBoat()?VR_DEFAULT_VIEW_BOAT:VR_DEFAULT_VIEW_CAR;
		calibration.defaultSeatHeightCm=(int)roundf(PlacementValue(model,"DefaultSeatHeight",
			(float)(gDefaultVehicleViewOffset[type].seatHeightCm+calibration.defaultSeatHeightCm)))-gDefaultVehicleViewOffset[type].seatHeightCm;
		calibration.defaultSeatDistanceCm=(int)roundf(PlacementValue(model,"DefaultSeatDistance",
			(float)(gDefaultVehicleViewOffset[type].seatDistanceCm+calibration.defaultSeatDistanceCm)))-gDefaultVehicleViewOffset[type].seatDistanceCm;
	}
}

VehicleViewCalibration *
GetViewCalibration(int model)
{
	if(model < MI_FIRST_VEHICLE || model > MI_LAST_VEHICLE)
		return nil;
	VehicleViewCalibration &calibration =
		gVehicleViewCalibration[model-MI_FIRST_VEHICLE];
	if(calibration.valid){
        calibration=gLegacyVehicleViewCalibration[model-MI_FIRST_VEHICLE];
		RefreshViewPlacement(model,calibration);
		return &calibration;
	}
	const VehicleViewCalibration defaults = GetDefaultViewCalibration(model);
	calibration.seatDistanceCm = clamp(ReadViewValue(model,
		"SeatDistanceCm", defaults.seatDistanceCm), -100, 100);
	calibration.seatHeightCm = clamp(ReadViewValue(model,
		"SeatHeightCm", defaults.seatHeightCm), -100, 100);
	calibration.defaultSeatHeightCm = clamp(ReadViewValue(model,
		"DefaultSeatHeightCm", defaults.defaultSeatHeightCm),
		-100, 100);
	calibration.defaultSeatDistanceCm = clamp(ReadViewValue(model,
		"DefaultSeatDistanceCm", defaults.defaultSeatDistanceCm),
		-100, 100);
	calibration.wheelCenterXCm = clamp(ReadViewValue(model,
		"WheelCenterXCm", defaults.wheelCenterXCm), -100, 100);
	calibration.wheelCenterYCm = clamp(ReadViewValue(model,
		"WheelCenterYCm", defaults.wheelCenterYCm), -100, 100);
	calibration.wheelCenterZCm = clamp(ReadViewValue(model,
		"WheelCenterZCm", defaults.wheelCenterZCm), -100, 100);
	calibration.carWheelRadiusCm = clamp(ReadViewValue(model,
		"WheelRadiusV2Cm", defaults.carWheelRadiusCm), 0,
		VR_CAR_WHEEL_MAX_RADIUS_CM);
	calibration.wheelRadiusCm = clamp(ReadViewValue(model,
		"WheelRadiusCm", defaults.wheelRadiusCm), -20, 40);
	calibration.carWheelPitchHalfDeg = clamp(ReadViewValue(model,
		"WheelPitchHalfDeg", defaults.carWheelPitchHalfDeg),
		-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
		 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
	calibration.carWheelYawHalfDeg = clamp(ReadViewValue(model,
		"WheelYawHalfDeg", defaults.carWheelYawHalfDeg),
		-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
		 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
	calibration.carWheelRollHalfDeg = clamp(ReadViewValue(model,
		"WheelRollHalfDeg", defaults.carWheelRollHalfDeg),
		-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
		 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
	calibration.carWheelVisibilityOverride = ReadViewValue(model,
		"VirtualWheelVisibility", defaults.carWheelVisibilityOverride) == 0 ? 0 : -1;
	calibration.valid = true;
    gLegacyVehicleViewCalibration[model-MI_FIRST_VEHICLE]=calibration;
	RefreshViewPlacement(model,calibration);
	return &calibration;
}

void
SaveViewCalibrationValue(int model, const char *name, int value)
{
	// New edits have an explicit modelset and contain effective (category + model)
	// values. Legacy INI settings remain an untouched compatibility fallback.
	VehicleCategoryCalibration *category = GetCategoryCalibration(FindPlayerVehicle());
	const char *field = nil; float effective = (float)value;
	if(!strcmp(name,"WheelCenterXCm")){field="WheelX";effective+=category?category->wheelCenterXCm:0;}
	if(!strcmp(name,"WheelCenterYCm")){field="WheelY";effective+=category?category->wheelCenterYCm:0;}
	if(!strcmp(name,"WheelCenterZCm")){field="WheelZ";effective+=category?category->wheelCenterZCm:0;}
	if(!strcmp(name,"WheelRadiusV2Cm")){field="WheelRadius";if(!value)effective=category?category->carWheelRadiusCm:18;}
	if(!strcmp(name,"WheelPitchHalfDeg")){field="WheelPitch";effective=(value+(category?category->carWheelPitchHalfDeg:0))*.5f;}
	if(!strcmp(name,"WheelYawHalfDeg")){field="WheelYaw";effective=(value+(category?category->carWheelYawHalfDeg:0))*.5f;}
	if(!strcmp(name,"WheelRollHalfDeg")){field="WheelRoll";effective=(value+(category?category->carWheelRollHalfDeg:0))*.5f;}
	if(!strcmp(name,"SeatHeightCm")){field="SeatHeight";effective+=category?category->seatHeightCm:0;}
	if(!strcmp(name,"SeatDistanceCm")){field="SeatDistance";effective+=category?category->seatDistanceCm:0;}
	CVehicle *activeVehicle=FindPlayerVehicle();
	const int defaultType=activeVehicle && activeVehicle->IsBoat()?VR_DEFAULT_VIEW_BOAT:VR_DEFAULT_VIEW_CAR;
	if(!strcmp(name,"DefaultSeatHeightCm")){field="DefaultSeatHeight";effective+=gDefaultVehicleViewOffset[defaultType].seatHeightCm;}
	if(!strcmp(name,"DefaultSeatDistanceCm")){field="DefaultSeatDistance";effective+=gDefaultVehicleViewOffset[defaultType].seatDistanceCm;}
	if(!strcmp(name,"VirtualWheelVisibility")){field="WheelVisible";effective=value==0?0.f:1.f;}
	if(field){
		float lo,hi;
		if(VehiclePlacement::limits(field,lo,hi))effective=std::max(lo,std::min(hi,effective));
		if(!VehiclePlacement::savePersonal(PlacementSet(model),model,field,effective))
			LOGE("Vehicle placement: personal pack could not be saved; prior file preserved");
		return;
	}
	char section[64], text[32];
	sprintf(section, ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN ?
		"VehicleViewModern_%d" : "VehicleView_%d", model);
	sprintf(text, "%d", value);
	WritePrivateProfileStringA(section, name, text, kSettingsPath);
}

void
SaveCalibrationValue(const char *prefix, int model, int hand,
	const char *name, int value)
{
	if(!prefix || !name || hand < 0 || hand >= VR_HAND_COUNT)
		return;
	char section[64], text[32];
	sprintf(section, ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN ?
		"%sModern_%d_%s" : "%s_%d_%s", prefix, model,
		hand == 0 ? "Left" : "Right");
	sprintf(text, "%d", value);
	WritePrivateProfileStringA(section, name, text, kSettingsPath);
}

void
SaveBikeLeanValue(int model, const char *name, int value)
{
	char section[64], text[32];
	sprintf(section, ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN ?
		"BikeControlModern_%d" : "BikeControl_%d", model);
	sprintf(text, "%d", value);
	WritePrivateProfileStringA(section, name, text, kSettingsPath);
}


const char *
GetQuestActiveVehicleName()
{
	CVehicle *vehicle = FindPlayerVehicle();
	return vehicle ?
		GetVrVehicleModelName(vehicle->GetModelIndex()) :
		"NO VEHICLE";
}

bool IsQuestVehicleCalibrationAvailable()
{
	return IsImmersiveBikeDrivingActive() || IsImmersiveCarDrivingActive();
}

bool IsQuestVehicleCalibrationBike()
{
	return IsImmersiveBikeDrivingActive();
}

int
GetQuestVehicleCalibrationItemCount()
{
	// Editable rows only. The menu owns its trailing Back row.
	return IsImmersiveCarDrivingActive() ? 14 : 17;
}

int
GetQuestVehicleCalibrationItemForRow(int row)
{
	static const int bikeItems[] = {
		QUEST_VEHICLE_CAL_HAND,
		QUEST_VEHICLE_CAL_OFFSET_X, QUEST_VEHICLE_CAL_OFFSET_Y,
		QUEST_VEHICLE_CAL_OFFSET_Z, QUEST_VEHICLE_CAL_ROT_X,
		QUEST_VEHICLE_CAL_ROT_Y, QUEST_VEHICLE_CAL_ROT_Z,
		QUEST_VEHICLE_CAL_GLOBAL_CENTER_X,
		QUEST_VEHICLE_CAL_GLOBAL_CENTER_Y,
		QUEST_VEHICLE_CAL_GLOBAL_CENTER_Z,
		QUEST_VEHICLE_CAL_GLOBAL_RADIUS,
		QUEST_VEHICLE_CAL_MODEL_CENTER_X,
		QUEST_VEHICLE_CAL_MODEL_CENTER_Y,
		QUEST_VEHICLE_CAL_MODEL_CENTER_Z,
		QUEST_VEHICLE_CAL_MODEL_RADIUS,
		QUEST_VEHICLE_CAL_WHEELIE_HEIGHT,
		QUEST_VEHICLE_CAL_STAND_HEIGHT
	};
	static const int carItems[] = {
		QUEST_VEHICLE_CAL_GLOBAL_CENTER_X,
		QUEST_VEHICLE_CAL_GLOBAL_CENTER_Y,
		QUEST_VEHICLE_CAL_GLOBAL_CENTER_Z,
		QUEST_VEHICLE_CAL_GLOBAL_RADIUS,
		QUEST_VEHICLE_CAL_GLOBAL_PITCH,
		QUEST_VEHICLE_CAL_GLOBAL_YAW,
		QUEST_VEHICLE_CAL_GLOBAL_ROLL,
		QUEST_VEHICLE_CAL_MODEL_CENTER_X,
		QUEST_VEHICLE_CAL_MODEL_CENTER_Y,
		QUEST_VEHICLE_CAL_MODEL_CENTER_Z,
		QUEST_VEHICLE_CAL_MODEL_RADIUS,
		QUEST_VEHICLE_CAL_MODEL_PITCH,
		QUEST_VEHICLE_CAL_MODEL_YAW,
		QUEST_VEHICLE_CAL_MODEL_ROLL
	};
	if(IsImmersiveCarDrivingActive())
		return row >= 0 && row < (int)ARRAY_SIZE(carItems) ?
			carItems[row] : -1;
	return row >= 0 && row < (int)ARRAY_SIZE(bikeItems) ?
		bikeItems[row] : -1;
}

const char *
GetQuestVehicleCalibrationItemName(int item)
{
	static const char *const names[QUEST_VEHICLE_CAL_ITEM_COUNT] = {
		"EDIT HANDLE", "LOCAL X OFFSET", "LOCAL Y OFFSET",
		"LOCAL Z OFFSET", "LOCAL ROT X", "LOCAL ROT Y", "LOCAL ROT Z",
		"GLOBAL CENTER X", "GLOBAL CENTER Y", "GLOBAL CENTER Z",
		"GLOBAL RADIUS", "MODEL CENTER X", "MODEL CENTER Y",
		"MODEL CENTER Z", "MODEL RADIUS", "GLOBAL WHEEL PITCH",
		"GLOBAL WHEEL YAW", "GLOBAL WHEEL ROLL", "MODEL WHEEL PITCH",
		"MODEL WHEEL YAW", "MODEL WHEEL ROLL", "WHEELIE HAND HEIGHT",
		"STAND HAND DROP"
	};
	return item >= 0 && item < QUEST_VEHICLE_CAL_ITEM_COUNT ?
		names[item] : "VALUE";
}

bool IsQuestVehicleCalibrationRotation(int item)
{
	return (item >= QUEST_VEHICLE_CAL_ROT_X &&
		item <= QUEST_VEHICLE_CAL_ROT_Z) ||
		(item >= QUEST_VEHICLE_CAL_GLOBAL_PITCH &&
		 item <= QUEST_VEHICLE_CAL_MODEL_ROLL);
}

bool IsQuestVehicleCalibrationWholeCentimeters(int item)
{
	return (item >= QUEST_VEHICLE_CAL_GLOBAL_CENTER_X &&
		item <= QUEST_VEHICLE_CAL_MODEL_RADIUS) ||
		item == QUEST_VEHICLE_CAL_WHEELIE_HEIGHT ||
		item == QUEST_VEHICLE_CAL_STAND_HEIGHT;
}

int
GetQuestVehicleCalibrationValue(int hand, int item)
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle || hand < 0 || hand >= VR_HAND_COUNT)
		return 0;
	const bool bike = vehicle->IsBike();
	HandleCalibration *calibration = bike ?
		GetBikeCalibration(vehicle->GetModelIndex(), hand) :
		nil;
	BikeLeanCalibration *lean = bike ?
		GetBikeLeanCalibration(vehicle->GetModelIndex()) : nil;
	VehicleCategoryCalibration *category = GetCategoryCalibration(vehicle);
	VehicleViewCalibration *view = GetViewCalibration(vehicle->GetModelIndex());
	if(item == QUEST_VEHICLE_CAL_HAND)
		return hand;
	switch(item){
	case QUEST_VEHICLE_CAL_OFFSET_X: return calibration ? calibration->offsetX : 0;
	case QUEST_VEHICLE_CAL_OFFSET_Y: return calibration ? calibration->offsetY : 0;
	case QUEST_VEHICLE_CAL_OFFSET_Z: return calibration ? calibration->offsetZ : 0;
	case QUEST_VEHICLE_CAL_ROT_X: return calibration ? calibration->rotationX : 0;
	case QUEST_VEHICLE_CAL_ROT_Y: return calibration ? calibration->rotationY : 0;
	case QUEST_VEHICLE_CAL_ROT_Z: return calibration ? calibration->rotationZ : 0;
	case QUEST_VEHICLE_CAL_GLOBAL_CENTER_X: return category ? category->wheelCenterXCm : 0;
	case QUEST_VEHICLE_CAL_GLOBAL_CENTER_Y: return category ? category->wheelCenterYCm : 0;
	case QUEST_VEHICLE_CAL_GLOBAL_CENTER_Z: return category ? category->wheelCenterZCm : 0;
	case QUEST_VEHICLE_CAL_GLOBAL_RADIUS: return category ?
		(bike ? category->wheelRadiusCm : category->carWheelRadiusCm) : 0;
	case QUEST_VEHICLE_CAL_MODEL_CENTER_X: return view ? view->wheelCenterXCm : 0;
	case QUEST_VEHICLE_CAL_MODEL_CENTER_Y: return view ? view->wheelCenterYCm : 0;
	case QUEST_VEHICLE_CAL_MODEL_CENTER_Z: return view ? view->wheelCenterZCm : 0;
	case QUEST_VEHICLE_CAL_MODEL_RADIUS: return view ?
		(bike ? view->wheelRadiusCm : view->carWheelRadiusCm) : 0;
	case QUEST_VEHICLE_CAL_GLOBAL_PITCH: return category ? category->carWheelPitchHalfDeg : 0;
	case QUEST_VEHICLE_CAL_GLOBAL_YAW: return category ? category->carWheelYawHalfDeg : 0;
	case QUEST_VEHICLE_CAL_GLOBAL_ROLL: return category ? category->carWheelRollHalfDeg : 0;
	case QUEST_VEHICLE_CAL_MODEL_PITCH: return view ? view->carWheelPitchHalfDeg : 0;
	case QUEST_VEHICLE_CAL_MODEL_YAW: return view ? view->carWheelYawHalfDeg : 0;
	case QUEST_VEHICLE_CAL_MODEL_ROLL: return view ? view->carWheelRollHalfDeg : 0;
	case QUEST_VEHICLE_CAL_WHEELIE_HEIGHT:
		return lean ? lean->wheelieHeightCm : 0;
	case QUEST_VEHICLE_CAL_STAND_HEIGHT:
		return lean ? lean->standHeightCm : 0;
	default:
		return 0;
	}
}

void
AdjustQuestVehicleCalibrationValue(int hand, int item, int direction)
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle || hand < 0 || hand >= VR_HAND_COUNT ||
	   direction == 0)
		return;
	const bool bike = vehicle->IsBike();
	const int model = vehicle->GetModelIndex();
	HandleCalibration *calibration = bike ?
		GetBikeCalibration(model, hand) :
		nil;
	BikeLeanCalibration *lean = bike ?
		GetBikeLeanCalibration(model) : nil;
	VehicleCategoryCalibration *category = GetCategoryCalibration(vehicle);
	VehicleViewCalibration *view = GetViewCalibration(model);
	const int categoryIndex = GetVehicleCategory(vehicle);
	const int step = direction;
	const char *key = nil;
	int *value = nil;
	int minimum = -300;
	int maximum = 300;
	switch(item){
	case QUEST_VEHICLE_CAL_OFFSET_X:
		if(calibration){ key = "OffsetX"; value = &calibration->offsetX; } break;
	case QUEST_VEHICLE_CAL_OFFSET_Y:
		if(calibration){ key = "OffsetY"; value = &calibration->offsetY; } break;
	case QUEST_VEHICLE_CAL_OFFSET_Z:
		if(calibration){ key = "OffsetZ"; value = &calibration->offsetZ; } break;
	case QUEST_VEHICLE_CAL_ROT_X:
		if(calibration){ key = "RotationX"; value = &calibration->rotationX; }
		minimum = -720; maximum = 720; break;
	case QUEST_VEHICLE_CAL_ROT_Y:
		if(calibration){ key = "RotationY"; value = &calibration->rotationY; }
		minimum = -720; maximum = 720; break;
	case QUEST_VEHICLE_CAL_ROT_Z:
		if(calibration){ key = "RotationZ"; value = &calibration->rotationZ; }
		minimum = -720; maximum = 720; break;
	case QUEST_VEHICLE_CAL_GLOBAL_CENTER_X:
		key="WheelCenterXCm"; value=category ? &category->wheelCenterXCm:nil; minimum=-100; maximum=100; break;
	case QUEST_VEHICLE_CAL_GLOBAL_CENTER_Y:
		key="WheelCenterYCm"; value=category ? &category->wheelCenterYCm:nil; minimum=-100; maximum=100; break;
	case QUEST_VEHICLE_CAL_GLOBAL_CENTER_Z:
		key="WheelCenterZCm"; value=category ? &category->wheelCenterZCm:nil; minimum=-100; maximum=100; break;
	case QUEST_VEHICLE_CAL_GLOBAL_RADIUS:
		key=bike?"WheelRadiusCm":"WheelRadiusV2Cm";
		value=category ? (bike?&category->wheelRadiusCm:&category->carWheelRadiusCm):nil;
		minimum=bike?-20:VR_CAR_WHEEL_MIN_RADIUS_CM; maximum=40; break;
	case QUEST_VEHICLE_CAL_MODEL_CENTER_X:
		key="WheelCenterXCm"; value=view?&view->wheelCenterXCm:nil; minimum=-100; maximum=100; break;
	case QUEST_VEHICLE_CAL_MODEL_CENTER_Y:
		key="WheelCenterYCm"; value=view?&view->wheelCenterYCm:nil; minimum=-100; maximum=100; break;
	case QUEST_VEHICLE_CAL_MODEL_CENTER_Z:
		key="WheelCenterZCm"; value=view?&view->wheelCenterZCm:nil; minimum=-100; maximum=100; break;
	case QUEST_VEHICLE_CAL_MODEL_RADIUS:
		key=bike?"WheelRadiusCm":"WheelRadiusV2Cm";
		value=view?(bike?&view->wheelRadiusCm:&view->carWheelRadiusCm):nil;
		minimum=bike?-20:0; maximum=40; break;
	case QUEST_VEHICLE_CAL_GLOBAL_PITCH:
		key="WheelPitchHalfDeg"; value=category?&category->carWheelPitchHalfDeg:nil; minimum=-180; maximum=180; break;
	case QUEST_VEHICLE_CAL_GLOBAL_YAW:
		key="WheelYawHalfDeg"; value=category?&category->carWheelYawHalfDeg:nil; minimum=-180; maximum=180; break;
	case QUEST_VEHICLE_CAL_GLOBAL_ROLL:
		key="WheelRollHalfDeg"; value=category?&category->carWheelRollHalfDeg:nil; minimum=-180; maximum=180; break;
	case QUEST_VEHICLE_CAL_MODEL_PITCH:
		key="WheelPitchHalfDeg"; value=view?&view->carWheelPitchHalfDeg:nil; minimum=-180; maximum=180; break;
	case QUEST_VEHICLE_CAL_MODEL_YAW:
		key="WheelYawHalfDeg"; value=view?&view->carWheelYawHalfDeg:nil; minimum=-180; maximum=180; break;
	case QUEST_VEHICLE_CAL_MODEL_ROLL:
		key="WheelRollHalfDeg"; value=view?&view->carWheelRollHalfDeg:nil; minimum=-180; maximum=180; break;
	case QUEST_VEHICLE_CAL_WHEELIE_HEIGHT:
		if(lean){
			lean->wheelieHeightCm = clamp(
				lean->wheelieHeightCm+step, 5, 100);
			SaveBikeLeanValue(model, "WheelieHeightCm",
				lean->wheelieHeightCm);
		}
		return;
	case QUEST_VEHICLE_CAL_STAND_HEIGHT:
		if(lean){
			lean->standHeightCm = clamp(
				lean->standHeightCm+step, 5, 100);
			SaveBikeLeanValue(model, "StandHeightCm",
				lean->standHeightCm);
		}
		return;
	default:
		return;
	}
	if(!value || !key)
		return;
	*value = clamp(*value+step, minimum, maximum);
	if(item >= QUEST_VEHICLE_CAL_OFFSET_X &&
	   item <= QUEST_VEHICLE_CAL_ROT_Z)
		SaveCalibrationValue("BikeHandle", model, hand, key, *value);
	else if(item == QUEST_VEHICLE_CAL_GLOBAL_CENTER_X ||
	        item == QUEST_VEHICLE_CAL_GLOBAL_CENTER_Y ||
	        item == QUEST_VEHICLE_CAL_GLOBAL_CENTER_Z ||
	        item == QUEST_VEHICLE_CAL_GLOBAL_RADIUS ||
	        item == QUEST_VEHICLE_CAL_GLOBAL_PITCH ||
	        item == QUEST_VEHICLE_CAL_GLOBAL_YAW ||
	        item == QUEST_VEHICLE_CAL_GLOBAL_ROLL)
		SaveCategoryCalibrationValue(categoryIndex, key, *value);
	else
		SaveViewCalibrationValue(model, key, *value);
	if(vehicle->IsCar()){
		// The isolated DFF wheel caches the last steering angle. Rebuild it from
		// its authored neutral frame after any live centre/radius/axis edit so the
		// new calibration is visible even while the steering angle is unchanged.
		((CAutomobile*)vehicle)->m_fVrSteeringWheelAppliedAngle = 1000.0f;
	}
}

} // namespace OculusVR

#endif
