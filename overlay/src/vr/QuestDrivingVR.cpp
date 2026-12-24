#include "common.h"

#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "OculusVR.h"
#include "QuestDrivingCalibration.h"
#include "QuestRadio.h"
#include "QuestPda.h"
#include "QuestVehicleMirrors.h"

#include "android.h"
#include "VrHapticProfiles.h"
#include "VrDrivingPhysics.h"
#include "VrSandboxImmersion.h"
#include "NetGameSession.h"
#include "platform_android.h"
#include "Pools.h"
#include "Automobile.h"
#include "Bike.h"
#include "Camera.h"
#include "CutsceneMgr.h"
#include "Frontend.h"
#include "Game.h"
#include "main.h"
#include "ModelInfo.h"
#include "ModelIndices.h"
#include "ModelSets.h"
#include "VehiclePlacement.h"
#include "VehicleViewPlacement.h"
#include "VrDamagedHood.h"
#include "Pad.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "Vehicle.h"
#include "VehicleModelInfo.h"
#include "HandlingMgr.h"
#include "WeaponType.h"
#include "crossplatform.h"
#include "vulkan/rwvk.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unordered_map>

extern CVehicle *FindPlayerVehicle(void);
extern const char *GetVrVehicleModelName(int model);
extern bool gVrFirstPersonActive;

#ifndef MI_LAST_VEHICLE
#define MI_LAST_VEHICLE MI_GHOST
#endif

template<typename T, typename U, typename V>
static inline T clamp(T val, U low, V high) {
	return val < (T)low ? (T)low : (val > (T)high ? (T)high : val);
}

namespace OculusVR {
namespace {

enum { VR_HAND_COUNT = VR_DRIVING_HAND_COUNT };

enum eVrDrivingType
{
	VR_DRIVING_DEFAULT = 0,
	VR_DRIVING_IMMERSIVE,
	VR_DRIVING_MOTION,
	VR_DRIVING_TYPE_COUNT
};

const int gVrBikeModels[VR_BIKE_MODEL_COUNT] = {
	-1
};


static bool gSettingsLoaded;
static int PlacementSet(int model) { return ModelSets::GetVehiclePlacementSet(model); }
static float PlacementValue(int model, const char *key, float fallback) {
	return VehiclePlacement::runtime().value(PlacementSet(model), model, key, fallback);
}
static int gCarDrivingType;
static int gBikeDrivingType;
static int gBoatDrivingType;
static bool gVehicleForwardFireEnabled;
static CVehicle *gButtonDriveByVehicle;
static int gButtonDriveByDirection = -1;
static int gMotionSteeringHand = 1;
// How far the gripping hand is pulled off the wheel plane, towards the
// driver, so the rim does not end up inside its wrist.
static int gWheelHandPullBackMm;
static bool gBikeHorizonLocked = true;
// Third-person vehicle view: the ordinary chase camera in stereo, with the
// default controls. It is not a seating position, so no seat offset applies.
// One switch per kind of vehicle. Riding a bike from behind and sitting
// in a car cockpit are different preferences, and a single flag made
// choosing one mean losing the other.
enum {
	VR_VEHICLE_KIND_CAR = 0,
	VR_VEHICLE_KIND_BIKE,
	VR_VEHICLE_KIND_BOAT,
	VR_VEHICLE_KIND_COUNT
};
static bool gVehicleThirdPerson[VR_VEHICLE_KIND_COUNT];
// Which kind the vehicle page is showing. Everything on it belongs to
// one kind, so the page follows this rather than mixing all three.
static int gVehicleKindEdit;

static int
VehicleKindFor(CVehicle *vehicle)
{
	if(vehicle == nil)
		return gVehicleKindEdit;
	if(vehicle->IsBike())
		return VR_VEHICLE_KIND_BIKE;
	if(vehicle->IsBoat())
		return VR_VEHICLE_KIND_BOAT;
	return VR_VEHICLE_KIND_CAR;
}
// One switch per kind that has a wheel. Hiding the rim in cars, where the
// dashboard already draws one, says nothing about a boat, where the helm
// is the only thing to hold.
static bool gCarWindowsVisible = true;
static int gDamagedHoodMode = VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY;
static bool gImmersiveCarWheelVisible[2] = { false, false };
// The marker teaches the grip, and every immersive vehicle has one to
// teach, so each kind carries its own switch. On until a player who has
// learned that kind turns it off; a rider who knows the bars may still
// want the helm marked.
static bool gHandleHighlights[VR_VEHICLE_KIND_COUNT] =
	{ false, false, false };
static bool gCalibrationPreview;


static bool gBikeHandleGrabbed[VR_HAND_COUNT];
static bool gBikeHandleGripDown[VR_HAND_COUNT];
static float gBikeHandleDistance[VR_HAND_COUNT] = {
	1000.0f, 1000.0f
};
static float gImmersiveBikeSteering;
static float gImmersiveBikePhysicalAngle;
static float gImmersiveBikeDesiredAngle;
static float gImmersiveBikeSteeringOverflow;
static float gImmersiveBikeThrottle;
// The twist is a motorcycle gesture, not an easy one: the hand has to stay on
// the bar while the wrist turns. Off by default, the trigger drives the bike
// the way it drives a car.
static int gBikeManualThrottle;
// A bike leans far enough in the stock game that a rider whose hands are
// pinned to the bars is thrown sideways with it. The physical lean is left
// alone; only what is drawn -- model, camera, rider and the bars the hands
// hold -- uses this fraction of it.
static int gBikeVisualLeanPercent = 50;
// A bike carries every bump into the view through its own pitch and roll.
// With this off the seat keeps only the bike's heading and the horizon stays
// where the room is, which is the difference between riding and being shaken.
static int gBikeViewFollowsTilt;
// Landing a jump badly throws the rider off, as it does on a pad. It can read
// as a crash rather than a stunt in a headset, so it can be switched off.
static int gBikeRiderCanBeThrown = 1;
// How far the throttle is open, as road speed against the model's own top
// speed. The rider reads the bike's pace off his own wrist instead of a
// dial, which is the only instrument a motorcycle in this game has.
static float
BikeThrottleVisual(CBike *bike)
{
	if(!bike || gBikeManualThrottle || bike->pHandling == nil)
		return 0.0f;
	const float maximum = bike->pHandling->Transmission.fMaxVelocity;
	if(!(maximum > 0.01f))
		return 0.0f;
	return clamp(bike->m_vecMoveSpeed.Magnitude2D()/maximum, 0.0f, 1.0f);
}

static float gImmersiveBikeLean;
static bool gBikeThrottleGestureActive;
static bool gBikeThrottleReferenceValid;
static float gBikeThrottleReferenceOrientation[4];
static bool gBikeLeanReferenceValid[VR_HAND_COUNT];
static float gBikeLeanReferenceTrackingY[VR_HAND_COUNT];
static int gBikeLeanGestureState;

static bool gCarWheelGrabbed[VR_HAND_COUNT];
static bool gCarWheelGripDown[VR_HAND_COUNT];
static float gCarWheelDistance[VR_HAND_COUNT] = {
	1000.0f, 1000.0f
};
static float gCarWheelGrabReferenceAngle[VR_HAND_COUNT];
static float gCarWheelContinuousAngle[VR_HAND_COUNT];
static bool gCarWheelAngleValid[VR_HAND_COUNT];
// One hand reads the wheel by where it sits around the rim, so the
// answer is only as good as the spoke from the boss to the hand is
// long. A hand that drifts inwards leaves atan2 turning tracking noise
// into a full lock, so below this the wheel holds and waits for the
// hand to come back out to the rim.
static const float kCarWheelMinSpoke = 0.06f;
// No wrist turns a wheel this far between two frames. A step this big
// is a dropped frame or a branch the unwrap guessed wrong, and taking
// it was what threw the wheel across to the opposite lock.
static const float kCarWheelMaxStep = 0.7853982f;	// 45 degrees
// How far the virtual wheel turns between its two locks.
static const float kCarWheelMaxAngle = 1.3962634f;	// 80 degrees
static bool gCarWheelSpokeUsable[VR_HAND_COUNT];
static float gCarWheelTwoHandReferenceAngle;
static float gCarWheelTwoHandContinuousAngle;
static bool gCarWheelTwoHandAngleValid;
static float gImmersiveCarSteering;
static float gImmersiveCarPhysicalAngle;
static float gImmersivePlanePitch;
static bool gDodoYokeNeutralValid;
static float gDodoYokeNeutralForward;
static uint32 gCarWheelLastStepMs;
static bool gImmersiveCarHornPressed;
static bool gCarHornContact[VR_HAND_COUNT];
static bool gCarHornArmed[VR_HAND_COUNT];
static float gCarHornPreviousDistance[VR_HAND_COUNT] = {
	1000.0f, 1000.0f
};
static bool gPhysicalCabinControlsEnabled = true;
static VrSandboxImmersion::HandbrakeLever gPhysicalHandbrake;
static VrSandboxImmersion::OverheadSirenSwitch gOverheadSirenSwitch;
static VrSandboxImmersion::DoorGrabGesture gPhysicalDoorGrab;
static bool gPhysicalHandbrakeEngaged;
static int gPhysicalDoorPulseFrames;
static CVehicle *gLastCabinVehicle;
static QuestCabinVisuals gCabinVisuals{};
struct CabinVisualSyncCache {
	CVehicle *inCarVehicle = nil;
	CVector handbrakeLocal{ 0.0f, 0.0f, 0.0f };
	CVector sirenLocal{ 0.0f, 0.0f, 0.0f };
	CVector intDoorUserOffset{ 0.0f, 0.0f, 0.0f };
	bool intDoorRightSide = false;
	bool intDoorRear = false;
	int extVehicleRef = -1;
	bool extDoorRear = false;
};
static CabinVisualSyncCache gCabinSyncCache{};
static uint32 gCabinCapturedMask = 0;
static bool gPassengerTriangleWasDown = false;

static bool gVrRadioChangeJustPressed;

static CVehicle *gMotionSteeringVehicle;
static float gMotionVehicleSteering;
static float gMotionVehiclePhysicalAngle;
static bool gMotionSteeringReferenceValid;
static float gMotionSteeringReferenceHeading;

struct ImmersiveSteeringChordState
{
	CVehicle *vehicle;
	uint32 realHandMask;
	bool valid;
	bool referenceActive;
	bool rebaseOnNextValid;
	float referenceAngle;
	float continuousAngle;
	float lastDelta;
	uint32 pointValidMask;
	uint32 captureCount;
	ImmersiveSteeringChordState() : vehicle(nil), realHandMask(0),
		valid(false), referenceActive(false), rebaseOnNextValid(false),
		referenceAngle(0.0f), continuousAngle(0.0f), lastDelta(0.0f),
		pointValidMask(0), captureCount(0) {}
};

struct BikeOneHandSteeringState
{
	CVehicle *vehicle;
	uint32 realHandMask;
	bool valid;
	CVector referenceHandTracking;
	CVector seedChordTracking;
	CVector rightTracking;
	CVector forwardTracking;
	float referencePhysicalAngle;
	BikeOneHandSteeringState() : vehicle(nil), realHandMask(0), valid(false),
		referenceHandTracking(0.0f, 0.0f, 0.0f),
		seedChordTracking(0.0f, 0.0f, 0.0f),
		rightTracking(0.0f, 0.0f, 0.0f),
		forwardTracking(0.0f, 0.0f, 0.0f),
		referencePhysicalAngle(0.0f) {}
};

static ImmersiveSteeringChordState gBikeSteeringChordState;
static BikeOneHandSteeringState gBikeOneHandSteeringState;

static const char *const kSettingsPath = ".\\vr_settings.ini";

static void
SaveSetting(const char *name, int value)
{
	char text[32];
	sprintf(text, "%d", value);
	WritePrivateProfileStringA("VR", name, text, kSettingsPath);
}


} // namespace

void
LoadDrivingSettings()
{
	if(gSettingsLoaded)
		return;
	gVehicleForwardFireEnabled = GetPrivateProfileIntA("VR",
		"DefaultVehicleForwardFire", 1, kSettingsPath) != 0;
	char drivingType[16] = {};
	GetPrivateProfileStringA("VR", "DrivingType", "", drivingType,
		sizeof(drivingType), kSettingsPath);
	int legacyDrivingType;
	if(drivingType[0] != '\0')
		legacyDrivingType = atoi(drivingType);
	else
		legacyDrivingType =
			GetPrivateProfileIntA("VR", "ImmersiveDriving", 1,
				kSettingsPath) != 0 ?
				VR_DRIVING_IMMERSIVE : VR_DRIVING_DEFAULT;
	legacyDrivingType = clamp(legacyDrivingType, (int)VR_DRIVING_DEFAULT,
		(int)VR_DRIVING_TYPE_COUNT-1);
	gWheelHandPullBackMm = clamp((int)(int32)GetPrivateProfileIntA(
		"VR", "WheelHandPullBackMm", 50, kSettingsPath), -80, 80);
	gCarDrivingType = clamp((int)(int32)GetPrivateProfileIntA(
		"VR", "CarDrivingType", legacyDrivingType, kSettingsPath),
		(int)VR_DRIVING_DEFAULT, (int)VR_DRIVING_TYPE_COUNT-1);
	gBikeDrivingType = clamp((int)(int32)GetPrivateProfileIntA(
		"VR", "BikeDrivingType", legacyDrivingType, kSettingsPath),
		(int)VR_DRIVING_DEFAULT, (int)VR_DRIVING_TYPE_COUNT-1);
	// Boats were steered by the car setting when the wheel first reached
	// them. Inheriting it as the fallback keeps that choice for anyone who
	// already made it, and gives the helm a switch of its own from here.
	gBoatDrivingType = clamp((int)(int32)GetPrivateProfileIntA(
		"VR", "BoatDrivingType", gCarDrivingType, kSettingsPath),
		(int)VR_DRIVING_DEFAULT, (int)VR_DRIVING_TYPE_COUNT-1);
	gBikeManualThrottle = GetPrivateProfileIntA("VR",
		"ImmersiveBikeManualThrottle", 0, kSettingsPath) != 0 ? 1 : 0;
	gBikeVisualLeanPercent = clamp((int)(int32)GetPrivateProfileIntA(
		"VR", "BikeVisualLeanPercent", 50, kSettingsPath), 25, 100);
	gBikeViewFollowsTilt = GetPrivateProfileIntA("VR",
		"BikeViewFollowsTilt", 0, kSettingsPath) != 0 ? 1 : 0;
	gBikeRiderCanBeThrown = GetPrivateProfileIntA("VR",
		"BikeRiderCanBeThrown", 1, kSettingsPath) != 0 ? 1 : 0;
	gPhysicalCabinControlsEnabled = GetPrivateProfileIntA("VR",
		"PhysicalCabinControls", 1, kSettingsPath) != 0;
	gMotionSteeringHand = clamp((int)(int32)GetPrivateProfileIntA(
		"VR", "MotionSteeringHand", 1, kSettingsPath), 0,
		VR_HAND_COUNT-1);
	{
		static const char *const key[VR_VEHICLE_KIND_COUNT] = {
			"CarHandleHighlights", "BikeHandleHighlights",
			"BoatHandleHighlights"
		};
		// The bike key came first and stood for every vehicle, so it is
		// the fallback for all three.
		const int legacy = GetPrivateProfileIntA("VR",
			"BikeHandleHighlights", 0, kSettingsPath) != 0 ? 1 : 0;
		for(int kind = 0; kind < VR_VEHICLE_KIND_COUNT; kind++)
			gHandleHighlights[kind] = GetPrivateProfileIntA("VR",
				key[kind], legacy, kSettingsPath) != 0;
	}
	gBikeHorizonLocked = GetPrivateProfileIntA(
		"VR", "BikeLockHorizon", 1, kSettingsPath) != 0;
	{
		// The old single key is the fallback for all three, so a choice
		// already made survives the split.
		static const char *const key[VR_VEHICLE_KIND_COUNT] = {
			"VehicleThirdPersonCar", "VehicleThirdPersonBike",
			"VehicleThirdPersonBoat"
		};
		const int legacy = GetPrivateProfileIntA("VR",
			"VehicleThirdPerson", 0, kSettingsPath) != 0 ? 1 : 0;
		for(int kind = 0; kind < VR_VEHICLE_KIND_COUNT; kind++)
			gVehicleThirdPerson[kind] = GetPrivateProfileIntA("VR",
				key[kind], legacy, kSettingsPath) != 0;
	}
	gCarWindowsVisible = GetPrivateProfileIntA(
		"VR", "ImmersiveCarWindowsVisible", 1, kSettingsPath) != 0;
	gDamagedHoodMode = VrDamagedHood::ClampMode(GetPrivateProfileIntA(
		"VR", "DamagedHoodMode", VrDamagedHood::MODE_CRACKED_LATCH_BREAKAWAY,
		kSettingsPath));
	gImmersiveCarWheelVisible[0] = GetPrivateProfileIntA(
		"VR", "ImmersiveCarWheelVisible", 0, kSettingsPath) != 0;
	// The car key is the boat's fallback, so a choice made before boats had
	// a helm carries over rather than resetting.
	gImmersiveCarWheelVisible[1] = GetPrivateProfileIntA(
		"VR", "ImmersiveBoatWheelVisible",
		gImmersiveCarWheelVisible[0] ? 1 : 0, kSettingsPath) != 0;
	ReloadVehicleCalibration();
	gSettingsLoaded = true;
}

int
GetBikeModelIndex(int model)
{
	for(int index = 0; index < VR_BIKE_MODEL_COUNT; index++)
		if(gVrBikeModels[index] == model)
			return index;
	return -1;
}

int
GetCarModelIndex(int model)
{
	if(model < MI_FIRST_VEHICLE || model > MI_LAST_VEHICLE)
		return -1;
	CBaseModelInfo *base = CModelInfo::GetModelInfo(model);
	if(!base ||
	   ((CVehicleModelInfo*)base)->m_vehicleType != VEHICLE_TYPE_CAR)
		return -1;
	return model-MI_FIRST_VEHICLE;
}

namespace {

static CBike *
GetActivePlayerBike()
{
	return nil;
}

// A boat is steered from a wheel in front of a seat, exactly as a car is,
// and everything the wheel logic reads -- the seat position out of the
// model and the vehicle matrix -- a boat has. The one car-only piece is the
// rotating wheel node, and that is guarded where it is used: boat models do
// not carry one, so only the wheel the port draws itself turns.
static CVehicle *
GetActivePlayerCar()
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle)
		return nil;
	if(vehicle->IsBoat())
		return vehicle;
	// Include the Dodo (IsRealPlane) so it gets a physical pitch/roll flight yoke
	// while excluding non-flyable helicopters.
	return vehicle->IsCar() && !vehicle->IsRealHeli() ? vehicle : nil;
}

static int
GetDrivingTypeForVehicle(CVehicle *vehicle)
{
	if(!vehicle)
		return VR_DRIVING_DEFAULT;
	if(vehicle->IsBike())
		return gBikeDrivingType;
	if(vehicle->IsBoat())
		return gBoatDrivingType;
	if(vehicle->IsCar() && !vehicle->IsRealHeli())
		return gCarDrivingType;
	return VR_DRIVING_DEFAULT;
}

static bool
IsFirstPersonDrivingEnvironmentActive(CVehicle *vehicle)
{
	if(IsQuestVehicleThirdPerson() ||
	   !gVrFirstPersonActive ||
	   gGameState != GS_PLAYING_GAME ||
	   FrontEndMenuManager.m_bGameNotLoaded ||
	   FrontEndMenuManager.m_bWantToRestart ||
	   FrontEndMenuManager.m_bWantToLoad ||
	   CGame::playingIntro ||
	   CCutsceneMgr::IsRunning() ||
	   CCutsceneMgr::IsCutsceneProcessing() ||
	   TheCamera.m_WideScreenOn)
		return false;
	CPlayerPed *player = FindPlayerPed();
	return player && !player->DyingOrDead() && vehicle &&
		vehicle->pDriver == player;
}

static bool
IsDrivingEnvironmentActive()
{
	LoadDrivingSettings();
	CVehicle *vehicle = FindPlayerVehicle();
	return GetDrivingTypeForVehicle(vehicle) != VR_DRIVING_DEFAULT &&
		IsFirstPersonDrivingEnvironmentActive(vehicle);
}

static bool
IsImmersiveEnvironmentActive()
{
	return GetDrivingTypeForVehicle(FindPlayerVehicle()) ==
		VR_DRIVING_IMMERSIVE &&
		IsDrivingEnvironmentActive();
}

static bool
IsMotionEnvironmentActive()
{
	return GetDrivingTypeForVehicle(FindPlayerVehicle()) ==
		VR_DRIVING_MOTION &&
		IsDrivingEnvironmentActive();
}

static bool
IsImmersiveBikeActive(CVehicle *expected = nil)
{
	if(!IsImmersiveEnvironmentActive())
		return false;
	CBike *bike = GetActivePlayerBike();
	return bike && (!expected || expected == bike) &&
		GetBikeModelIndex(bike->GetModelIndex()) >= 0;
}

static bool
IsImmersiveCarActive(CVehicle *expected = nil)
{
	if(!IsImmersiveEnvironmentActive())
		return false;
	CVehicle *car = GetActivePlayerCar();
	return car && (!expected || expected == car);
}

static bool
IsVrBikeActive(CVehicle *expected = nil)
{
	if(!IsDrivingEnvironmentActive())
		return false;
	CBike *bike = GetActivePlayerBike();
	return bike && (!expected || expected == bike) &&
		GetBikeModelIndex(bike->GetModelIndex()) >= 0;
}

static bool
IsVrCarActive(CVehicle *expected = nil)
{
	if(!IsDrivingEnvironmentActive())
		return false;
	CVehicle *car = GetActivePlayerCar();
	return car && (!expected || expected == car);
}

static bool
IsVrDrivingActive(CVehicle *expected = nil)
{
	return IsVrBikeActive(expected) || IsVrCarActive(expected);
}

static CVector
RotateAroundAxis(const CVector &value, CVector axis, float angle)
{
	if(axis.MagnitudeSqr() < 0.000001f || angle == 0.0f)
		return value;
	axis.Normalise();
	const float cosine = Cos(angle);
	const float sine = Sin(angle);
	return value*cosine + CrossProduct(axis, value)*sine +
		axis*(DotProduct(axis, value)*(1.0f-cosine));
}

static void
ApplyHandleRotation(CMatrix *matrix,
	const HandleCalibration &calibration)
{
	const float pitch = DEGTORAD((float)calibration.rotationX/
		VEHICLE_CALIBRATION_VALUE_SCALE);
	const float yaw = DEGTORAD((float)calibration.rotationY/
		VEHICLE_CALIBRATION_VALUE_SCALE);
	const float roll = DEGTORAD((float)calibration.rotationZ/
		VEHICLE_CALIBRATION_VALUE_SCALE);
	if(pitch != 0.0f){
		matrix->GetForward() = RotateAroundAxis(matrix->GetForward(),
			matrix->GetRight(), pitch);
		matrix->GetUp() = RotateAroundAxis(matrix->GetUp(),
			matrix->GetRight(), pitch);
	}
	if(yaw != 0.0f){
		matrix->GetRight() = RotateAroundAxis(matrix->GetRight(),
			matrix->GetUp(), yaw);
		matrix->GetForward() = RotateAroundAxis(matrix->GetForward(),
			matrix->GetUp(), yaw);
	}
	if(roll != 0.0f){
		matrix->GetRight() = RotateAroundAxis(matrix->GetRight(),
			matrix->GetForward(), roll);
		matrix->GetUp() = RotateAroundAxis(matrix->GetUp(),
			matrix->GetForward(), roll);
	}
	matrix->GetRight().Normalise();
	matrix->GetForward().Normalise();
	matrix->GetUp().Normalise();
}

struct BikeHandlePose
{
	CVector center;
	CVector right;
	CVector forward;
	CVector up;
};

static void
GetVehicleControlAdjustment(CVehicle *vehicle, CVector *centerOffset,
	float *radiusOffset)
{
	if(centerOffset)
		*centerOffset = CVector(0.0f, 0.0f, 0.0f);
	if(radiusOffset)
		*radiusOffset = 0.0f;
	if(!vehicle)
		return;
	VehicleCategoryCalibration *category = GetCategoryCalibration(vehicle);
	VehicleViewCalibration *model = GetViewCalibration(vehicle->GetModelIndex());
	if(!category || !model)
		return;
	if(centerOffset)
		*centerOffset = CVector(
			(float)(category->wheelCenterXCm+model->wheelCenterXCm)/100.0f,
			(float)(category->wheelCenterYCm+model->wheelCenterYCm)/100.0f,
			(float)(category->wheelCenterZCm+model->wheelCenterZCm)/100.0f);
	if(radiusOffset)
		*radiusOffset = (float)(category->wheelRadiusCm+
			model->wheelRadiusCm)/100.0f;
}

static bool
BuildBikeHandlePose(CBike *bike, BikeHandlePose *pose)
{
	(void)bike;
	(void)pose;
	return false;
}

static bool
BuildDrawnBikeHandlePose(CBike *bike, BikeHandlePose *pose)
{
	(void)bike;
	(void)pose;
	return false;
}

static bool
BuildBikeHandleMatrix(int hand, CMatrix *matrix, bool applySteering)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT ||
	   !IsImmersiveBikeActive())
		return false;
	CBike *bike = GetActivePlayerBike();
	HandleCalibration *calibration =
		GetBikeCalibration(bike->GetModelIndex(), hand);
	if(!calibration)
		return false;
	BikeHandlePose pose;
	if(!BuildBikeHandlePose(bike, &pose))
		return false;
	// The neutral frame stays the reference for anything that must not swing
	// with the bars, the dashboard HUD above all. The hands take the drawn one.
	const bool onDrawnBars =
		applySteering && BuildDrawnBikeHandlePose(bike, &pose);
	float controlRadiusOffset = 0.0f;
	GetVehicleControlAdjustment(bike, nil, &controlRadiusOffset);
	matrix->SetUnity();
	matrix->GetRight() = pose.up*(hand == 0 ? -1.0f : 1.0f);
	matrix->GetForward() = pose.forward;
	matrix->GetUp() =
		CrossProduct(matrix->GetRight(), matrix->GetForward());
	matrix->GetUp().Normalise();
	float lateral = (float)calibration->offsetX/200.0f+
		(hand == 0 ? -controlRadiusOffset : controlRadiusOffset);
	lateral = hand == 0 ? Min(lateral, -0.08f) : Max(lateral, 0.08f);
	matrix->GetPosition() = pose.center+
		pose.right*lateral+
		pose.forward*((float)calibration->offsetY/200.0f)+
		pose.up*((float)calibration->offsetZ/200.0f);
	ApplyHandleRotation(matrix, *calibration);
	const float steeringAngle = gImmersiveBikePhysicalAngle;
	if(applySteering && !onDrawnBars && steeringAngle != 0.0f){
		matrix->GetPosition() = pose.center+RotateAroundAxis(
			matrix->GetPosition()-pose.center, pose.up, steeringAngle);
		matrix->GetRight() = RotateAroundAxis(
			matrix->GetRight(), pose.up, steeringAngle);
		matrix->GetForward() = RotateAroundAxis(
			matrix->GetForward(), pose.up, steeringAngle);
		matrix->GetUp() = RotateAroundAxis(
			matrix->GetUp(), pose.up, steeringAngle);
	}
	if(hand == 1){
		// The throttle hand turns with road speed, over the same travel the
		// physical twist uses and about the axis that solver measures. It is
		// the rendered wrist only; the accelerator is still the trigger.
		const float twist = BikeThrottleVisual(bike)*DEGTORAD(43.0f);
		if(twist > 0.0f){
			// Opening the throttle rolls the wrist back towards the
			// rider, which is the negative direction about this axis.
			matrix->GetRight() = RotateAroundAxis(
				matrix->GetRight(), matrix->GetForward(), -twist);
			matrix->GetUp() = RotateAroundAxis(
				matrix->GetUp(), matrix->GetForward(), -twist);
		}
	}
	return true;
}

struct CarWheelPose
{
	CVector center;
	CVector right;
	CVector up;
	CVector normal;
	float radius;
};

static bool
BuildCarWheelPose(CVehicle *car, CarWheelPose *pose)
{
	if(!car || !pose)
		return false;
	CVehicleModelInfo *model = (CVehicleModelInfo*)
		CModelInfo::GetModelInfo(car->GetModelIndex());
	if(!model)
		return false;
	VehicleCategoryCalibration *category = GetCategoryCalibration(car);
	VehicleViewCalibration *view = GetViewCalibration(car->GetModelIndex());
	const int pitchHalfDeg = clamp(
		(category ? category->carWheelPitchHalfDeg : 0)+
		(view ? view->carWheelPitchHalfDeg : 0),
		-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
		 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
	const int yawHalfDeg = clamp(
		(category ? category->carWheelYawHalfDeg : 0)+
		(view ? view->carWheelYawHalfDeg : 0),
		-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
		 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
	const int rollHalfDeg = clamp(
		(category ? category->carWheelRollHalfDeg : 0)+
		(view ? view->carWheelRollHalfDeg : 0),
		-VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG,
		 VR_CAR_WHEEL_MAX_ROTATION_HALF_DEG);
	int radiusCm = category ? category->carWheelRadiusCm :
		VR_CAR_WHEEL_DEFAULT_RADIUS_CM;
	if(view && view->carWheelRadiusCm != 0)
		radiusCm = view->carWheelRadiusCm;
	pose->radius = (float)clamp(radiusCm,
		VR_CAR_WHEEL_MIN_RADIUS_CM, VR_CAR_WHEEL_MAX_RADIUS_CM)/100.0f;
	VehiclePlacement::WheelSpec values;
	values.offset=VehiclePlacement::Vec(
		(float)((category?category->wheelCenterXCm:0)+(view?view->wheelCenterXCm:0)),
		(float)((category?category->wheelCenterYCm:0)+(view?view->wheelCenterYCm:0)),
		(float)((category?category->wheelCenterZCm:0)+(view?view->wheelCenterZCm:0)));
	values.angles=VehiclePlacement::Vec(pitchHalfDeg*.5f,yawHalfDeg*.5f,rollHalfDeg*.5f);
	values.radius=pose->radius*100.f;
	values=VehiclePlacement::resolveWheel(VehiclePlacement::runtime(),PlacementSet(car->GetModelIndex()),car->GetModelIndex(),values);
	CVector seat=model->GetFrontSeatPosn();
	VehiclePlacement::Basis shared=VehiclePlacement::wheel(VehiclePlacement::Vec(seat.x,seat.y,seat.z),car->IsBoat(),values);
	CVector p(shared.position.x,shared.position.y,shared.position.z);
	pose->center=car->GetPosition()+Multiply3x3(car->GetMatrix(),p);
	pose->right=Multiply3x3(car->GetMatrix(),CVector(shared.right.x,shared.right.y,shared.right.z));
	pose->normal=Multiply3x3(car->GetMatrix(),CVector(shared.forward.x,shared.forward.y,shared.forward.z));
	pose->up=Multiply3x3(car->GetMatrix(),CVector(shared.up.x,shared.up.y,shared.up.z));
	pose->radius=values.radius*.01f;
	return true;
}

static bool
BuildCarWheelCenter(CVehicle *car, CVector *center, CVector *axis)
{
	CarWheelPose pose;
	if(!center || !axis || !BuildCarWheelPose(car, &pose))
		return false;
	*center = pose.center;
	*axis = pose.normal;
	return true;
}

static bool
BuildCarWheelMatrix(int hand, CMatrix *matrix, bool applySteering)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT ||
	   !IsVrCarActive())
		return false;
	CVehicle *car = GetActivePlayerCar();
	CarWheelPose pose;
	if(!BuildCarWheelPose(car, &pose))
		return false;
	matrix->SetUnity();
	matrix->GetRight() = pose.right;
	matrix->GetForward() = pose.normal;
	matrix->GetUp() =
		CrossProduct(matrix->GetRight(), matrix->GetForward());
	matrix->GetUp().Normalise();
	matrix->GetPosition() = pose.center+
		pose.right*((hand == 0 ? -1.0f : 1.0f)*pose.radius);
	const float physicalAngle = IsImmersiveCarActive() ?
		gImmersiveCarPhysicalAngle : gMotionVehiclePhysicalAngle;
	if(applySteering && physicalAngle != 0.0f){
		const float angle = -physicalAngle;
		matrix->GetPosition() = pose.center+RotateAroundAxis(
			matrix->GetPosition()-pose.center, pose.normal, angle);
		matrix->GetRight() = RotateAroundAxis(
			matrix->GetRight(), pose.normal, angle);
		matrix->GetForward() = RotateAroundAxis(
			matrix->GetForward(), pose.normal, angle);
		matrix->GetUp() = RotateAroundAxis(
			matrix->GetUp(), pose.normal, angle);
	}
	return true;
}

static void
UpdateImmersiveCarModelSteeringWheelInternal(CVehicle *vehicle)
{
	if(!vehicle || !vehicle->IsCar())
		return;
	CAutomobile *car = (CAutomobile*)vehicle;
	RwFrame *wheelFrame = car->m_aCarNodes[CAR_STEERING_WHEEL];
	if(!wheelFrame || !car->m_bVrSteeringWheelNeutralValid)
		return;

	float physicalAngle = 0.0f;
	if(IsImmersiveCarActive(car))
		physicalAngle = gImmersiveCarPhysicalAngle;
	else if(IsMotionEnvironmentActive() && IsVrCarActive(car))
		physicalAngle = gMotionVehiclePhysicalAngle;
	else if(IsFirstPersonDrivingEnvironmentActive(car) && PlacementSet(car->GetModelIndex()) == VehiclePlacement::TriPackSet)
		physicalAngle = clamp(car->m_fSteerInput, -1.0f, 1.0f) * kCarWheelMaxAngle;
	const float visualAngle = -physicalAngle;
	if(Abs(visualAngle-car->m_fVrSteeringWheelAppliedAngle) < 0.0001f)
		return;

	CMatrix wheelMatrix(RwFrameGetMatrix(wheelFrame), false);
	wheelMatrix.CopyOnlyMatrix(car->m_vrSteeringWheelNeutralMatrix);
	if(visualAngle != 0.0f){
		RwFrame *parent = RwFrameGetParent(wheelFrame);
		CarWheelPose wheelPose;
		if(!parent || !BuildCarWheelPose(car, &wheelPose)){
			wheelMatrix.UpdateRW();
			car->m_fVrSteeringWheelAppliedAngle = 0.0f;
			return;
		}
		// Candidate atomics do not share a common authored local axis or pivot.
		// Convert the authoritative calibrated wheel centre and normal into the
		// frame parent's space, then rotate both basis and origin around that pivot.
		// This also handles DFFs whose isolated wheel geometry is authored in car
		// coordinates with a zero frame origin; rotating the frame at its own origin
		// would otherwise swing the wheel through the dashboard.
		CMatrix parentWorld(RwFrameGetLTM(parent), false);
		CMatrix inverseParent;
		Invert(parentWorld, inverseParent);
		CVector localAxis = Multiply3x3(inverseParent, wheelPose.normal);
		if(localAxis.MagnitudeSqr() < 0.0001f){
			wheelMatrix.UpdateRW();
			car->m_fVrSteeringWheelAppliedAngle = 0.0f;
			return;
		}
		localAxis.Normalise();
		const CVector localPivot = inverseParent*wheelPose.center;
		wheelMatrix.GetPosition() = localPivot+RotateAroundAxis(
			wheelMatrix.GetPosition()-localPivot, localAxis, visualAngle);
		wheelMatrix.GetRight() = RotateAroundAxis(
			wheelMatrix.GetRight(), localAxis, visualAngle);
		wheelMatrix.GetForward() = RotateAroundAxis(
			wheelMatrix.GetForward(), localAxis, visualAngle);
		wheelMatrix.GetUp() = RotateAroundAxis(
			wheelMatrix.GetUp(), localAxis, visualAngle);
	}
	wheelMatrix.UpdateRW();
	car->m_fVrSteeringWheelAppliedAngle = visualAngle;
}

static float
WrapAngle(float angle)
{
	while(angle > PI) angle -= TWOPI;
	while(angle < -PI) angle += TWOPI;
	return angle;
}

static float
UnwrapAngle(float angle, float reference)
{
	while(angle-reference > PI) angle -= TWOPI;
	while(angle-reference < -PI) angle += TWOPI;
	return angle;
}

static float
PlanarAngle(const CVector &vector, const CVector &right,
	const CVector &up)
{
	return atan2f(DotProduct(vector, up), DotProduct(vector, right));
}

static bool
WorldVectorToTracking(const CVector &world, CVector *tracking)
{
	if(!tracking)
		return false;
	const float source[3] = { world.x, world.y, world.z };
	float result[3];
	if(!rw::vulkan::firstPersonWorldVectorToPlay(source, result))
		return false;
	*tracking = CVector(result[0], result[1], result[2]);
	return true;
}

static bool
GetTrackingHandPosition(const androidgame::PadInput &input, int hand,
	CVector *position)
{
	if(!position || hand < 0 || hand >= VR_HAND_COUNT ||
	   !input.gripPose[hand].valid)
		return false;
	*position = CVector(input.gripPose[hand].position[0],
		input.gripPose[hand].position[1],
		input.gripPose[hand].position[2]);
	return isfinite(position->x) && isfinite(position->y) &&
		isfinite(position->z);
}

static bool
CaptureBikeOneHandSteering(CBike *bike, uint32 realHandMask,
	const CVector &neutralChord, const BikeHandlePose &pose,
	float physicalAngle, const androidgame::PadInput &input)
{
	if(!bike || (realHandMask != 1u && realHandMask != 2u))
		return false;
	gBikeOneHandSteeringState = BikeOneHandSteeringState();
	const int hand = realHandMask == 1u ? 0 : 1;
	CVector handTracking;
	if(!GetTrackingHandPosition(input, hand, &handTracking))
		return false;

	CVector rightTracking, forwardTracking;
	if(!WorldVectorToTracking(pose.right, &rightTracking) ||
	   !WorldVectorToTracking(pose.forward, &forwardTracking) ||
	   rightTracking.MagnitudeSqr() < 0.0001f ||
	   forwardTracking.MagnitudeSqr() < 0.0001f)
		return false;
	rightTracking.Normalise();
	forwardTracking -= rightTracking*
		DotProduct(forwardTracking, rightTracking);
	if(forwardTracking.MagnitudeSqr() < 0.0001f)
		return false;
	forwardTracking.Normalise();

	CVector seedChord = neutralChord;
	if(physicalAngle != 0.0f)
		seedChord = RotateAroundAxis(seedChord, pose.up, physicalAngle);
	CVector seedTracking;
	if(!WorldVectorToTracking(seedChord, &seedTracking))
		return false;
	const float seedRight = DotProduct(seedTracking, rightTracking);
	const float seedForward = DotProduct(seedTracking, forwardTracking);
	if(seedRight*seedRight+seedForward*seedForward <= 0.0001f)
		return false;

	gBikeOneHandSteeringState.vehicle = bike;
	gBikeOneHandSteeringState.realHandMask = realHandMask;
	gBikeOneHandSteeringState.valid = true;
	gBikeOneHandSteeringState.referenceHandTracking = handTracking;
	gBikeOneHandSteeringState.seedChordTracking = seedTracking;
	gBikeOneHandSteeringState.rightTracking = rightTracking;
	gBikeOneHandSteeringState.forwardTracking = forwardTracking;
	gBikeOneHandSteeringState.referencePhysicalAngle = physicalAngle;
	return true;
}

static bool
RebaseBikeOneHandSteering(CBike *bike, uint32 realHandMask,
	float appliedAngle, const androidgame::PadInput &input)
{
	if(!bike || !gBikeOneHandSteeringState.valid ||
	   gBikeOneHandSteeringState.vehicle != bike ||
	   gBikeOneHandSteeringState.realHandMask != realHandMask ||
	   (realHandMask != 1u && realHandMask != 2u))
		return false;
	const int hand = realHandMask == 1u ? 0 : 1;
	CVector currentHandTracking;
	if(!GetTrackingHandPosition(input, hand, &currentHandTracking))
		return false;
	CVector steeringAxis = CrossProduct(
		gBikeOneHandSteeringState.rightTracking,
		gBikeOneHandSteeringState.forwardTracking);
	if(steeringAxis.MagnitudeSqr() < 0.0001f)
		return false;
	steeringAxis.Normalise();
	const float appliedDelta = WrapAngle(appliedAngle-
		gBikeOneHandSteeringState.referencePhysicalAngle);
	gBikeOneHandSteeringState.seedChordTracking = RotateAroundAxis(
		gBikeOneHandSteeringState.seedChordTracking, steeringAxis,
		appliedDelta);
	gBikeOneHandSteeringState.referenceHandTracking = currentHandTracking;
	gBikeOneHandSteeringState.referencePhysicalAngle = appliedAngle;
	return true;
}

static bool
SolveBikeOneHandSteering(CBike *bike, uint32 realHandMask,
	float *desiredAngle, const androidgame::PadInput &input)
{
	if(!bike || !desiredAngle || !gBikeOneHandSteeringState.valid ||
	   gBikeOneHandSteeringState.vehicle != bike ||
	   gBikeOneHandSteeringState.realHandMask != realHandMask ||
	   (realHandMask != 1u && realHandMask != 2u))
		return false;
	const int hand = realHandMask == 1u ? 0 : 1;
	CVector currentHandTracking;
	if(!GetTrackingHandPosition(input, hand, &currentHandTracking))
		return false;
	const float handSign = realHandMask == 2u ? 2.0f : -2.0f;
	const CVector actualChord =
		gBikeOneHandSteeringState.seedChordTracking+
		(currentHandTracking-
		 gBikeOneHandSteeringState.referenceHandTracking)*handSign;
	const float actualRight = DotProduct(actualChord,
		gBikeOneHandSteeringState.rightTracking);
	const float actualForward = DotProduct(actualChord,
		gBikeOneHandSteeringState.forwardTracking);
	if(actualRight*actualRight+actualForward*actualForward <= 0.0001f ||
	   !isfinite(actualChord.x) || !isfinite(actualChord.y) ||
	   !isfinite(actualChord.z))
		return false;
	const float seedAngle = PlanarAngle(
		gBikeOneHandSteeringState.seedChordTracking,
		gBikeOneHandSteeringState.rightTracking,
		gBikeOneHandSteeringState.forwardTracking);
	const float currentAngle = PlanarAngle(actualChord,
		gBikeOneHandSteeringState.rightTracking,
		gBikeOneHandSteeringState.forwardTracking);
	*desiredAngle = gBikeOneHandSteeringState.referencePhysicalAngle+
		WrapAngle(currentAngle-seedAngle);
	return isfinite(*desiredAngle);
}

static void
ResetBikeInteraction()
{
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		gBikeHandleGrabbed[hand] = false;
		gBikeHandleGripDown[hand] = false;
		gBikeHandleDistance[hand] = 1000.0f;
		gBikeLeanReferenceValid[hand] = false;
		gBikeLeanReferenceTrackingY[hand] = 0.0f;
	}
	gImmersiveBikeSteering = 0.0f;
	gImmersiveBikePhysicalAngle = 0.0f;
	gImmersiveBikeDesiredAngle = 0.0f;
	gImmersiveBikeSteeringOverflow = 0.0f;
	gImmersiveBikeThrottle = 0.0f;
	gImmersiveBikeLean = 0.0f;
	gBikeLeanGestureState = 0;
	gBikeThrottleGestureActive = false;
	gBikeThrottleReferenceValid = false;
	gBikeSteeringChordState = ImmersiveSteeringChordState();
	gBikeOneHandSteeringState = BikeOneHandSteeringState();
}

static void
ResetCarInteraction()
{
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		gCarWheelGrabbed[hand] = false;
		gCarWheelGripDown[hand] = false;
		gCarWheelDistance[hand] = 1000.0f;
		gCarWheelGrabReferenceAngle[hand] = 0.0f;
		gCarWheelContinuousAngle[hand] = 0.0f;
		gCarWheelAngleValid[hand] = false;
		gCarWheelSpokeUsable[hand] = false;
		gCarHornContact[hand] = false;
		gCarHornArmed[hand] = false;
		gCarHornPreviousDistance[hand] = 1000.0f;
	}
	gImmersiveCarSteering = 0.0f;
	gImmersiveCarPhysicalAngle = 0.0f;
	gImmersivePlanePitch = 0.0f;
	gDodoYokeNeutralValid = false;
	gDodoYokeNeutralForward = 0.0f;
	gCarWheelLastStepMs = 0;
	gCarWheelTwoHandReferenceAngle = 0.0f;
	gCarWheelTwoHandContinuousAngle = 0.0f;
	gCarWheelTwoHandAngleValid = false;
	gImmersiveCarHornPressed = false;
	gPhysicalHandbrake.Reset();
	gOverheadSirenSwitch.Reset();
	gPhysicalHandbrakeEngaged = false;
	gLastCabinVehicle = nil;
	gCabinSyncCache.inCarVehicle = nil;
}

struct CachedDoorHandleMetrics {
	bool valid = false;
	CVector extLocal{ 0.0f, 0.0f, 0.0f };
	CVector intLocal{ 0.0f, 0.0f, 0.0f };
};

static std::unordered_map<const RpGeometry *, CachedDoorHandleMetrics> gDoorHandleCache;

struct DoorAtomicFindCtx {
	RwFrame *wantFrame = nil;
	const char *wantName = nil;
	RpAtomic *found = nil;
};

static RpAtomic *
FindIntactDoorAtomicCb(RpAtomic *atomic, void *data)
{
	if(!atomic || !data)
		return atomic;
	auto *ctx = static_cast<DoorAtomicFindCtx *>(data);
	if(ctx->found)
		return atomic;
	if(!(RpAtomicGetFlags(atomic) & rpATOMICRENDER) ||
	   (CVisibilityPlugins::GetAtomicId(atomic) & ATOMIC_FLAG_DAM))
		return atomic;
	RwFrame *frame = RpAtomicGetFrame(atomic);
	if(!frame)
		return atomic;
	if(ctx->wantFrame && frame == ctx->wantFrame){
		ctx->found = atomic;
		return atomic;
	}
	const char *name = GetFrameNodeName(frame);
	if(name && ctx->wantName && strcmp(name, ctx->wantName) == 0)
		ctx->found = atomic;
	return atomic;
}

static bool
ComputeCarDoorHandleWorld(CVehicle *veh, bool rightSide, bool interior,
                          CVector *outPos, CVector *outRight,
                          CVector *outFwd, CVector *outUp,
                          bool rearDoor = false)
{
	if(!veh || !veh->IsCar() || !outPos)
		return false;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	const int nodeIdx = rearDoor
		? (rightSide ? CAR_DOOR_RR : CAR_DOOR_LR)
		: (rightSide ? CAR_DOOR_RF : CAR_DOOR_LF);
	if(rearDoor &&
	   (car->m_aCarNodes[nodeIdx] == nil ||
	    CVehicleModelInfo::GetMaximumNumberOfPassengersFromNumberOfDoors(veh->GetModelIndex()) < 3))
		return false;
	const bool noDoors = car->pHandling && (car->pHandling->Flags & HANDLING_NO_DOORS) != 0;
	const eDoors doorId = rearDoor
		? (rightSide ? DOOR_REAR_RIGHT : DOOR_REAR_LEFT)
		: (rightSide ? DOOR_FRONT_RIGHT : DOOR_FRONT_LEFT);
	const bool doorMissing = car->Damage.GetDoorStatus(doorId) == DOOR_STATUS_MISSING;
	if(interior && (noDoors || doorMissing))
		return false;

	const CVector vPos = veh->GetPosition();
	const CVector vRight = veh->GetRight();
	const CVector vFwd = veh->GetForward();
	const CVector vUp = veh->GetUp();

	if(!noDoors && !doorMissing && veh->GetClump()){
		RwFrame *doorFrame = car->m_aCarNodes[nodeIdx];
		DoorAtomicFindCtx ctx{};
		ctx.wantFrame = doorFrame;
		ctx.wantName = rearDoor
			? (rightSide ? "door_rr_dummy" : "door_lr_dummy")
			: (rightSide ? "door_rf_dummy" : "door_lf_dummy");
		RpClumpForAllAtomics(veh->GetClump(), FindIntactDoorAtomicCb, &ctx);
		if(ctx.found){
			RwFrame *actualFrame = RpAtomicGetFrame(ctx.found);
			RpGeometry *geo = RpAtomicGetGeometry(ctx.found);
			if(actualFrame && geo && RpGeometryGetNumVertices(geo) >= 4){
				if(gDoorHandleCache.size() > 256)
					gDoorHandleCache.clear();
				auto it = gDoorHandleCache.find(geo);
				if(it == gDoorHandleCache.end()){
					CachedDoorHandleMetrics m{};
					const int nVerts = RpGeometryGetNumVertices(geo);
					const RwV3d *verts = RpMorphTargetGetVertices(RpGeometryGetMorphTarget(geo, 0));
					if(verts){
						float minX = 1e6f, maxX = -1e6f;
						float minY = 1e6f, maxY = -1e6f;
						float minZ = 1e6f, maxZ = -1e6f;
						for(int i = 0; i < nVerts; ++i){
							const RwV3d &v = verts[i];
							if(v.x < minX) minX = v.x;
							if(v.x > maxX) maxX = v.x;
							if(v.y < minY) minY = v.y;
							if(v.y > maxY) maxY = v.y;
							if(v.z < minZ) minZ = v.z;
							if(v.z > maxZ) maxZ = v.z;
						}
						const float spanY = maxY - minY;
						const float spanZ = maxZ - minZ;
						if(spanY > 0.20f && spanZ > 0.15f){
							// Scan the rear 45% of the door (away from the front side mirror
							// near the hinge) to locate the outer metal skin and window sill beltline.
							const float rearCutY = minY + 0.45f * spanY;
							float rearMinX = 1e6f, rearMaxX = -1e6f;
							bool anyRear = false;
							for(int i = 0; i < nVerts; ++i){
								const RwV3d &v = verts[i];
								if(v.y > rearCutY) continue;
								anyRear = true;
								if(v.x < rearMinX) rearMinX = v.x;
								if(v.x > rearMaxX) rearMaxX = v.x;
							}
							const float outerX = anyRear ? (rightSide ? rearMaxX : rearMinX)
							                             : (rightSide ? maxX : minX);
							const float innerX = anyRear ? (rightSide ? rearMinX : rearMaxX)
							                             : (rightSide ? minX : maxX);
							// Beltline = highest Z in the rear half that still lies on the outer skin
							// (above the sill, glass and pillars taper inward away from outerX).
							float beltZ = -1e6f;
							const float beltCutY = minY + 0.55f * spanY;
							for(int i = 0; i < nVerts; ++i){
								const RwV3d &v = verts[i];
								if(v.y > beltCutY) continue;
								if(fabsf(v.x - outerX) <= 0.045f && v.z > beltZ)
									beltZ = v.z;
							}
							if(beltZ < minZ + 0.25f * spanZ)
								beltZ = minZ + 0.65f * spanZ;
							const float extZ = clamp(beltZ - 0.085f, minZ + 0.45f * spanZ, maxZ - 0.04f);
							const float intZ = clamp(beltZ - 0.130f, minZ + 0.40f * spanZ, maxZ - 0.06f);
							m.extLocal = CVector(
								outerX + (rightSide ? 0.010f : -0.010f),
								minY + 0.17f * spanY,
								extZ);
							m.intLocal = CVector(
								innerX + (rightSide ? -0.022f : 0.022f),
								minY + 0.50f * spanY,
								intZ);
							m.valid = true;
						}
					}
					it = gDoorHandleCache.emplace(geo, m).first;
				}
				if(it->second.valid){
					const RwMatrix *ltm = RwFrameGetLTM(actualFrame);
					if(ltm){
						const CVector dPos(ltm->pos.x, ltm->pos.y, ltm->pos.z);
						CVector dRight(ltm->right.x, ltm->right.y, ltm->right.z);
						CVector dFwd(ltm->up.x, ltm->up.y, ltm->up.z);
						CVector dUp(ltm->at.x, ltm->at.y, ltm->at.z);
						const CVector &loc = interior ? it->second.intLocal : it->second.extLocal;
						*outPos = dPos + dRight * loc.x + dFwd * loc.y + dUp * loc.z;
						if(dRight.MagnitudeSqr() > 1e-6f) dRight.Normalise();
						if(dFwd.MagnitudeSqr() > 1e-6f) dFwd.Normalise();
						if(dUp.MagnitudeSqr() > 1e-6f) dUp.Normalise();
						if(outRight) *outRight = dRight;
						if(outFwd) *outFwd = dFwd;
						if(outUp) *outUp = dUp;
						return true;
					}
				}
			}
		}
	}

	// Fallback for doorless/missing-door cars: anchor to front seat beltline, not chassis floor.
	float halfWidth = 0.90f;
	float boxMaxZ = 0.75f;
	if(CColModel *col = veh->GetColModel()){
		halfWidth = clamp(col->boundingBox.max.x, 0.72f, 1.35f);
		boxMaxZ = col->boundingBox.max.z;
	}
	CVector seat(0.45f, 0.0f, 0.15f);
	if(CVehicleModelInfo *mi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(veh->GetModelIndex())))
		seat = mi->GetFrontSeatPosn();
	const float sideSign = rightSide ? 1.0f : -1.0f;
	const float rearYShift = rearDoor ? -0.80f : 0.0f;
	const float xOff = interior ? (sideSign * (halfWidth - 0.10f)) : (sideSign * (halfWidth + 0.015f));
	const float yOff = (interior ? (seat.y + 0.16f) : (seat.y + 0.04f)) + rearYShift;
	const float zOff = clamp(seat.z + 0.24f, 0.18f, boxMaxZ - 0.18f);
	*outPos = vPos + vRight * xOff + vFwd * yOff + vUp * zOff;
	if(outRight) *outRight = vRight;
	if(outFwd) *outFwd = vFwd;
	if(outUp) *outUp = vUp;
	return true;
}

static void
ResetMotionInteraction()
{
	gMotionSteeringVehicle = nil;
	gMotionVehicleSteering = 0.0f;
	gMotionVehiclePhysicalAngle = 0.0f;
	gMotionSteeringReferenceValid = false;
	gMotionSteeringReferenceHeading = 0.0f;
}

static bool
GetRawHandPosition(int hand, CVector *position)
{
	CMatrix matrix;
	if(!position || !GetQuestRawTrackedHandMatrix(hand, &matrix))
		return false;
	*position = matrix.GetPosition();
	return true;
}

static void
UpdateCarHorn(CVehicle *car, const CVector &center,
	uint32 blockedHands)
{
	if(!car){
		gImmersiveCarHornPressed = false;
		return;
	}
	bool pressed = false;
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		const bool unavailable =
			(blockedHands & (1u << hand)) != 0 ||
			gCarWheelGrabbed[hand] ||
			IsQuestDrivingHandUnavailable(hand);
		CVector handPosition;
		if(unavailable ||
		   !GetRawHandPosition(hand, &handPosition)){
			gCarHornContact[hand] = false;
			gCarHornArmed[hand] = false;
			gCarHornPreviousDistance[hand] = 1000.0f;
			continue;
		}
		const float distance = (handPosition-center).Magnitude();
		const float previous = gCarHornPreviousDistance[hand];
		if(gCarHornContact[hand]){
			if(distance > 0.15f)
				gCarHornContact[hand] = false;
		}else{
			if(distance >= 0.12f && distance <= 0.26f &&
			   previous < 999.0f && distance < previous-0.002f)
				gCarHornArmed[hand] = true;
			if(distance > 0.26f)
				gCarHornArmed[hand] = false;
			if(gCarHornArmed[hand] && distance <= 0.105f &&
			   previous < 999.0f && distance < previous){
				gCarHornContact[hand] = true;
				gCarHornArmed[hand] = false;
				androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_UI_CLICK, 1.0f);
			}
		}
		gCarHornPreviousDistance[hand] = distance;
		pressed = pressed || gCarHornContact[hand];
	}
	gImmersiveCarHornPressed = pressed;
}

static uint32
UpdateImmersiveCarInput(const float *grips, uint32 blockedHands)
{
	if(!grips || !IsImmersiveCarActive()){
		ResetCarInteraction();
		return 0;
	}
	CVehicle *car = GetActivePlayerCar();
	if(!car){
		ResetCarInteraction();
		return 0;
	}
	RestrictQuestVehicleWeaponsToSidearms();
	CMatrix anchors[VR_HAND_COUNT];
	CVector positions[VR_HAND_COUNT];
	bool anchorValid[VR_HAND_COUNT] = {};
	bool poseValid[VR_HAND_COUNT] = {};
	bool justGrabbed[VR_HAND_COUNT] = {};
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		anchorValid[hand] =
			BuildCarWheelMatrix(hand, &anchors[hand], false);
		poseValid[hand] =
			GetRawHandPosition(hand, &positions[hand]);
		gCarWheelDistance[hand] =
			anchorValid[hand] && poseValid[hand] ?
				(positions[hand]-
				 anchors[hand].GetPosition()).Magnitude() :
				1000.0f;
		const bool unavailable =
			(blockedHands & (1u << hand)) != 0 ||
			!anchorValid[hand] || !poseValid[hand] ||
			IsQuestDrivingHandUnavailable(hand);
		const bool toggleGrip = androidgame::VrDrivingGripToggleEnabled();
		bool releasedThisFrame = false;
		if(gCarWheelGrabbed[hand]){
			const bool releaseNow = unavailable ||
				(toggleGrip
					? (gCarWheelDistance[hand] > 0.38f || (grips[hand] >= 0.65f && !gCarWheelGripDown[hand]))
					: (grips[hand] <= 0.30f));
			if(releaseNow){
				gCarWheelGrabbed[hand] = false;
				gCarWheelAngleValid[hand] = false;
				gCarWheelSpokeUsable[hand] = false;
				releasedThisFrame = true;
			}
		}
		if(!gCarWheelGrabbed[hand] && !releasedThisFrame && !unavailable &&
		   grips[hand] >= 0.65f && !gCarWheelGripDown[hand] &&
		   gCarWheelDistance[hand] <= 0.23f){
			gCarWheelGrabbed[hand] = true;
			justGrabbed[hand] = true;
			androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 1.0f);
		}
		if(grips[hand] <= 0.30f)
			gCarWheelGripDown[hand] = false;
		else if(grips[hand] >= 0.65f)
			gCarWheelGripDown[hand] = true;
	}

	const bool left = gCarWheelGrabbed[0] && anchorValid[0];
	const bool right = gCarWheelGrabbed[1] && anchorValid[1];
	CVector center, axis;
	if(!BuildCarWheelCenter(car, &center, &axis)){
		ResetCarInteraction();
		return 0;
	}
	if(anchorValid[0] && anchorValid[1])
		center = (anchors[0].GetPosition()+
			anchors[1].GetPosition())*0.5f;
	CVector carRight = car->GetRight();
	CVector carUp = car->GetUp();
	carRight.Normalise();
	carUp.Normalise();
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		if(!justGrabbed[hand])
			continue;
		const float angle = PlanarAngle(
			positions[hand]-center, carRight, carUp);
		gCarWheelGrabReferenceAngle[hand] =
			WrapAngle(angle-gImmersiveCarPhysicalAngle);
		gCarWheelContinuousAngle[hand] =
			gImmersiveCarPhysicalAngle;
		gCarWheelAngleValid[hand] = true;
		gCarWheelSpokeUsable[hand] = true;
	}

	const uint32 stepNowMs = CTimer::GetTimeInMillisecondsNonClipped();
	const float wheelDt = (gCarWheelLastStepMs != 0 && stepNowMs > gCarWheelLastStepMs) ?
		(float)(stepNowMs - gCarWheelLastStepMs) * 0.001f : 0.0138f;
	gCarWheelLastStepMs = stepNowMs;

	float steeringAngle = 0.0f;
	if(left && right){
		const float chordAngle = PlanarAngle(
			positions[1]-positions[0], carRight, carUp);
		if(!gCarWheelTwoHandAngleValid ||
		   justGrabbed[0] || justGrabbed[1]){
			gCarWheelTwoHandReferenceAngle =
				WrapAngle(chordAngle-gImmersiveCarPhysicalAngle);
			gCarWheelTwoHandContinuousAngle =
				gImmersiveCarPhysicalAngle;
			gCarWheelTwoHandAngleValid = true;
		}
		steeringAngle = WrapAngle(
			chordAngle-gCarWheelTwoHandReferenceAngle);
		steeringAngle = UnwrapAngle(steeringAngle,
			gCarWheelTwoHandContinuousAngle);
		gCarWheelTwoHandContinuousAngle = steeringAngle;
		for(int hand = 0; hand < VR_HAND_COUNT; hand++){
			const float handAngle = PlanarAngle(
				positions[hand]-center, carRight, carUp);
			gCarWheelGrabReferenceAngle[hand] =
				WrapAngle(handAngle-steeringAngle);
			gCarWheelContinuousAngle[hand] = steeringAngle;
			gCarWheelAngleValid[hand] = true;
		}
	}else{
		gCarWheelTwoHandAngleValid = false;
		for(int hand = 0; hand < VR_HAND_COUNT; hand++){
			if(!gCarWheelGrabbed[hand])
				continue;
			const CVector spoke = positions[hand]-center;
			const float spokeRight = DotProduct(spoke, carRight);
			const float spokeUp = DotProduct(spoke, carUp);
			const float raw = PlanarAngle(spoke, carRight, carUp);
			float angle = gCarWheelContinuousAngle[hand];
			const bool usable =
				spokeRight*spokeRight+spokeUp*spokeUp >=
				kCarWheelMinSpoke*kCarWheelMinSpoke;
			bool reseat = !gCarWheelAngleValid[hand];
			if(usable && gCarWheelAngleValid[hand]){
				// Coming back out to the rim, or recovering from a step
				// that cannot have been made: take the reading as the new
				// reference for where the wheel already is, so the hand
				// resumes from here instead of dragging the wheel with it.
				const float measured = UnwrapAngle(WrapAngle(raw-
					gCarWheelGrabReferenceAngle[hand]), angle);
				if(!gCarWheelSpokeUsable[hand] ||
				   Abs(measured-angle) > kCarWheelMaxStep)
					reseat = true;
				else
					angle = measured;
			}else if(!usable)
				reseat = false;
			// Past the lock the wheel cannot turn any further, so let the
			// hand slip around it rather than winding up an angle that has
			// to be unwound before the wheel answers again.
			const float locked =
				clamp(angle, -kCarWheelMaxAngle, kCarWheelMaxAngle);
			if(reseat || locked != angle){
				angle = locked;
				if(usable)
					gCarWheelGrabReferenceAngle[hand] =
						WrapAngle(raw-angle);
			}
			gCarWheelSpokeUsable[hand] = usable;
			gCarWheelContinuousAngle[hand] = angle;
			gCarWheelAngleValid[hand] = true;
			steeringAngle = angle;
			break;
		}
		if(!left && !right){
			// Smooth speed-proportional caster self-centering on wheel release
			// instead of snapping back to 0 degrees in a single frame.
			steeringAngle = VrDrivingPhysics::StepSteeringSelfCenter(
				gImmersiveCarPhysicalAngle, kCarWheelMaxAngle,
				car->GetMoveSpeed().Magnitude(), wheelDt);
		}
	}

	// Dodo flight yoke pitch: fore/aft push-pull relative to neutral grab plane.
	if(car->IsRealPlane()){
		if(left || right){
			CVector carForward = car->GetForward();
			carForward.Normalise();
			const CVector yokePos = (left && right) ?
				(positions[0] + positions[1]) * 0.5f :
				(left ? positions[0] : positions[1]);
			const float forwardOffset = DotProduct(yokePos - center, carForward);
			if(!gDodoYokeNeutralValid || justGrabbed[0] || justGrabbed[1]){
				gDodoYokeNeutralForward = forwardOffset;
				gDodoYokeNeutralValid = true;
			}
			gImmersivePlanePitch = VrDrivingPhysics::ComputeDodoYokePitch(
				forwardOffset - gDodoYokeNeutralForward);
		}else{
			gDodoYokeNeutralValid = false;
			gImmersivePlanePitch *= expf(-6.0f * clamp(wheelDt, 0.0f, 0.12f));
			if(fabsf(gImmersivePlanePitch) < 0.01f)
				gImmersivePlanePitch = 0.0f;
		}
	}else{
		gDodoYokeNeutralValid = false;
		gImmersivePlanePitch = 0.0f;
	}

	const float maxSteering = kCarWheelMaxAngle;
	gImmersiveCarPhysicalAngle =
		clamp(steeringAngle, -maxSteering, maxSteering);
	float steering =
		clamp(steeringAngle/maxSteering, -1.0f, 1.0f);
	const float deadZone = 0.03f;
	if(Abs(steering) <= deadZone)
		steering = 0.0f;
	else
		steering = (steering > 0.0f ? 1.0f : -1.0f)*
			(Abs(steering)-deadZone)/(1.0f-deadZone);
	gImmersiveCarSteering = steering;
	const uint32 captured =
		(left ? 1u : 0u) | (right ? 2u : 0u);
	// Full-lock steering stop haptic bump on edge entry.
	{
		static bool wasAtFullLock = false;
		const bool atFullLock = (left || right) &&
			fabsf(gImmersiveCarPhysicalAngle) >= maxSteering * 0.985f;
		if(atFullLock && !wasAtFullLock){
			if(left) androidgame::TriggerHapticEvent(0, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.65f);
			if(right) androidgame::TriggerHapticEvent(1, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.65f);
		}
		wasAtFullLock = atFullLock;
	}
	// Vehicle collision impact haptic (HAPTIC_VEHICLE_IMPACT) driven by sudden velocity jolt.
	bool impactFiredThisFrame = false;
	{
		static CVehicle *lastImpactCar = nil;
		static CVector lastCarSpeed(0.0f, 0.0f, 0.0f);
		static uint32 lastImpactMs = 0;
		const CVector curSpeed = car->GetMoveSpeed();
		const uint32 nowMs = CTimer::GetTimeInMillisecondsNonClipped();
		if(lastImpactCar == car){
			const float deltaSpeed = (curSpeed - lastCarSpeed).Magnitude();
			if(deltaSpeed > 0.14f && nowMs - lastImpactMs >= 250u){
				lastImpactMs = nowMs;
				impactFiredThisFrame = true;
				const float scale = clamp((deltaSpeed - 0.14f) / 0.24f, 0.35f, 1.0f);
				if(left || right){
					if(left) androidgame::TriggerHapticEvent(0, VrHapticProfiles::HAPTIC_VEHICLE_IMPACT, scale);
					if(right) androidgame::TriggerHapticEvent(1, VrHapticProfiles::HAPTIC_VEHICLE_IMPACT, scale);
				}else{
					androidgame::TriggerHapticEvent(0, VrHapticProfiles::HAPTIC_VEHICLE_IMPACT, scale * 0.6f);
					androidgame::TriggerHapticEvent(1, VrHapticProfiles::HAPTIC_VEHICLE_IMPACT, scale * 0.6f);
				}
			}
		}
		lastImpactCar = car;
		lastCarSpeed = curSpeed;
	}
	// Subtle phase-continuous steering-wheel engine/road texture via XR_FB_haptic_pcm.
	if((left || right) && !impactFiredThisFrame &&
	   androidgame::IsHapticPcmSupported() && !car->IsRealPlane() && !car->IsRealHeli()){
		static uint32 lastRoadPcmMs = 0;
		static float engineRoadPhase = 0.0f;
		const uint32 nowMs = CTimer::GetTimeInMillisecondsNonClipped();
		if(nowMs - lastRoadPcmMs >= 40u){
			lastRoadPcmMs = nowMs;
			const float speedNorm = clamp(car->GetMoveSpeed().Magnitude() / 0.75f, 0.0f, 1.0f);
			const float throttle = clamp(fabsf(car->m_fGasPedal), 0.0f, 1.0f);
			const bool heavyRig = !car->bIsInWater && car->GetUp().z > 0.5f &&
				car->m_fGasPedal > 0.1f && speedNorm > 0.05f &&
				car->m_fTurnMass > 2500.0f;
			float pcm[160]; // 40 ms @ 4000 Hz
			const unsigned int n = VrHapticProfiles::SynthesizeEngineRoadPcm(
				speedNorm, throttle, heavyRig,
				VrHapticProfiles::kDefaultPcmSampleRateHz, pcm, 160u, engineRoadPhase);
			if(n > 0u){
				if(left)
					androidgame::TriggerHapticPcm(0, pcm, n, VrHapticProfiles::kDefaultPcmSampleRateHz, true);
				if(right)
					androidgame::TriggerHapticPcm(1, pcm, n, VrHapticProfiles::kDefaultPcmSampleRateHz, true);
			}
		}
	}
	UpdateCarHorn(car, center, blockedHands | captured);

	// Interactive VR cabin sandbox controls (center-console handbrake lever with
	// ratchet haptics, emergency vehicle overhead siren switch, interior door pull,
	// and live hand-grab mirror aiming).
	gCabinVisuals = QuestCabinVisuals{};
	gCabinCapturedMask = 0;
	uint32 cabinCaptured = 0;
#ifdef RW_VULKAN
	if(!car->IsRealPlane() && !car->IsRealHeli()){
		cabinCaptured |= QuestVehicleMirrors::UpdateHandGrab(
			grips, positions, poseValid, blockedHands | captured);
	}
#endif
	if(gPhysicalCabinControlsEnabled && !car->IsRealPlane() && !car->IsRealHeli() && !car->IsBoat()){
		const uint32 nowMs = CTimer::GetTimeInMillisecondsNonClipped();
		if(gLastCabinVehicle != car){
			gLastCabinVehicle = car;
			gPhysicalHandbrake.Reset();
			gOverheadSirenSwitch.Reset();
			// Brief cooldown on vehicle entry so initial hand position cannot exit immediately.
			gPhysicalDoorGrab.Reset(nowMs);
		}
		const androidgame::PadInput &padIn = androidgame::GetPadInput();
		const float triggers[VR_HAND_COUNT] = { padIn.leftTrigger, padIn.rightTrigger };
		VrSandboxImmersion::HandState hs[2]{};
		for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
			CVector pos;
			if(GetRawHandPosition(hand, &pos)){
				hs[hand].pos = { pos.x, pos.y, pos.z };
				hs[hand].grip = grips[hand];
				hs[hand].trigger = triggers[hand];
				hs[hand].valid = true;
				hs[hand].free = ((blockedHands | captured | cabinCaptured) & (1u << hand)) == 0 &&
					!IsQuestDrivingHandUnavailable(hand) &&
					!IsTrackedWeaponHeld(hand);
			}
		}
		const CVector cPos = car->GetPosition();
		const CVector cRight = car->GetRight();
		const CVector cFwd = car->GetForward();
		const CVector cUp = car->GetUp();

		// Evaluate in-car cabin gestures in vehicle-local space so pulling the
		// handbrake or door handle at high speed, in reverse, on hills, or while
		// turning never drifts with the car's world velocity.
		VrSandboxImmersion::HandState hsLocal[2]{};
		for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
			hsLocal[hand] = hs[hand];
			if(hs[hand].valid){
				const CVector rel(hs[hand].pos.x - cPos.x, hs[hand].pos.y - cPos.y, hs[hand].pos.z - cPos.z);
				hsLocal[hand].pos = {
					DotProduct(rel, cRight),
					DotProduct(rel, cFwd),
					DotProduct(rel, cUp)
				};
			}
		}

		// Compute seat- and cabin-geometry-aware local coordinates so controls sit
		// ergonomically in narrow sports cars, sedans, pickup trucks, vans, and emergency rigs.
		CVector seat(0.45f, 0.0f, 0.15f);
		if(CVehicleModelInfo *mi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(car->GetModelIndex())))
			seat = mi->GetFrontSeatPosn();
		float roofZ = seat.z + 0.78f;
		if(CColModel *col = car->GetColModel())
			roofZ = col->boundingBox.max.z;
		const CVector wheelRel = center - cPos;
		const float wheelLocalY = DotProduct(wheelRel, cFwd);
		const float wheelLocalZ = DotProduct(wheelRel, cUp);

		auto vehicleLocalToWorld = [&](const CVector &loc) -> CVector {
			return cPos + cRight * loc.x + cFwd * loc.y + cUp * loc.z;
		};

		// Optional per-vehicle cabin offsets (cm) from VehiclePlacement personal store.
		auto getCabinUserOffset = [&](const char *kx, const char *ky, const char *kz) -> CVector {
			const int modelId = car->GetModelIndex();
			const int setId = ModelSets::GetVehiclePlacementSet(modelId);
			const auto &entries = VehiclePlacement::runtime().personal.entries;
			auto it = entries.find(VehiclePlacement::section(setId, modelId));
			if(it == entries.end())
				return CVector(0.0f, 0.0f, 0.0f);
			auto getVal = [&](const char *k) -> float {
				auto f = it->second.find(k);
				return f != it->second.end() ? f->second * 0.01f : 0.0f;
			};
			return CVector(getVal(kx), getVal(ky), getVal(kz));
		};
		auto handNearLocalAnchor = [&](const VrSandboxImmersion::Vec3 &anchor, float radius) -> bool {
			for(int h = 0; h < VR_HAND_COUNT; ++h){
				if(!hsLocal[h].valid || !hsLocal[h].free) continue;
				const float dx = hsLocal[h].pos.x - anchor.x;
				const float dy = hsLocal[h].pos.y - anchor.y;
				const float dz = hsLocal[h].pos.z - anchor.z;
				if(dx*dx + dy*dy + dz*dz <= radius * radius) return true;
			}
			return false;
		};

		gCabinVisuals.active = true;
		gCabinVisuals.right = cRight;
		gCabinVisuals.forward = cFwd;
		gCabinVisuals.up = cUp;
		gCabinSyncCache.inCarVehicle = car;
		gCabinSyncCache.extVehicleRef = -1;

		// 1. Center-console handbrake lever beside driver's right hip/thigh along the console tunnel.
		const CVector hbUserOff = getCabinUserOffset("HandbrakeX", "HandbrakeY", "HandbrakeZ");
		const CVector hbLocalVec(
			clamp(-seat.x * 0.10f, -0.05f, 0.0f) + hbUserOff.x,
			clamp(seat.y + 0.14f, wheelLocalY - 0.34f, wheelLocalY - 0.12f) + hbUserOff.y,
			clamp(seat.z + 0.05f, wheelLocalZ - 0.34f, wheelLocalZ - 0.18f) + hbUserOff.z);
		const VrSandboxImmersion::Vec3 hbLocalAnchor{ hbLocalVec.x, hbLocalVec.y, hbLocalVec.z };
		const auto hb = gPhysicalHandbrake.Update(hbLocalAnchor, { 0.0f, 0.0f, 1.0f }, hsLocal, true);
		gPhysicalHandbrakeEngaged = hb.engaged;
		gCabinSyncCache.handbrakeLocal = hbLocalVec;
		gCabinVisuals.handbrakeVisible = true;
		gCabinVisuals.handbrakePos = vehicleLocalToWorld(hbLocalVec);
		gCabinVisuals.handbrakePull = hb.pullFraction;
		gCabinVisuals.handbrakeGrabbed = hb.grabbed;
		gCabinVisuals.handbrakeNear = handNearLocalAnchor(hbLocalAnchor, 0.24f);
		if(hb.grabbed && hb.grabbedHand >= 0){
			cabinCaptured |= (1u << hb.grabbedHand);
			hs[hb.grabbedHand].free = false;
			hsLocal[hb.grabbedHand].free = false;
		}
		if(hb.ratchetClick && hb.ratchetHand >= 0){
			androidgame::TriggerHapticEvent(hb.ratchetHand, VrHapticProfiles::HAPTIC_UI_CLICK, 0.85f);
		}

		// 2. Emergency vehicle overhead siren/lightbar console switch centered at roof/windshield header.
		//    Toggles car->m_bSirenOrAlarm directly on a single tap without triggering the standard horn.
		const int model = car->GetModelIndex();
		const bool hasSiren = model == MI_POLICE || model == MI_ENFORCER ||
			model == MI_FBICAR || model == MI_AMBULAN || model == MI_FIRETRUCK;
		if(hasSiren){
			const CVector sirenUserOff = getCabinUserOffset("SirenX", "SirenY", "SirenZ");
			const CVector sirenLocalVec(
				0.0f + sirenUserOff.x,
				wheelLocalY + 0.02f + sirenUserOff.y,
				clamp(Min(roofZ - 0.12f, seat.z + 0.72f),
				      wheelLocalZ + 0.26f, wheelLocalZ + 0.56f) + sirenUserOff.z);
			const VrSandboxImmersion::Vec3 sirenLocalAnchor{ sirenLocalVec.x, sirenLocalVec.y, sirenLocalVec.z };
			const auto sw = gOverheadSirenSwitch.Update(sirenLocalAnchor, hsLocal, nowMs, true);
			if(sw.toggled && sw.triggerHand >= 0){
				car->m_bSirenOrAlarm = !car->m_bSirenOrAlarm;
				androidgame::TriggerHapticEvent(sw.triggerHand, VrHapticProfiles::HAPTIC_UI_CLICK, 1.0f);
			}
			gCabinSyncCache.sirenLocal = sirenLocalVec;
			gCabinVisuals.sirenVisible = true;
			gCabinVisuals.sirenPos = vehicleLocalToWorld(sirenLocalVec);
			gCabinVisuals.sirenNear = handNearLocalAnchor(sirenLocalAnchor, 0.22f);
			gCabinVisuals.sirenOn = car->m_bSirenOrAlarm != 0;
		}

		// 3. Interior driver-side door handle anchored directly to the inner CAR_DOOR_LF mesh.
		CVector intDoorWorldPos, intDoorR, intDoorF, intDoorU;
		if(ComputeCarDoorHandleWorld(car, /*rightSide=*/false, /*interior=*/true,
		                             &intDoorWorldPos, &intDoorR, &intDoorF, &intDoorU)){
			const CVector doorUserOff = getCabinUserOffset("DoorX", "DoorY", "DoorZ");
			gCabinSyncCache.intDoorUserOffset = doorUserOff;
			const CVector doorWorld = intDoorWorldPos +
				cRight * doorUserOff.x + cFwd * doorUserOff.y + cUp * doorUserOff.z;
			const CVector doorRel = doorWorld - cPos;
			const VrSandboxImmersion::Vec3 doorLocalAnchor{
				DotProduct(doorRel, cRight),
				DotProduct(doorRel, cFwd),
				DotProduct(doorRel, cUp)
			};
			const VrSandboxImmersion::Vec3 doorOutLocal{
				DotProduct(intDoorR, cRight),
				DotProduct(intDoorR, cFwd),
				DotProduct(intDoorR, cUp)
			};
			const auto door = gPhysicalDoorGrab.UpdateInteriorExit(doorLocalAnchor, doorOutLocal, hsLocal, nowMs, true);
			gCabinSyncCache.intDoorRightSide = false;
			gCabinSyncCache.intDoorRear = false;
			gCabinVisuals.interiorDoorVisible = true;
			gCabinVisuals.interiorDoorRightSide = false;
			gCabinVisuals.interiorDoorPos = doorWorld;
			gCabinVisuals.intDoorRight = intDoorR;
			gCabinVisuals.intDoorForward = intDoorF;
			gCabinVisuals.intDoorUp = intDoorU;
			gCabinVisuals.interiorDoorNear = handNearLocalAnchor(doorLocalAnchor, 0.24f);
			gCabinVisuals.interiorDoorArmed = door.armed;
			gCabinVisuals.interiorDoorPull = door.pullFraction;
			if(door.justArmed && door.armedHand >= 0)
				androidgame::TriggerHapticEvent(door.armedHand, VrHapticProfiles::HAPTIC_UI_CLICK, 0.45f);
			if(door.armed && door.armedHand >= 0){
				cabinCaptured |= (1u << door.armedHand);
				hs[door.armedHand].free = false;
				hsLocal[door.armedHand].free = false;
			}
			if(door.triggered && door.hand >= 0){
				if(NetGameSession::IsLocalPlayerPassenger()){
					NetGameSession::RequestLeavePassengerSeat();
				}else{
					gPhysicalDoorPulseFrames = 2;
				}
				androidgame::TriggerHapticEvent(door.hand, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.9f);
			}
		}
	}else{
		gPhysicalHandbrake.Reset();
		gPhysicalHandbrakeEngaged = false;
	}
	gCabinCapturedMask = cabinCaptured;
	return captured | cabinCaptured;
}

static bool
GetMotionHeading(const androidgame::PadInput &input, float *heading)
{
	const int hand = clamp(gMotionSteeringHand, 0, VR_HAND_COUNT-1);
	const androidgame::PadInput::Pose &pose = input.aimPose[hand];
	if(!heading || !pose.valid)
		return false;
	const float x = pose.orientation[0];
	const float y = pose.orientation[1];
	const float z = pose.orientation[2];
	const float w = pose.orientation[3];
	const float forwardX = -2.0f*(x*z+w*y);
	const float forwardZ = -(1.0f-2.0f*(x*x+y*y));
	if(forwardX*forwardX+forwardZ*forwardZ < 0.01f)
		return false;
	*heading = atan2f(forwardX, -forwardZ);
	return true;
}

static void
UpdateMotionInput(const androidgame::PadInput &input, bool blocked)
{
	if(blocked || !IsMotionEnvironmentActive()){
		ResetMotionInteraction();
		return;
	}
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle ||
	   (!IsVrCarActive(vehicle) && !IsVrBikeActive(vehicle))){
		ResetMotionInteraction();
		return;
	}
	RestrictQuestVehicleWeaponsToSidearms();
	if(gMotionSteeringVehicle != vehicle){
		gMotionSteeringVehicle = vehicle;
		gMotionVehicleSteering = 0.0f;
		gMotionVehiclePhysicalAngle = 0.0f;
		gMotionSteeringReferenceValid = false;
		gMotionSteeringReferenceHeading = 0.0f;
	}
	float heading;
	if(!GetMotionHeading(input, &heading)){
		gMotionVehicleSteering = 0.0f;
		gMotionVehiclePhysicalAngle = 0.0f;
		return;
	}
	if(!gMotionSteeringReferenceValid){
		gMotionVehicleSteering = 0.0f;
		gMotionVehiclePhysicalAngle = 0.0f;
		if(input.rightTrigger < 0.15f)
			return;
		gMotionSteeringReferenceHeading = heading;
		gMotionSteeringReferenceValid = true;
	}
	const float maxAngle = DEGTORAD(90.0f);
	const float midAngle = DEGTORAD(30.0f);
	const float fineScale = 0.5f;
	float angle = clamp(-WrapAngle(
		heading-gMotionSteeringReferenceHeading),
		-maxAngle, maxAngle);
	if(Abs(angle) < DEGTORAD(3.0f))
		angle = 0.0f;
	gMotionVehiclePhysicalAngle = angle;
	const float absolute = Abs(angle);
	float steering;
	if(absolute <= midAngle)
		steering = angle/midAngle*fineScale;
	else{
		const float sign = angle >= 0.0f ? 1.0f : -1.0f;
		steering = sign*(fineScale+
			(absolute-midAngle)/(maxAngle-midAngle)*
			(1.0f-fineScale));
	}
	gMotionVehicleSteering = Abs(steering) < 0.01f ?
		0.0f : clamp(steering, -1.0f, 1.0f);
}

static bool
NormalizeQuaternion(const float input[4], float output[4])
{
	if(!input || !output)
		return false;
	const float lengthSqr = input[0]*input[0]+input[1]*input[1]+
		input[2]*input[2]+input[3]*input[3];
	if(!isfinite(lengthSqr) || lengthSqr < 0.000001f)
		return false;
	const float inverseLength = 1.0f/sqrtf(lengthSqr);
	for(int i = 0; i < 4; i++)
		output[i] = input[i]*inverseLength;
	return true;
}

static float
DotQuaternion(const float a[4], const float b[4])
{
	return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3];
}

static void
MultiplyQuaternion(const float a[4], const float b[4], float result[4])
{
	result[0] = a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1];
	result[1] = a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0];
	result[2] = a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3];
	result[3] = a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2];
}

static bool
CaptureBikeThrottleReference(const androidgame::PadInput &input)
{
	return input.gripPose[1].valid &&
		NormalizeQuaternion(input.gripPose[1].orientation,
			gBikeThrottleReferenceOrientation);
}

static bool
GetBikeThrottleTwistAngle(const androidgame::PadInput &input, float *angle)
{
	if(!angle || !input.gripPose[1].valid)
		return false;
	float current[4];
	if(!NormalizeQuaternion(input.gripPose[1].orientation, current))
		return false;
	if(DotQuaternion(gBikeThrottleReferenceOrientation, current) < 0.0f)
		for(int i = 0; i < 4; i++) current[i] = -current[i];
	const float inverseReference[4] = {
		-gBikeThrottleReferenceOrientation[0],
		-gBikeThrottleReferenceOrientation[1],
		-gBikeThrottleReferenceOrientation[2],
		 gBikeThrottleReferenceOrientation[3]
	};
	float relative[4], normalizedRelative[4];
	MultiplyQuaternion(inverseReference, current, relative);
	if(!NormalizeQuaternion(relative, normalizedRelative))
		return false;
	float twist[4] = { 0.0f, 0.0f, normalizedRelative[2],
		normalizedRelative[3] };
	float normalizedTwist[4];
	if(!NormalizeQuaternion(twist, normalizedTwist))
		return false;
	*angle = WrapAngle(2.0f*atan2f(normalizedTwist[2],
		normalizedTwist[3]));
	return isfinite(*angle);
}

static void
UpdateBikeThrottle(CBike *bike, bool rightGrabbed,
	const androidgame::PadInput &input)
{
	if(!gBikeManualThrottle || !bike || !rightGrabbed ||
	   input.rightTrigger < 0.45f){
		gImmersiveBikeThrottle = 0.0f;
		gBikeThrottleGestureActive = false;
		gBikeThrottleReferenceValid = false;
		return;
	}
	if(!gBikeThrottleGestureActive){
		gBikeThrottleReferenceValid = CaptureBikeThrottleReference(input);
		gBikeThrottleGestureActive = gBikeThrottleReferenceValid;
		gImmersiveBikeThrottle = 0.0f;
		return;
	}
	if(!gBikeThrottleReferenceValid){
		gImmersiveBikeThrottle = 0.0f;
		return;
	}
	float delta;
	if(!GetBikeThrottleTwistAngle(input, &delta)){
		gImmersiveBikeThrottle = 0.0f;
		return;
	}
	const float deadZone = DEGTORAD(1.5f);
	const float fullThrottleAngle = DEGTORAD(43.0f);
	gImmersiveBikeThrottle = delta <= deadZone ? 0.0f :
		clamp((delta-deadZone)/(fullThrottleAngle-deadZone),
			0.0f, 1.0f);
}

static void
UpdateBikeLean(CBike *bike, const androidgame::PadInput &input,
	bool left, bool right)
{
	// One-hand steering and ordinary reaching must never become a wheelie or
	// stoppie gesture. Match the PC solver: deliberate lean gestures require
	// both real hands on the bars.
	if(!bike || !left || !right){
		gImmersiveBikeLean = 0.0f;
		gBikeLeanGestureState = 0;
		for(int hand = 0; hand < VR_HAND_COUNT; hand++)
			gBikeLeanReferenceValid[hand] = false;
		return;
	}
	float heightTotal = 0.0f;
	int heightHands = 0;
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		const bool grabbed = hand == 0 ? left : right;
		if(!grabbed || !input.gripPose[hand].valid){
			gBikeLeanReferenceValid[hand] = false;
			continue;
		}
		const float currentY =
			input.gripPose[hand].position[1];
		if(!gBikeLeanReferenceValid[hand]){
			gBikeLeanReferenceTrackingY[hand] = currentY;
			gBikeLeanReferenceValid[hand] = true;
			continue;
		}
		heightTotal +=
			currentY-gBikeLeanReferenceTrackingY[hand];
		heightHands++;
	}
	if(heightHands == 0){
		gImmersiveBikeLean = 0.0f;
		gBikeLeanGestureState = 0;
		return;
	}
	BikeLeanCalibration *calibration =
		GetBikeLeanCalibration(bike->GetModelIndex());
	if(!calibration){
		gImmersiveBikeLean = 0.0f;
		gBikeLeanGestureState = 0;
		return;
	}
	const float height = heightTotal/(float)heightHands;
	const float wheelie =
		(float)calibration->wheelieHeightCm/100.0f;
	const float stand =
		(float)calibration->standHeightCm/100.0f;
	if(gBikeLeanGestureState == 0){
		if(height >= wheelie)
			gBikeLeanGestureState = -1;
		else if(height <= -stand)
			gBikeLeanGestureState = 1;
	}else if(gBikeLeanGestureState < 0){
		if(height <= Max(wheelie*0.50f, 0.025f))
			gBikeLeanGestureState = 0;
	}else if(height >= -Max(stand*0.50f, 0.025f))
		gBikeLeanGestureState = 0;
	gImmersiveBikeLean = (float)gBikeLeanGestureState;
}

static uint32
UpdateImmersiveBikeInput(const float *grips,
	const androidgame::PadInput &input, uint32 blockedHands)
{
	if(!grips || !IsImmersiveBikeActive()){
		ResetBikeInteraction();
		return 0;
	}
	CBike *bike = GetActivePlayerBike();
	if(!bike){
		ResetBikeInteraction();
		return 0;
	}
	RestrictQuestVehicleWeaponsToSidearms();
	CMatrix anchors[VR_HAND_COUNT];
	CVector positions[VR_HAND_COUNT];
	bool anchorValid[VR_HAND_COUNT] = {};
	bool poseValid[VR_HAND_COUNT] = {};
	bool justGrabbed[VR_HAND_COUNT] = {};
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		anchorValid[hand] =
			BuildBikeHandleMatrix(hand, &anchors[hand], false);
		poseValid[hand] =
			GetRawHandPosition(hand, &positions[hand]);
		gBikeHandleDistance[hand] =
			anchorValid[hand] && poseValid[hand] ?
				(positions[hand]-
				 anchors[hand].GetPosition()).Magnitude() :
				1000.0f;
		const bool unavailable =
			(blockedHands & (1u << hand)) != 0 ||
			!anchorValid[hand] || !poseValid[hand] ||
			IsQuestDrivingHandUnavailable(hand);
		const bool toggleGrip = androidgame::VrDrivingGripToggleEnabled();
		bool releasedThisFrame = false;
		if(gBikeHandleGrabbed[hand]){
			const bool releaseNow = unavailable ||
				(toggleGrip
					? (gBikeHandleDistance[hand] > 0.34f ||
					   (grips[hand] >= 0.65f && !gBikeHandleGripDown[hand]))
					: (grips[hand] <= 0.30f));
			if(releaseNow){
				gBikeHandleGrabbed[hand] = false;
				gBikeLeanReferenceValid[hand] = false;
				releasedThisFrame = true;
			}
		}
		if(!gBikeHandleGrabbed[hand] && !releasedThisFrame && !unavailable &&
		   grips[hand] >= 0.65f && !gBikeHandleGripDown[hand] &&
		   gBikeHandleDistance[hand] <= 0.17f){
			gBikeHandleGrabbed[hand] = true;
			justGrabbed[hand] = true;
			gBikeLeanReferenceValid[hand] = false;
			androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 1.0f);
		}
		if(grips[hand] <= 0.30f)
			gBikeHandleGripDown[hand] = false;
		else if(grips[hand] >= 0.65f)
			gBikeHandleGripDown[hand] = true;
	}
	const bool left =
		gBikeHandleGrabbed[0] && anchorValid[0];
	const bool right =
		gBikeHandleGrabbed[1] && anchorValid[1];
	const uint32 realHandMask =
		(left ? 1u : 0u) | (right ? 2u : 0u);
	BikeHandlePose handlePose;
	if(!BuildBikeHandlePose(bike, &handlePose)){
		ResetBikeInteraction();
		return 0;
	}
	const float maxSteering = DEGTORAD(35.0f);
	gImmersiveBikeDesiredAngle = 0.0f;
	gImmersiveBikeSteeringOverflow = 0.0f;
	float steeringAngle = 0.0f;
	if(realHandMask != 0u){
		const CVector neutral =
			anchors[1].GetPosition()-anchors[0].GetPosition();
		if(realHandMask == 3u){
			gBikeOneHandSteeringState = BikeOneHandSteeringState();
			const CVector actual = positions[1]-positions[0];
			const float neutralRight = DotProduct(neutral, handlePose.right);
			const float neutralForward = DotProduct(neutral, handlePose.forward);
			const float actualRight = DotProduct(actual, handlePose.right);
			const float actualForward = DotProduct(actual, handlePose.forward);
			const bool pointValid =
				neutralRight*neutralRight+neutralForward*neutralForward > 0.0001f &&
				actualRight*actualRight+actualForward*actualForward > 0.0001f &&
				isfinite(actual.x) && isfinite(actual.y) && isfinite(actual.z);
			float rawAngle = 0.0f;
			if(pointValid)
				rawAngle = WrapAngle(
					PlanarAngle(actual, handlePose.right, handlePose.forward)-
					PlanarAngle(neutral, handlePose.right, handlePose.forward));
			if(pointValid){
				const bool ownershipChanged =
					!gBikeSteeringChordState.valid ||
					gBikeSteeringChordState.vehicle != bike ||
					gBikeSteeringChordState.realHandMask != realHandMask ||
					justGrabbed[0] || justGrabbed[1];
				if(ownershipChanged){
					const uint32 captures =
						gBikeSteeringChordState.captureCount+1;
					gBikeSteeringChordState = ImmersiveSteeringChordState();
					gBikeSteeringChordState.vehicle = bike;
					gBikeSteeringChordState.realHandMask = realHandMask;
					gBikeSteeringChordState.captureCount = captures;
					gBikeSteeringChordState.valid = true;
					// A newly added second hand owns a new chord. Latch it to the
					// angle already applied by the one-hand solver, otherwise the
					// first two-hand frame can become an instant steering impulse.
					gBikeSteeringChordState.referenceActive = true;
					gBikeSteeringChordState.referenceAngle =
						WrapAngle(rawAngle-gImmersiveBikePhysicalAngle);
				}
				steeringAngle = gBikeSteeringChordState.referenceActive ?
					WrapAngle(rawAngle-gBikeSteeringChordState.referenceAngle) :
					rawAngle;
				const float physicalDelta = WrapAngle(
					steeringAngle-gImmersiveBikePhysicalAngle);
				const bool discontinuity = !isfinite(steeringAngle) ||
					Abs(physicalDelta) > DEGTORAD(45.0f);
				const float desiredAngle = steeringAngle;
				steeringAngle = discontinuity ? gImmersiveBikePhysicalAngle :
					clamp(desiredAngle, -maxSteering, maxSteering);
				if(discontinuity || steeringAngle != desiredAngle){
					gBikeSteeringChordState.referenceAngle =
						WrapAngle(rawAngle-steeringAngle);
					gBikeSteeringChordState.referenceActive = true;
				}
			}else{
				const uint32 captures = gBikeSteeringChordState.captureCount;
				gBikeSteeringChordState = ImmersiveSteeringChordState();
				gBikeSteeringChordState.captureCount = captures;
				gBikeSteeringChordState.rebaseOnNextValid = true;
				steeringAngle = gImmersiveBikePhysicalAngle;
			}
		}else{
			const bool ownershipChanged =
				!gBikeOneHandSteeringState.valid ||
				gBikeOneHandSteeringState.vehicle != bike ||
				gBikeOneHandSteeringState.realHandMask != realHandMask ||
				!gBikeSteeringChordState.valid ||
				gBikeSteeringChordState.vehicle != bike ||
				gBikeSteeringChordState.realHandMask != realHandMask ||
				justGrabbed[realHandMask == 1u ? 0 : 1];
			if(ownershipChanged){
				const uint32 captures = gBikeSteeringChordState.captureCount+1;
				gBikeSteeringChordState = ImmersiveSteeringChordState();
				gBikeSteeringChordState.vehicle = bike;
				gBikeSteeringChordState.realHandMask = realHandMask;
				gBikeSteeringChordState.captureCount = captures;
				gBikeSteeringChordState.valid = CaptureBikeOneHandSteering(
					bike, realHandMask, neutral, handlePose,
					gImmersiveBikePhysicalAngle, input);
				gBikeSteeringChordState.referenceActive = true;
			}
			float desiredAngle = gImmersiveBikePhysicalAngle;
			const bool pointValid = gBikeSteeringChordState.valid &&
				SolveBikeOneHandSteering(bike, realHandMask,
					&desiredAngle, input);
			steeringAngle = desiredAngle;
			gImmersiveBikeDesiredAngle = desiredAngle;
			const float physicalDelta = WrapAngle(
				desiredAngle-gImmersiveBikePhysicalAngle);
			const bool discontinuity = !pointValid || !isfinite(desiredAngle) ||
				Abs(physicalDelta) > DEGTORAD(45.0f);
			steeringAngle = discontinuity ? gImmersiveBikePhysicalAngle :
				clamp(desiredAngle, -maxSteering, maxSteering);
			gImmersiveBikeSteeringOverflow =
				WrapAngle(desiredAngle-steeringAngle);
			if(discontinuity || steeringAngle != desiredAngle){
				gBikeSteeringChordState.valid = RebaseBikeOneHandSteering(
					bike, realHandMask, steeringAngle, input);
				gBikeSteeringChordState.captureCount++;
			}
		}
		gImmersiveBikePhysicalAngle = clamp(
			steeringAngle, -maxSteering, maxSteering);
	}else{
		gBikeSteeringChordState = ImmersiveSteeringChordState();
		gBikeOneHandSteeringState = BikeOneHandSteeringState();
		gImmersiveBikePhysicalAngle = 0.0f;
	}
	float steering =
		clamp(steeringAngle/maxSteering, -1.0f, 1.0f);
	const float deadZone = 0.035f;
	if(Abs(steering) <= deadZone)
		steering = 0.0f;
	else
		steering = (steering > 0.0f ? 1.0f : -1.0f)*
			(Abs(steering)-deadZone)/(1.0f-deadZone);
	gImmersiveBikeSteering = steering;
	UpdateBikeLean(bike, input, left, right);
	UpdateBikeThrottle(bike, right, input);
	return (left ? 1u : 0u) | (right ? 2u : 0u);
}

static void
MapHornToPad(CControllerState *state)
{
	if(!state || !gImmersiveCarHornPressed)
		return;
	switch(CPad::GetPad(0)->GetMode()){
	case 1:
		state->LeftShoulder1 =
			Max(state->LeftShoulder1, (int16)255);
		break;
	case 2:
		state->RightShoulder1 =
			Max(state->RightShoulder1, (int16)255);
		break;
	default:
		state->LeftShock =
			Max(state->LeftShock, (int16)255);
		break;
	}
}

static void
MapEnterExitToPad(CControllerState *state)
{
	if(!state || gPhysicalDoorPulseFrames <= 0)
		return;
	--gPhysicalDoorPulseFrames;
	if(CPad::GetPad(0)->GetMode() == 2)
		state->LeftShoulder1 = Max(state->LeftShoulder1, (int16)255);
	else
		state->Triangle = Max(state->Triangle, (int16)255);
}

static uint32
UpdateMultiplayerPassengerDoorExit(const float *grips, CControllerState *state, uint32 blockedHands)
{
	gCabinVisuals = QuestCabinVisuals{};
	gCabinCapturedMask = 0;

	CVehicle *paxVeh = nil;
	uint8_t paxSeat = 7;
	if(!NetGameSession::GetLocalPassengerVehicleAndSeat(&paxVeh, &paxSeat) || paxVeh == nil){
		gPassengerTriangleWasDown = false;
		return 0;
	}

	// Suppress on-foot locomotion/jump/sprint while riding as a multiplayer passenger,
	// and allow pressing the standard vehicle exit button (B / Triangle) to leave cleanly.
	if(state){
		const bool triDown = state->Triangle > 0;
		const bool triRising = triDown && !gPassengerTriangleWasDown;
		gPassengerTriangleWasDown = triDown;
		state->LeftStickX = 0;
		state->LeftStickY = 0;
		state->Square = 0;
		state->Cross = 0;
		if(triDown)
			state->Triangle = 0;
		if(triRising){
			NetGameSession::RequestLeavePassengerSeat();
			return 0;
		}
	}

	if(!gPhysicalCabinControlsEnabled || blockedHands == 3u || NetGameSession::IsLocalPassengerTransitioning())
		return 0;
	CPlayerPed *player = FindPlayerPed();
	if(!player || player->DyingOrDead())
		return 0;
	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
	   CGame::playingIntro || TheCamera.m_WideScreenOn ||
	   FrontEndMenuManager.m_bGameNotLoaded)
		return 0;

	const CVector cPos = paxVeh->GetPosition();
	const CVector cRight = paxVeh->GetRight();
	const CVector cFwd = paxVeh->GetForward();
	const CVector cUp = paxVeh->GetUp();

	VrSandboxImmersion::HandState hsLocal[2]{};
	bool anyFreeHand = false;
	for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
		CVector pos;
		if(GetRawHandPosition(hand, &pos)){
			const CVector rel = pos - cPos;
			hsLocal[hand].pos = {
				DotProduct(rel, cRight),
				DotProduct(rel, cFwd),
				DotProduct(rel, cUp)
			};
			hsLocal[hand].grip = grips[hand];
			hsLocal[hand].valid = true;
			hsLocal[hand].free = (blockedHands & (1u << hand)) == 0 &&
				!IsTrackedWeaponHeld(hand) &&
				!IsHandNearHeldWeaponSupportOrBody(hand);
			if(hsLocal[hand].free)
				anyFreeHand = true;
		}
	}
	if(!anyFreeHand)
		return 0;

	const bool rightSide = (paxSeat == 1 || paxSeat == 3);
	const bool rearDoor = (paxSeat == 2 || paxSeat == 3);
	CVector intDoorWorldPos, intDoorR, intDoorF, intDoorU;
	bool haveDoor = ComputeCarDoorHandleWorld(paxVeh, rightSide, /*interior=*/true,
	                                          &intDoorWorldPos, &intDoorR, &intDoorF, &intDoorU, rearDoor);
	if(!haveDoor){
		// Fallback for open-top/doorless or ripped-off door vehicles so passenger can still grab-exit.
		haveDoor = ComputeCarDoorHandleWorld(paxVeh, rightSide, /*interior=*/false,
		                                     &intDoorWorldPos, &intDoorR, &intDoorF, &intDoorU, rearDoor);
	}
	if(!haveDoor && rearDoor){
		haveDoor = ComputeCarDoorHandleWorld(paxVeh, rightSide, /*interior=*/true,
		                                     &intDoorWorldPos, &intDoorR, &intDoorF, &intDoorU, false) ||
		           ComputeCarDoorHandleWorld(paxVeh, rightSide, /*interior=*/false,
		                                     &intDoorWorldPos, &intDoorR, &intDoorF, &intDoorU, false);
	}
	if(!haveDoor)
		return 0;

	const CVector doorRel = intDoorWorldPos - cPos;
	const VrSandboxImmersion::Vec3 doorLocalAnchor{
		DotProduct(doorRel, cRight),
		DotProduct(doorRel, cFwd),
		DotProduct(doorRel, cUp)
	};
	const float sideSign = rightSide ? -1.0f : 1.0f;
	const VrSandboxImmersion::Vec3 doorAxisLocal{
		DotProduct(intDoorR, cRight) * sideSign,
		DotProduct(intDoorR, cFwd) * sideSign,
		DotProduct(intDoorR, cUp) * sideSign
	};
	auto handNearLocalAnchor = [&](const VrSandboxImmersion::Vec3 &anchor, float r) -> bool {
		for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
			if(hsLocal[hand].valid && hsLocal[hand].free &&
			   VrSandboxImmersion::Distance(hsLocal[hand].pos, anchor) <= r)
				return true;
		}
		return false;
	};

	const uint32 nowMs = CTimer::GetTimeInMillisecondsNonClipped();
	const auto door = gPhysicalDoorGrab.UpdateInteriorExit(doorLocalAnchor, doorAxisLocal, hsLocal, nowMs, true);

	gCabinSyncCache.inCarVehicle = paxVeh;
	gCabinSyncCache.extVehicleRef = -1;
	gCabinSyncCache.intDoorUserOffset = CVector(0.0f, 0.0f, 0.0f);
	gCabinSyncCache.intDoorRightSide = rightSide;
	gCabinSyncCache.intDoorRear = rearDoor;

	gCabinVisuals.active = true;
	gCabinVisuals.right = cRight;
	gCabinVisuals.forward = cFwd;
	gCabinVisuals.up = cUp;
	gCabinVisuals.interiorDoorVisible = true;
	gCabinVisuals.interiorDoorRightSide = rightSide;
	gCabinVisuals.interiorDoorPos = intDoorWorldPos;
	gCabinVisuals.intDoorRight = intDoorR;
	gCabinVisuals.intDoorForward = intDoorF;
	gCabinVisuals.intDoorUp = intDoorU;
	gCabinVisuals.interiorDoorNear = handNearLocalAnchor(doorLocalAnchor, 0.28f);
	gCabinVisuals.interiorDoorArmed = door.armed;
	gCabinVisuals.interiorDoorPull = door.pullFraction;

	uint32 captured = 0;
	if(door.justArmed && door.armedHand >= 0)
		androidgame::TriggerHapticEvent(door.armedHand, VrHapticProfiles::HAPTIC_UI_CLICK, 0.45f);
	if(door.armed && door.armedHand >= 0)
		captured |= (1u << door.armedHand);
	for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
		if(hsLocal[hand].valid && hsLocal[hand].free &&
		   VrSandboxImmersion::Distance(hsLocal[hand].pos, doorLocalAnchor) <= VrSandboxImmersion::DoorGrabGesture::kInteriorGrabRadius &&
		   grips[hand] >= 0.45f){
			captured |= (1u << hand);
		}
	}
	if(door.triggered && door.hand >= 0){
		NetGameSession::RequestLeavePassengerSeat();
		captured |= (1u << door.hand);
		androidgame::TriggerHapticEvent(door.hand, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.9f);
	}
	gCabinCapturedMask = captured;
	return captured;
}

static uint32
UpdateOnFootDoorGrab(const float *grips, uint32 blockedHands)
{
	gCabinVisuals = QuestCabinVisuals{};
	gCabinCapturedMask = 0;
	gPassengerTriangleWasDown = false;
	if(!gPhysicalCabinControlsEnabled || FindPlayerVehicle() || NetGameSession::IsLocalPlayerPassenger() || blockedHands == 3u)
		return 0;
	CPlayerPed *player = FindPlayerPed();
	if(!player || player->DyingOrDead() || !IsQuestFirstPersonOnFoot())
		return 0;
	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
	   CGame::playingIntro || TheCamera.m_WideScreenOn ||
	   FrontEndMenuManager.m_bGameNotLoaded)
		return 0;

	VrSandboxImmersion::HandState hs[2]{};
	bool anyFreeHand = false;
	for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
		CVector pos;
		if(GetRawHandPosition(hand, &pos)){
			hs[hand].pos = { pos.x, pos.y, pos.z };
			hs[hand].grip = grips[hand];
			hs[hand].valid = true;
			hs[hand].free = (blockedHands & (1u << hand)) == 0 &&
				!IsTrackedWeaponHeld(hand) &&
				!IsHandNearHeldWeaponSupportOrBody(hand);
			if(hs[hand].free)
				anyFreeHand = true;
		}
	}
	if(!anyFreeHand)
		return 0;

	// Search by actual door-handle distance across all available doors (LF, RF, and LR/RR on 4-door cars)
	// with a generous 7.5m vehicle-center prefilter for long vehicles.
	const CVector playerPos = player->GetPosition();
	CVehicle *nearest = nil;
	float bestHandleDistSq = 2.4f * 2.4f;
	CVector bestLeftDoor, bestRightDoor;
	CVector bestLeftR, bestLeftF, bestLeftU;
	CVector bestRightR, bestRightF, bestRightU;
	bool bestLeftRear = false;
	bool bestRightRear = false;
	CVehiclePool *pool = CPools::GetVehiclePool();
	if(pool){
		for(int i = 0; i < pool->GetSize(); ++i){
			CVehicle *v = pool->GetSlot(i);
			if(!v || !v->IsCar() || v->GetStatus() == STATUS_WRECKED)
				continue;
			if((v->GetPosition() - playerPos).MagnitudeSqr() > 7.5f * 7.5f)
				continue;
			CVector lPos, lR, lF, lU, rPos, rR, rF, rU;
			if(!ComputeCarDoorHandleWorld(v, false, false, &lPos, &lR, &lF, &lU, false) ||
			   !ComputeCarDoorHandleWorld(v, true, false, &rPos, &rR, &rF, &rU, false))
				continue;
			CVector rlPos, rlR, rlF, rlU, rrPos, rrR, rrF, rrU;
			const bool hasRearLeft = ComputeCarDoorHandleWorld(v, false, false, &rlPos, &rlR, &rlF, &rlU, true);
			const bool hasRearRight = ComputeCarDoorHandleWorld(v, true, false, &rrPos, &rrR, &rrF, &rrU, true);

			// Pick closest left door (LF vs LR) and closest right door (RF vs RR) for this vehicle.
			float bestCarLeftSq = 1e9f, bestCarRightSq = 1e9f;
			bool carLeftIsRear = false, carRightIsRear = false;
			for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
				if(!hs[hand].valid || !hs[hand].free) continue;
				const CVector hp(hs[hand].pos.x, hs[hand].pos.y, hs[hand].pos.z);
				const float dLF = (hp - lPos).MagnitudeSqr();
				if(dLF < bestCarLeftSq){ bestCarLeftSq = dLF; carLeftIsRear = false; }
				if(hasRearLeft){
					const float dLR = (hp - rlPos).MagnitudeSqr();
					if(dLR < bestCarLeftSq){ bestCarLeftSq = dLR; carLeftIsRear = true; }
				}
				const float dRF = (hp - rPos).MagnitudeSqr();
				if(dRF < bestCarRightSq){ bestCarRightSq = dRF; carRightIsRear = false; }
				if(hasRearRight){
					const float dRR = (hp - rrPos).MagnitudeSqr();
					if(dRR < bestCarRightSq){ bestCarRightSq = dRR; carRightIsRear = true; }
				}
			}
			const float dSq = Min(bestCarLeftSq, bestCarRightSq);
			if(dSq < bestHandleDistSq){
				bestHandleDistSq = dSq;
				nearest = v;
				bestLeftRear = carLeftIsRear;
				bestRightRear = carRightIsRear;
				if(carLeftIsRear){
					bestLeftDoor = rlPos; bestLeftR = rlR; bestLeftF = rlF; bestLeftU = rlU;
				}else{
					bestLeftDoor = lPos; bestLeftR = lR; bestLeftF = lF; bestLeftU = lU;
				}
				if(carRightIsRear){
					bestRightDoor = rrPos; bestRightR = rrR; bestRightF = rrF; bestRightU = rrU;
				}else{
					bestRightDoor = rPos; bestRightR = rR; bestRightF = rF; bestRightU = rU;
				}
			}
		}
	}
	if(!nearest)
		return 0;

	const CVector carRight = nearest->GetRight();
	const uint32 nowMs = CTimer::GetTimeInMillisecondsNonClipped();
	const auto door = gPhysicalDoorGrab.UpdateExteriorEnter(
		{ bestLeftDoor.x, bestLeftDoor.y, bestLeftDoor.z },
		{ bestRightDoor.x, bestRightDoor.y, bestRightDoor.z },
		{ carRight.x, carRight.y, carRight.z }, hs, nowMs, true);

	uint32 captured = 0;
	if(door.justArmed && door.armedHand >= 0)
		androidgame::TriggerHapticEvent(door.armedHand, VrHapticProfiles::HAPTIC_UI_CLICK, 0.45f);
	if(door.armed && door.armedHand >= 0)
		captured |= (1u << door.armedHand);

	float bestD = 1000.0f;
	bool pickRight = false;
	for(int hand = 0; hand < VR_HAND_COUNT; ++hand){
		if(!hs[hand].valid || !hs[hand].free) continue;
		const CVector hp(hs[hand].pos.x, hs[hand].pos.y, hs[hand].pos.z);
		const float dL = (hp - bestLeftDoor).Magnitude();
		const float dR = (hp - bestRightDoor).Magnitude();
		const float d = dL < dR ? dL : dR;
		if(d < bestD){
			bestD = d;
			pickRight = dR < dL;
		}
		// Prevent holsters or world-grab from stealing a grip pressed right on the door handle.
		if(d <= VrSandboxImmersion::DoorGrabGesture::kExteriorGrabRadius && grips[hand] >= 0.45f)
			captured |= (1u << hand);
	}
	const bool pickRear = pickRight ? bestRightRear : bestLeftRear;
	if(bestD <= VrSandboxImmersion::DoorGrabGesture::kExteriorGrabRadius || door.armed){
		gCabinSyncCache.inCarVehicle = nil;
		gCabinSyncCache.extVehicleRef = CPools::GetVehicleRef(nearest);
		gCabinSyncCache.extDoorRear = pickRear;
		gCabinVisuals.active = true;
		gCabinVisuals.exteriorDoorVisible = true;
		gCabinVisuals.exteriorDoorNear = true;
		gCabinVisuals.exteriorDoorArmed = door.armed;
		gCabinVisuals.exteriorDoorRightSide = pickRight;
		gCabinVisuals.exteriorDoorRear = pickRear;
		gCabinVisuals.exteriorDoorPull = door.pullFraction;
		gCabinVisuals.exteriorDoorPos = pickRight ? bestRightDoor : bestLeftDoor;
		gCabinVisuals.extRight = pickRight ? bestRightR : bestLeftR;
		gCabinVisuals.extForward = pickRight ? bestRightF : bestLeftF;
		gCabinVisuals.extUp = pickRight ? bestRightU : bestLeftU;
	}
	if(door.triggered && door.hand >= 0){
		const bool interceptedForPassenger =
			NetGameSession::IsActive() &&
			NetGameSession::OnExteriorDoorGrabTriggered(nearest, pickRight, pickRear);
		if(!interceptedForPassenger)
			gPhysicalDoorPulseFrames = 2;
		captured |= (1u << door.hand);
		androidgame::TriggerHapticEvent(door.hand, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.9f);
	}
	gCabinCapturedMask = captured;
	return captured;
}

static void
MapHandbrakeToPad(CControllerState *state, bool pressed)
{
	if(!state || !pressed)
		return;
	switch(CPad::GetPad(0)->GetMode()){
	case 2:
		state->Triangle = Max(state->Triangle, (int16)255);
		break;
	case 3:
		state->LeftShoulder1 = Max(state->LeftShoulder1, (int16)255);
		break;
	default:
		state->RightShoulder1 = Max(state->RightShoulder1, (int16)255);
		break;
	}
}

static void
MapButtonDriveBy(CControllerState *state,
	const androidgame::PadInput &input, bool blocked)
{
	gButtonDriveByVehicle = nil;
	gButtonDriveByDirection = -1;
	CVehicle *vehicle = FindPlayerVehicle();
	if(!state || blocked || !vehicle ||
	   vehicle->pDriver != FindPlayerPed() ||
	   vehicle->IsRealHeli() || vehicle->IsRealPlane())
		return;
	// Pad mode 3 uses R1 for firing; the raw right grip must not fire on its own.
	if(CPad::GetPad(0)->GetMode() == 3)
		state->RightShoulder1 = 0;
	const bool left = input.leftGrip >= 0.55f;
	const bool rightGrip = input.rightGrip >= 0.55f;
	const bool thirdPersonCar = vehicle->IsCar() && IsQuestVehicleThirdPerson();
	if(thirdPersonCar){
		// The chase camera reads both look buttons for its rear view.
		if(left)
			state->LeftShoulder2 = 255;
		if(rightGrip)
			state->RightShoulder2 = 255;
	}
	// Native vehicle weapons (Rhino tank cannon, Firetruck water cannon,
	// Predator boat guns): support VR aiming via free dominant hand or HMD look
	// and allow firing via button B or free dominant-hand trigger.
	if(vehicle->GetModelIndex() == MI_PREDATOR ||
	   vehicle->GetModelIndex() == MI_RHINO ||
	   vehicle->GetModelIndex() == MI_FIRETRUCK){
		const int domHand = androidgame::VrSouthpawEnabled() ? 0 : 1;
		const float domTrigger = domHand == 0 ? input.leftTrigger : input.rightTrigger;
		const bool domFree = IsVrDrivingActive() && !gCarWheelGrabbed[domHand] &&
			!IsTrackedWeaponHeld(domHand) && !QuestPda::Interacting() && !QuestRadio::Interacting();
		const bool wantFire = input.b || (domFree && domTrigger >= 0.60f);
		if(IsVrDrivingActive() && !IsQuestVehicleThirdPerson()){
			CVector aimDir = TheCamera.GetForward();
			if(domFree && input.aimPose[domHand].valid){
				float r[3], u[3], f[3], o[3];
				if(rw::vulkan::playPoseToFirstPersonWorld(
				   input.aimPose[domHand].position, input.aimPose[domHand].orientation,
				   r, u, f, o)){
					aimDir = CVector(f[0], f[1], f[2]);
				}
			}
			const float localR = DotProduct(aimDir, vehicle->GetRight());
			const float localF = DotProduct(aimDir, vehicle->GetForward());
			const float localU = DotProduct(aimDir, vehicle->GetUp());
			float targetYawRight = 0.0f, targetPitch = 0.0f;
			if(VrDrivingPhysics::ComputeTurretAimAngles(localR, localF, localU,
			                                            targetYawRight, targetPitch)){
				if(vehicle->GetModelIndex() == MI_RHINO && vehicle->IsCar()){
					CAutomobile *tank = static_cast<CAutomobile *>(vehicle);
					// Tank turret angle m_fCarGunLR is CCW (+left) in [0, TWOPI].
					const float targetLR = -targetYawRight;
					const float err = VrDrivingPhysics::WrapAnglePi(targetLR - tank->m_fCarGunLR);
					if(fabsf(err) > 0.03f){
						// TankControl integrates: m_fCarGunLR -= GetCarGunLeftRight() * 0.00015f * dt
						const float stick = clamp(-err * 240.0f, -128.0f, 127.0f);
						state->RightStickX = (int16)stick;
					}
				}else if(vehicle->GetModelIndex() == MI_FIRETRUCK && vehicle->IsCar()){
					CAutomobile *truck = static_cast<CAutomobile *>(vehicle);
					const float errLR = VrDrivingPhysics::WrapAnglePi(targetYawRight - truck->m_fCarGunLR);
					if(fabsf(errLR) > 0.03f)
						state->RightStickX = (int16)clamp(errLR * 220.0f, -128.0f, 127.0f);
					const float clampedPitch = clamp(targetPitch, 0.05f, 0.30f);
					const float errUD = clampedPitch - truck->m_fCarGunUD;
					if(fabsf(errUD) > 0.015f)
						state->RightStickY = (int16)clamp(errUD * 520.0f, -128.0f, 127.0f);
				}
			}
		}
		if(wantFire){
			if(CPad::GetPad(0)->GetMode() == 3)
				state->RightShoulder1 = 255;
			else
				state->Circle = 255;
		}
		return;
	}
	if(!input.b || (IsVrDrivingActive() &&
	    (IsTrackedWeaponHeld(0) || IsTrackedWeaponHeld(1))))
		return;
	const bool effectiveDefault =
		GetDrivingTypeForVehicle(vehicle) == VR_DRIVING_DEFAULT ||
		IsQuestVehicleThirdPerson();
	// Both grips select the driver's window. In Default, a lone right grip
	// can select the passenger window.
	const bool right = !left && effectiveDefault && rightGrip;
	if(!left && !right && (!gVehicleForwardFireEnabled || !effectiveDefault ||
	    (!vehicle->IsCar() && !vehicle->IsBike()))){
		state->Circle = 0;
		return;
	}
	gButtonDriveByVehicle = vehicle;
	gButtonDriveByDirection = left ? 1 : right ? 2 : 0;
	// Grips select the shot, including partially held grips on the other
	// controller. They must not also apply the handbrake or horn.
	state->LeftShoulder1 = 0;
	state->RightShoulder1 = 0;
	if(!thirdPersonCar){
		state->LeftShoulder2 = left ? 255 : 0;
		state->RightShoulder2 = right ? 255 : 0;
	}
	if(CPad::GetPad(0)->GetMode() == 3)
		state->RightShoulder1 = 255;
	else
		state->Circle = 255;
}

} // namespace

uint32
UpdateQuestDrivingInput(CControllerState *state, bool blocked)
{
	if(!state)
		return 0;
	LoadDrivingSettings();
	const androidgame::PadInput &input = androidgame::GetPadInput();
	CVehicle *vehicle = FindPlayerVehicle();

	QuestPda::Update(blocked);
	const bool pdaInteracting = QuestPda::Interacting();
	const uint32 pdaHands = QuestPda::InteractingHands();
	QuestRadio::SetBlockedHands(pdaHands);
	gVrRadioChangeJustPressed = QuestRadio::Update(blocked);
	const bool radioInteracting = QuestRadio::Interacting();
	const uint32 radioHands = QuestRadio::InteractingHands();
	if(vehicle && !blocked){
		// X is a dedicated radio edge in VR. Preserve L2 brake/reverse, but
		// remove CapturePad's face-X contribution to Square. A is the dedicated
		// VR handbrake; acceleration remains on R2, so remove its legacy Cross
		// contribution too. CapturePad already
		// cleared every game input while the VR menu owns the controllers, so
		// never reconstruct L2 from the raw state in that case.
		state->Square = (int16)(clamp(
			input.leftTrigger, 0.0f, 1.0f)*255.0f);
		state->Cross = (int16)(clamp(
			input.rightTrigger, 0.0f, 1.0f)*255.0f);
	}
	const float grips[VR_HAND_COUNT] = {
		input.leftGrip, input.rightGrip
	};
	const uint32 blockedHands = blocked ? 3u : (radioHands | pdaHands);
	uint32 captured = UpdateImmersiveBikeInput(
		grips, input, blockedHands);
	captured |= UpdateImmersiveCarInput(grips, blockedHands);
	if(!vehicle){
		gLastCabinVehicle = nil;
		gPhysicalHandbrake.Reset();
		gPhysicalHandbrakeEngaged = false;
		if(blocked)
			gPhysicalDoorPulseFrames = 0;
		else if(NetGameSession::IsLocalPlayerPassenger())
			captured |= UpdateMultiplayerPassengerDoorExit(grips, state, blockedHands | captured);
		else
			captured |= UpdateOnFootDoorGrab(grips, blockedHands | captured);
	}
	UpdateMotionInput(input, blocked || radioInteracting || pdaInteracting);

	if(IsVrCarActive()){
		// Car grips belong to the virtual wheel/horn system, even while the
		// hands are approaching it. Never leak them into classic radio actions.
		state->LeftShoulder1 = 0;
		state->RightShoulder1 = 0;
		if(vehicle && vehicle->IsRealPlane() && !blocked &&
		   ((captured & 3u) != 0 || fabsf(gImmersivePlanePitch) > 0.01f)){
			state->LeftStickY = (int16)clamp((int)(gImmersivePlanePitch * 128.0f), -128, 127);
		}
	}else{
		// A hand on the bars is steering and a hand holding a sidearm is
		// holding a sidearm; neither is the player reaching for R1. Only
		// the grabbed hand used to be cleared, so a drawn weapon left its
		// grip on R1 -- the handbrake in the shipped pad modes -- and the
		// rider pulled the throttle against a locked wheel.
		const bool bike = IsVrBikeActive();
		for(int hand = 0; hand < VR_HAND_COUNT; hand++){
			if((captured & (1u << hand)) == 0 &&
			   !(bike && IsQuestDrivingHandUnavailable(hand)))
				continue;
			if(hand == 0)
				state->LeftShoulder1 = 0;
			else
				state->RightShoulder1 = 0;
		}
	}
	MapHornToPad(state);
	if(vehicle)
		MapEnterExitToPad(state);
	return captured | radioHands | pdaHands;
}

void
ApplyQuestPhysicalDoorPulseToPad(CControllerState *state)
{
	MapEnterExitToPad(state);
}

void
ApplyQuestVehicleButtonInput(CControllerState *state, bool blocked)
{
	const androidgame::PadInput &input = androidgame::GetPadInput();
	MapButtonDriveBy(state, input, blocked || QuestRadio::Interacting() || QuestPda::Interacting());
	// The explicit handbrake and physical console handbrake lever remain available while firing.
	MapHandbrakeToPad(state, FindPlayerVehicle() && !blocked && (input.a || gPhysicalHandbrakeEngaged));
	QuestRadio::SuppressDriving(state);
	if(FindPlayerVehicle() && QuestPda::Interacting() && !QuestPda::IsHeldInHand() && state) {
		// Suppress vehicle pedals/steering only while actively tapping/aiming a floating PDA in a car;
		// never block looking around or on-foot movement/turning.
		state->Cross = 0;
		state->Square = 0;
		state->LeftStickX = 0;
		state->LeftStickY = 0;
	}
}

void
ResetQuestDrivingInteraction()
{
	gButtonDriveByVehicle = nil;
	gButtonDriveByDirection = -1;
	ResetBikeInteraction();
	ResetCarInteraction();
	ResetMotionInteraction();
	gVrRadioChangeJustPressed = false;
}

void
UpdateImmersiveCarModelSteeringWheel(CVehicle *vehicle)
{
	UpdateImmersiveCarModelSteeringWheelInternal(vehicle);
}

bool IsImmersiveDrivingActive() { return IsVrDrivingActive(); }

float
QuestBikeVisualLeanScale(CVehicle *vehicle)
{
	LoadDrivingSettings();
	if(!vehicle || !vehicle->IsBike() || !IsVrBikeActive((CBike*)vehicle))
		return 1.0f;
	return (float)gBikeVisualLeanPercent/100.0f;
}

bool
IsQuestBikeViewFollowingTilt()
{
	LoadDrivingSettings();
	return gBikeViewFollowsTilt != 0;
}

void
ToggleQuestBikeViewFollowsTilt()
{
	LoadDrivingSettings();
	gBikeViewFollowsTilt = gBikeViewFollowsTilt ? 0 : 1;
	SaveSetting("BikeViewFollowsTilt", gBikeViewFollowsTilt);
}

bool
CanQuestBikeRiderBeThrown()
{
	LoadDrivingSettings();
	return gBikeRiderCanBeThrown != 0;
}

void
ToggleQuestBikeRiderCanBeThrown()
{
	LoadDrivingSettings();
	gBikeRiderCanBeThrown = gBikeRiderCanBeThrown ? 0 : 1;
	SaveSetting("BikeRiderCanBeThrown", gBikeRiderCanBeThrown);
}

int
GetQuestBikeVisualLeanPercent()
{
	LoadDrivingSettings();
	return gBikeVisualLeanPercent;
}

void
AdjustQuestBikeVisualLeanPercent(int direction)
{
	LoadDrivingSettings();
	gBikeVisualLeanPercent = clamp(gBikeVisualLeanPercent+
		(direction < 0 ? -5 : 5), 25, 100);
	SaveSetting("BikeVisualLeanPercent", gBikeVisualLeanPercent);
}

bool
IsQuestBikeManualThrottle()
{
	LoadDrivingSettings();
	return gBikeManualThrottle != 0;
}

void
ToggleQuestBikeManualThrottle()
{
	LoadDrivingSettings();
	gBikeManualThrottle = gBikeManualThrottle ? 0 : 1;
	SaveSetting("ImmersiveBikeManualThrottle", gBikeManualThrottle);
}

bool
IsQuestCarDrivingDefault()
{
	LoadDrivingSettings();
	return gCarDrivingType == VR_DRIVING_DEFAULT;
}

bool
IsQuestBikeDrivingDefault()
{
	LoadDrivingSettings();
	return gBikeDrivingType == VR_DRIVING_DEFAULT;
}

// In a vehicle the immersive HUD is dashboard instrumentation, not a sticker
// on a controller. The anchor is the neutral control centre carrying the
// vehicle's own basis, with physical steering deliberately left out, so the
// panels neither swing with the hands nor turn with the wheel.
bool
IsQuestVehicleHudActive()
{
	CVehicle *vehicle = FindPlayerVehicle();
	return IsFirstPersonDrivingEnvironmentActive(vehicle) &&
		(GetActivePlayerCar() || IsVrBikeActive(vehicle));
}

bool
GetQuestVehicleHudAnchor(CMatrix *matrix)
{
	if(!matrix || !IsQuestVehicleHudActive())
		return false;
	CVehicle *vehicle = FindPlayerVehicle();
	if(vehicle->IsBike()){
		BikeHandlePose pose;
		if(!BuildBikeHandlePose((CBike*)vehicle, &pose))
			return false;
		CMatrix left, right;
		if(BuildBikeHandleMatrix(0, &left, false) &&
		   BuildBikeHandleMatrix(1, &right, false))
			pose.center =
				(left.GetPosition()+right.GetPosition())*0.5f;
		matrix->SetUnity();
		matrix->GetRight() = pose.right;
		matrix->GetUp() = pose.up;
		matrix->GetForward() = pose.forward;
		matrix->GetPosition() = pose.center;
		return true;
	}
	CarWheelPose pose;
	if(!BuildCarWheelPose(vehicle, &pose))
		return false;
	matrix->SetUnity();
	matrix->GetPosition() = pose.center;
	matrix->GetRight() = pose.right;
	matrix->GetForward() = pose.normal;
	matrix->GetUp() = CrossProduct(pose.right, pose.normal);
	matrix->GetRight().Normalise();
	matrix->GetUp().Normalise();
	matrix->GetForward().Normalise();
	// A fixed dashboard is authored in vehicle space; linked dashboards retain
	// the neutral wheel basis and never receive physical steering rotation.
	const int model=vehicle->GetModelIndex();
	VehiclePlacement::DashboardSpec v=VehiclePlacement::resolveDashboard(VehiclePlacement::runtime(),PlacementSet(model),model);
	VehiclePlacement::Basis b;
	if(v.followWheel){
		CVector delta=matrix->GetPosition()-vehicle->GetPosition();
		b.position=VehiclePlacement::Vec(DotProduct(delta,vehicle->GetRight()),DotProduct(delta,vehicle->GetForward()),DotProduct(delta,vehicle->GetUp()));
		b.right=VehiclePlacement::Vec(DotProduct(matrix->GetRight(),vehicle->GetRight()),DotProduct(matrix->GetRight(),vehicle->GetForward()),DotProduct(matrix->GetRight(),vehicle->GetUp()));
		b.forward=VehiclePlacement::Vec(DotProduct(matrix->GetForward(),vehicle->GetRight()),DotProduct(matrix->GetForward(),vehicle->GetForward()),DotProduct(matrix->GetForward(),vehicle->GetUp()));
		b.up=VehiclePlacement::cross(b.right,b.forward);
	}
	b=VehiclePlacement::dashboard(b,v);
	matrix->GetPosition()=vehicle->GetPosition()+Multiply3x3(vehicle->GetMatrix(),CVector(b.position.x,b.position.y,b.position.z));
	matrix->GetRight()=Multiply3x3(vehicle->GetMatrix(),CVector(b.right.x,b.right.y,b.right.z));
	matrix->GetForward()=Multiply3x3(vehicle->GetMatrix(),CVector(b.forward.x,b.forward.y,b.forward.z));
	matrix->GetUp()=Multiply3x3(vehicle->GetMatrix(),CVector(b.up.x,b.up.y,b.up.z));
	return true;
}
bool IsImmersiveCarDrivingActive() { return IsImmersiveCarActive(); }
bool IsVehicleMirrorDrivingActive(CVehicle *vehicle) { return IsFirstPersonDrivingEnvironmentActive(vehicle); }
bool IsImmersiveBikeDrivingActive() { return IsImmersiveBikeActive(); }
bool IsVrCarDrivingActive() { return IsVrCarActive(); }
bool IsVrBikeDrivingActive() { return IsVrBikeActive(); }

int
GetQuestVehicleButtonFireDirection(CVehicle *vehicle)
{
	return vehicle && vehicle == gButtonDriveByVehicle ?
		gButtonDriveByDirection : -1;
}

bool
IsQuestVehicleForwardFireEnabled()
{
	LoadDrivingSettings();
	return gVehicleForwardFireEnabled;
}

void
SetQuestVehicleForwardFireEnabled(bool enabled)
{
	LoadDrivingSettings();
	gVehicleForwardFireEnabled = enabled;
	SaveSetting("DefaultVehicleForwardFire", enabled ? 1 : 0);
}

bool
IsVrRadioControlActive()
{
	// VrHands controls only whether the hand meshes are drawn. Controller
	// tracking and vehicle input stay active when a player hides those meshes.
	return gVrFirstPersonActive && FindPlayerVehicle() != nil;
}

bool
ConsumeVrRadioChange()
{
	if(!IsVrRadioControlActive()){
		gVrRadioChangeJustPressed = false;
		return false;
	}
	const bool pressed = gVrRadioChangeJustPressed;
	gVrRadioChangeJustPressed = false;
	return pressed;
}

bool
GetImmersiveCarSteering(CVehicle *car, float *steering)
{
	if(!steering)
		return false;
	if(IsImmersiveCarActive(car)){
		*steering = gImmersiveCarSteering;
		return true;
	}
	if(IsMotionEnvironmentActive() && IsVrCarActive(car)){
		*steering = gMotionVehicleSteering;
		return true;
	}
	return false;
}

bool
GetImmersivePlanePitch(CVehicle *vehicle, float *pitch)
{
	if(!pitch || !vehicle || !vehicle->IsRealPlane())
		return false;
	if(IsImmersiveCarActive(vehicle)){
		*pitch = gImmersivePlanePitch;
		return true;
	}
	return false;
}

void
SetQuestPhysicalDrivingEnabled(bool enabled)
{
	LoadDrivingSettings();
	const int target = enabled ? VR_DRIVING_IMMERSIVE : VR_DRIVING_DEFAULT;
	if(gCarDrivingType != target){
		gCarDrivingType = target;
		SaveSetting("CarDrivingType", gCarDrivingType);
		ResetQuestDrivingInteraction();
	}
}

bool
GetImmersiveBikeSteering(CVehicle *bike, float *steering)
{
	if(!steering)
		return false;
	if(IsImmersiveBikeActive(bike)){
		*steering = gImmersiveBikeSteering;
		return true;
	}
	if(IsMotionEnvironmentActive() && IsVrBikeActive(bike)){
		*steering = gMotionVehicleSteering;
		return true;
	}
	return false;
}

// The angle the rider has actually turned the bars through. The fork carries
// the front wheel angle, which is a couple of degrees; this is the one his
// hands are holding.
bool
GetQuestBikeVisualSteerAngle(CVehicle *bike, float *angle)
{
	if(!angle || !IsImmersiveBikeActive(bike))
		return false;
	if(!isfinite(gImmersiveBikePhysicalAngle) ||
	   Abs(gImmersiveBikePhysicalAngle) < 0.00001f)
		return false;
	*angle = gImmersiveBikePhysicalAngle;
	return true;
}

bool
GetImmersiveBikeThrottle(CVehicle *bike, float *throttle)
{
	// Refusing here hands the bike back to the pad accelerator in Bike.cpp,
	// which is the whole point of the option being off.
	if(!throttle || !gBikeManualThrottle || !IsImmersiveBikeActive(bike))
		return false;
	*throttle = gImmersiveBikeThrottle;
	return true;
}

bool
GetImmersiveBikeLean(CVehicle *bike, float *lean)
{
	if(!lean || !IsImmersiveBikeActive(bike))
		return false;
	*lean = gImmersiveBikeLean;
	return true;
}

bool
GetImmersiveBikeHandleMatrix(int hand, CMatrix *matrix)
{
	return BuildBikeHandleMatrix(hand, matrix, true);
}

bool
IsImmersiveBikeHandleGrabbed(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT &&
		IsImmersiveBikeActive() && gBikeHandleGrabbed[hand];
}

// The highlight is an instruction, not decoration: players who do not know
// the bars have to be taken hold of never find out otherwise. It goes out
// for the hand that has taken hold, so a rider who knows sees nothing.
// Calibration keeps both lit, since that is what is being aimed at.
bool
ShouldRenderImmersiveBikeHandleMarker(int hand)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || !IsImmersiveBikeActive())
		return false;
	if(gCalibrationPreview)
		return true;
	return gHandleHighlights[VR_VEHICLE_KIND_BIKE] &&
		!gBikeHandleGrabbed[hand];
}

bool
GetImmersiveSteeringHandleMatrix(int hand, CMatrix *matrix)
{
	if(IsVrCarActive())
		return BuildCarWheelMatrix(hand, matrix, true);
	return BuildBikeHandleMatrix(hand, matrix, true);
}

bool
GetQuestVehicleHandSteerRotation(int hand, CVector *axis, float *angle)
{
	if(!axis || !angle || hand < 0 || hand >= VR_HAND_COUNT ||
	   !IsImmersiveSteeringHandleGrabbed(hand))
		return false;

	if(IsImmersiveCarActive()){
		CMatrix handle;
		if(!BuildCarWheelMatrix(hand, &handle, true))
			return false;
		*axis = handle.GetForward();
		if(axis->MagnitudeSqr() < 0.0001f)
			return false;
		axis->Normalise();

		// BuildCarWheelMatrix applies -gImmersiveCarPhysicalAngle around
		// the wheel normal. Return exactly that rotation and nothing else.
		*angle = -gImmersiveCarPhysicalAngle;
		return isfinite(*angle);
	}

	if(IsImmersiveBikeActive()){
		CBike *bike = GetActivePlayerBike();
		BikeHandlePose pose;
		if(!bike || !BuildBikeHandlePose(bike, &pose))
			return false;
		*axis = pose.up;
		if(axis->MagnitudeSqr() < 0.0001f)
			return false;
		axis->Normalise();

		// The bike handle solver applies the physical bar angle around pose.up.
		*angle = gImmersiveBikePhysicalAngle;
		return isfinite(*angle);
	}

	return false;
}

bool
IsImmersiveSteeringHandleGrabbed(int hand)
{
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return false;
	if(IsImmersiveCarActive())
		return gCarWheelGrabbed[hand];
	return IsImmersiveBikeHandleGrabbed(hand);
}

bool
ShouldRenderImmersiveSteeringHandleMarker(int hand)
{
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return false;
	if(IsImmersiveCarActive()){
		if(gCalibrationPreview)
			return true;
		return gHandleHighlights[VehicleKindFor(GetActivePlayerCar())] &&
			!gCarWheelGrabbed[hand];
	}
	return ShouldRenderImmersiveBikeHandleMarker(hand);
}

bool
IsImmersiveBikeSidearm(int weaponType)
{
	return IsImmersiveVehicleSidearm(weaponType);
}

bool
IsImmersiveVehicleSidearm(int weaponType)
{
	switch(weaponType){
	case WEAPONTYPE_COLT45:
	case WEAPONTYPE_UZI:
		return true;
	default:
		return false;
	}
}

static const char *
DrivingTypeName(int type)
{
	switch(type){
	case VR_DRIVING_IMMERSIVE: return "IMMERSIVE";
	case VR_DRIVING_MOTION: return "MOTION";
	default: return "DEFAULT";
	}
}

const char *
GetQuestCarDrivingTypeName()
{
	LoadDrivingSettings();
	return DrivingTypeName(gCarDrivingType);
}

const char *
GetQuestBoatDrivingTypeName()
{
	LoadDrivingSettings();
	return DrivingTypeName(gBoatDrivingType);
}

int
GetQuestVehicleKind()
{
	LoadDrivingSettings();
	return gVehicleKindEdit;
}

const char *
GetQuestVehicleKindName()
{
	LoadDrivingSettings();
	switch(gVehicleKindEdit){
	case VR_VEHICLE_KIND_BIKE: return "BIKES";
	case VR_VEHICLE_KIND_BOAT: return "BOATS";
	}
	return "CARS";
}

void
CycleQuestVehicleKind(int direction)
{
	LoadDrivingSettings();
	gVehicleKindEdit = (gVehicleKindEdit+VR_VEHICLE_KIND_COUNT+
		(direction < 0 ? -1 : 1)) % VR_VEHICLE_KIND_COUNT;
}

// The driving type, third person switch and calibration all follow the
// kind the page is showing rather than the vehicle underfoot: a player
// sets bikes up while standing in the street.
const char *
GetQuestVehicleKindDrivingTypeName()
{
	LoadDrivingSettings();
	switch(gVehicleKindEdit){
	case VR_VEHICLE_KIND_BIKE: return DrivingTypeName(gBikeDrivingType);
	case VR_VEHICLE_KIND_BOAT: return DrivingTypeName(gBoatDrivingType);
	}
	return DrivingTypeName(gCarDrivingType);
}

void
CycleQuestVehicleKindDrivingType(int direction)
{
	LoadDrivingSettings();
	switch(gVehicleKindEdit){
	case VR_VEHICLE_KIND_BIKE: CycleQuestBikeDrivingType(direction); break;
	case VR_VEHICLE_KIND_BOAT: CycleQuestBoatDrivingType(direction); break;
	default: CycleQuestCarDrivingType(direction); break;
	}
}

bool
IsQuestVehicleKindDrivingDefault()
{
	LoadDrivingSettings();
	switch(gVehicleKindEdit){
	case VR_VEHICLE_KIND_BIKE: return gBikeDrivingType == VR_DRIVING_DEFAULT;
	case VR_VEHICLE_KIND_BOAT: return gBoatDrivingType == VR_DRIVING_DEFAULT;
	}
	return gCarDrivingType == VR_DRIVING_DEFAULT;
}

bool
IsQuestVehicleKindThirdPerson()
{
	LoadDrivingSettings();
	return gVehicleThirdPerson[gVehicleKindEdit];
}

bool
IsQuestBoatDrivingDefault()
{
	LoadDrivingSettings();
	return gBoatDrivingType == VR_DRIVING_DEFAULT;
}

void
CycleQuestBoatDrivingType(int direction)
{
	LoadDrivingSettings();
	gBoatDrivingType =
		(gBoatDrivingType+VR_DRIVING_TYPE_COUNT+
		 (direction < 0 ? -1 : 1)) % VR_DRIVING_TYPE_COUNT;
	SaveSetting("BoatDrivingType", gBoatDrivingType);
}

const char *
GetQuestBikeDrivingTypeName()
{
	LoadDrivingSettings();
	return DrivingTypeName(gBikeDrivingType);
}

void
CycleQuestCarDrivingType(int direction)
{
	LoadDrivingSettings();
	gCarDrivingType =
		(gCarDrivingType+VR_DRIVING_TYPE_COUNT+
		 (direction < 0 ? -1 : 1)) % VR_DRIVING_TYPE_COUNT;
	SaveSetting("CarDrivingType", gCarDrivingType);
	ResetQuestDrivingInteraction();
}

void
CycleQuestBikeDrivingType(int direction)
{
	LoadDrivingSettings();
	gBikeDrivingType =
		(gBikeDrivingType+VR_DRIVING_TYPE_COUNT+
		 (direction < 0 ? -1 : 1)) % VR_DRIVING_TYPE_COUNT;
	SaveSetting("BikeDrivingType", gBikeDrivingType);
	ResetQuestDrivingInteraction();
}

static int
GetDefaultVehicleViewTypeForCurrentVehicle()
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle)
		NetGameSession::GetLocalPassengerVehicleAndSeat(&vehicle, nullptr);
	if(!vehicle || GetDrivingTypeForVehicle(vehicle) != VR_DRIVING_DEFAULT)
		return -1;
	if(vehicle->IsBike())
		return VR_DEFAULT_VIEW_BIKE;
	if(vehicle->IsBoat())
		return VR_DEFAULT_VIEW_BOAT;
	if(vehicle->IsCar() && !vehicle->IsRealHeli())
		return VR_DEFAULT_VIEW_CAR;
	return -1;
}

bool
HasQuestDefaultVehicleViewOffsetTarget()
{
	LoadDrivingSettings();
	return GetDefaultVehicleViewTypeForCurrentVehicle() >= 0;
}

const char *
GetQuestDefaultVehicleViewOffsetName()
{
	LoadDrivingSettings();
	switch(GetDefaultVehicleViewTypeForCurrentVehicle()){
	case VR_DEFAULT_VIEW_BIKE: return "BIKE";
	case VR_DEFAULT_VIEW_BOAT: return "BOAT";
	}
	return "CAR";
}

int
GetQuestDefaultVehicleSeatHeightCm()
{
	LoadDrivingSettings();
	const int type = GetDefaultVehicleViewTypeForCurrentVehicle();
	return type >= 0 ? gDefaultVehicleViewOffset[type].seatHeightCm : 0;
}

int
GetQuestDefaultVehicleSeatDistanceCm()
{
	LoadDrivingSettings();
	const int type = GetDefaultVehicleViewTypeForCurrentVehicle();
	return type >= 0 ? gDefaultVehicleViewOffset[type].seatDistanceCm : 0;
}

void
AdjustQuestDefaultVehicleSeatHeightCm(int direction)
{
	LoadDrivingSettings();
	const int type = GetDefaultVehicleViewTypeForCurrentVehicle();
	if(type < 0 || direction == 0)
		return;
	DefaultVehicleViewOffset &offset = gDefaultVehicleViewOffset[type];
	offset.seatHeightCm = clamp(offset.seatHeightCm+direction, -100, 150);
	static const char *const key[VR_DEFAULT_VIEW_COUNT] = {
		"DefaultCarSeatHeightCm", "DefaultBikeSeatHeightCm",
		"DefaultBoatSeatHeightCm"
	};
	SaveSetting(key[type], offset.seatHeightCm);
}

void
AdjustQuestDefaultVehicleSeatDistanceCm(int direction)
{
	LoadDrivingSettings();
	const int type = GetDefaultVehicleViewTypeForCurrentVehicle();
	if(type < 0 || direction == 0)
		return;
	DefaultVehicleViewOffset &offset = gDefaultVehicleViewOffset[type];
	offset.seatDistanceCm = clamp(offset.seatDistanceCm+direction, -100, 100);
	static const char *const key[VR_DEFAULT_VIEW_COUNT] = {
		"DefaultCarSeatDistanceCm", "DefaultBikeSeatDistanceCm",
		"DefaultBoatSeatDistanceCm"
	};
	SaveSetting(key[type], offset.seatDistanceCm);
}

const char *
GetQuestVehicleCategoryName()
{
	static const char *const names[VR_VEHICLE_CATEGORY_COUNT] = {
		"CAR", "BIKE", "BOAT", "HELI"
	};
	const int category = GetVehicleCategory(FindPlayerVehicle());
	return category >= 0 && category < VR_VEHICLE_CATEGORY_COUNT ?
		names[category] : "VEHICLE";
}

bool
HasQuestVehicleSeatCalibrationTarget()
{
	CVehicle *vehicle = FindPlayerVehicle();
	return vehicle && GetViewCalibration(
		vehicle->GetModelIndex()) != nil;
}

int GetQuestVehicleGlobalSeatHeightCm()
{
	VehicleCategoryCalibration *calibration =
		GetCategoryCalibration(FindPlayerVehicle());
	return calibration ? calibration->seatHeightCm : 0;
}

int GetQuestVehicleGlobalSeatDistanceCm()
{
	VehicleCategoryCalibration *calibration =
		GetCategoryCalibration(FindPlayerVehicle());
	return calibration ? calibration->seatDistanceCm : 0;
}

int GetQuestVehicleModelSeatHeightCm()
{
	CVehicle *vehicle = FindPlayerVehicle();
	VehicleViewCalibration *calibration = vehicle ?
		GetViewCalibration(vehicle->GetModelIndex()) : nil;
	if(!calibration)
		return 0;
	return GetDrivingTypeForVehicle(vehicle) == VR_DRIVING_DEFAULT ?
		calibration->defaultSeatHeightCm : calibration->seatHeightCm;
}

int GetQuestVehicleModelSeatDistanceCm()
{
	CVehicle *vehicle = FindPlayerVehicle();
	VehicleViewCalibration *calibration = vehicle ?
		GetViewCalibration(vehicle->GetModelIndex()) : nil;
	if(!calibration)
		return 0;
	return GetDrivingTypeForVehicle(vehicle) == VR_DRIVING_DEFAULT ?
		calibration->defaultSeatDistanceCm : calibration->seatDistanceCm;
}

static void
AdjustQuestVehicleCategorySeat(const char *suffix, int *value, int direction,
	int minimum, int maximum)
{
	CVehicle *vehicle = FindPlayerVehicle();
	const int category = GetVehicleCategory(vehicle);
	if(!value || category < 0 || direction == 0)
		return;
	*value = clamp(*value+direction, minimum, maximum);
	SaveCategoryCalibrationValue(category, suffix, *value);
}

void AdjustQuestVehicleGlobalSeatHeightCm(int direction)
{
	VehicleCategoryCalibration *calibration =
		GetCategoryCalibration(FindPlayerVehicle());
	if(calibration) AdjustQuestVehicleCategorySeat("SeatHeightCm",
		&calibration->seatHeightCm, direction, -100, 150);
}

void AdjustQuestVehicleGlobalSeatDistanceCm(int direction)
{
	VehicleCategoryCalibration *calibration =
		GetCategoryCalibration(FindPlayerVehicle());
	if(calibration) AdjustQuestVehicleCategorySeat("SeatDistanceCm",
		&calibration->seatDistanceCm, direction, -100, 100);
}

static void
AdjustQuestVehicleModelSeat(const char *key, int *value, int direction)
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle || !value || direction == 0)
		return;
	*value = clamp(*value+direction, -100, 100);
	SaveViewCalibrationValue(vehicle->GetModelIndex(), key, *value);
}

void AdjustQuestVehicleModelSeatHeightCm(int direction)
{
	CVehicle *vehicle = FindPlayerVehicle();
	VehicleViewCalibration *calibration = vehicle ?
		GetViewCalibration(vehicle->GetModelIndex()) : nil;
	if(!calibration)
		return;
	if(GetDrivingTypeForVehicle(vehicle) == VR_DRIVING_DEFAULT)
		AdjustQuestVehicleModelSeat("DefaultSeatHeightCm",
			&calibration->defaultSeatHeightCm, direction);
	else
		AdjustQuestVehicleModelSeat("SeatHeightCm",
			&calibration->seatHeightCm, direction);
}

void AdjustQuestVehicleModelSeatDistanceCm(int direction)
{
	CVehicle *vehicle = FindPlayerVehicle();
	VehicleViewCalibration *calibration = vehicle ?
		GetViewCalibration(vehicle->GetModelIndex()) : nil;
	if(!calibration)
		return;
	if(GetDrivingTypeForVehicle(vehicle) == VR_DRIVING_DEFAULT)
		AdjustQuestVehicleModelSeat("DefaultSeatDistanceCm",
			&calibration->defaultSeatDistanceCm, direction);
	else
		AdjustQuestVehicleModelSeat("SeatDistanceCm",
			&calibration->seatDistanceCm, direction);
}

int
GetQuestMotionSteeringHand()
{
	LoadDrivingSettings();
	return gMotionSteeringHand;
}

void
ToggleQuestMotionSteeringHand()
{
	LoadDrivingSettings();
	gMotionSteeringHand = 1-gMotionSteeringHand;
	SaveSetting("MotionSteeringHand", gMotionSteeringHand);
	ResetMotionInteraction();
}

// The page reads the kind it is showing; the world reads the kind being
// driven.
bool IsQuestPhysicalCabinControlsEnabled()
{
	LoadDrivingSettings();
	return gPhysicalCabinControlsEnabled;
}

void ToggleQuestPhysicalCabinControls()
{
	LoadDrivingSettings();
	gPhysicalCabinControlsEnabled = !gPhysicalCabinControlsEnabled;
	SaveSetting("PhysicalCabinControls", gPhysicalCabinControlsEnabled ? 1 : 0);
	if(!gPhysicalCabinControlsEnabled){
		gPhysicalHandbrake.Reset();
		gOverheadSirenSwitch.Reset();
		gPhysicalHandbrakeEngaged = false;
	}
}

bool AreQuestCarWindowsVisible()
{
	LoadDrivingSettings();
	return gCarWindowsVisible;
}

void ToggleQuestCarWindowsVisible()
{
	LoadDrivingSettings();
	gCarWindowsVisible = !gCarWindowsVisible;
	SaveSetting("ImmersiveCarWindowsVisible", gCarWindowsVisible);
}

bool ShouldHideQuestCarWindows(CVehicle *vehicle)
{
	LoadDrivingSettings();
	if(gCarWindowsVisible || !vehicle || !vehicle->IsCar())
		return false;
	if(vehicle == GetActivePlayerCar() && IsFirstPersonDrivingEnvironmentActive(vehicle))
		return true;
	CVehicle *paxVeh = nil;
	if(NetGameSession::GetLocalPassengerVehicleAndSeat(&paxVeh, nullptr) && paxVeh == vehicle){
		return gVrFirstPersonActive && !IsQuestVehicleThirdPerson() &&
			gGameState == GS_PLAYING_GAME &&
			!FrontEndMenuManager.m_bGameNotLoaded &&
			!CGame::playingIntro &&
			!CCutsceneMgr::IsRunning() &&
			!CCutsceneMgr::IsCutsceneProcessing() &&
			!TheCamera.m_WideScreenOn;
	}
	return false;
}

int GetQuestDamagedHoodMode()
{
	LoadDrivingSettings();
	return gDamagedHoodMode;
}

const char *GetQuestDamagedHoodModeName()
{
	LoadDrivingSettings();
	return VrDamagedHood::GetModeName(gDamagedHoodMode);
}

void CycleQuestDamagedHoodMode(int direction)
{
	LoadDrivingSettings();
	gDamagedHoodMode = VrDamagedHood::CycleMode(gDamagedHoodMode, direction);
	SaveSetting("DamagedHoodMode", gDamagedHoodMode);
}

int GetQuestDamagedHoodModeForVehicle(CVehicle *vehicle)
{
	LoadDrivingSettings();
	if(gDamagedHoodMode == VrDamagedHood::MODE_VANILLA)
		return VrDamagedHood::MODE_VANILLA;
	if(!vehicle || !vehicle->IsCar() ||
	   vehicle->GetModelIndex() == MI_RHINO ||
	   vehicle->GetModelIndex() == MI_DODO ||
	   vehicle != GetActivePlayerCar() ||
	   !IsFirstPersonDrivingEnvironmentActive(vehicle))
		return VrDamagedHood::MODE_VANILLA;
	return gDamagedHoodMode;
}

bool IsQuestImmersiveCarWheelVisible()
{
	LoadDrivingSettings();
	return gImmersiveCarWheelVisible[
		gVehicleKindEdit == VR_VEHICLE_KIND_BOAT ? 1 : 0];
}

bool ShouldRenderQuestImmersiveCarWheel()
{
	LoadDrivingSettings();
	CVehicle *vehicle = GetActivePlayerCar();
	VehicleViewCalibration *calibration = vehicle ?
		GetViewCalibration(vehicle->GetModelIndex()) : nil;
	return gImmersiveCarWheelVisible[
		(vehicle && vehicle->IsBoat()) ? 1 : 0] &&
		(!vehicle || PlacementValue(vehicle->GetModelIndex(),"WheelVisible",
			!calibration || calibration->carWheelVisibilityOverride != 0 ? 1.f:0.f)!=0);
}

void ToggleQuestImmersiveCarWheelVisible()
{
	LoadDrivingSettings();
	const int slot = gVehicleKindEdit == VR_VEHICLE_KIND_BOAT ? 1 : 0;
	gImmersiveCarWheelVisible[slot] = !gImmersiveCarWheelVisible[slot];
	SaveSetting(slot ? "ImmersiveBoatWheelVisible" :
		"ImmersiveCarWheelVisible", gImmersiveCarWheelVisible[slot]);
}

const char *GetQuestVehicleModelWheelVisibilityName()
{
	// Anything steered by a wheel, which since the helm arrived means boats
	// as well. IsCar also answered yes for helicopters, which have no wheel
	// to hide; the active-vehicle helper draws the line in the right place.
	CVehicle *vehicle = GetActivePlayerCar();
	VehicleViewCalibration *calibration = vehicle ?
		GetViewCalibration(vehicle->GetModelIndex()) : nil;
	if(!calibration) return "ENTER A CAR OR BOAT";
	return calibration->carWheelVisibilityOverride == 0 ? "HIDE" : "INHERIT";
}

void ToggleQuestVehicleModelWheelVisibility()
{
	CVehicle *vehicle = GetActivePlayerCar();
	VehicleViewCalibration *calibration = vehicle ?
		GetViewCalibration(vehicle->GetModelIndex()) : nil;
	if(!calibration) return;
	calibration->carWheelVisibilityOverride =
		calibration->carWheelVisibilityOverride == 0 ? -1 : 0;
	SaveViewCalibrationValue(vehicle->GetModelIndex(), "VirtualWheelVisibility",
		calibration->carWheelVisibilityOverride);
}

bool
AreQuestVehicleHandleHighlightsEnabled()
{
	LoadDrivingSettings();
	return gHandleHighlights[gVehicleKindEdit];
}

int
GetQuestWheelHandPullBackMm()
{
	LoadDrivingSettings();
	return gWheelHandPullBackMm;
}

void
AdjustQuestWheelHandPullBackMm(int direction)
{
	LoadDrivingSettings();
	gWheelHandPullBackMm = clamp(gWheelHandPullBackMm+direction*5, -80, 80);
	SaveSetting("WheelHandPullBackMm", gWheelHandPullBackMm);
}

void
ApplyQuestWheelHandPullBack(int hand, CMatrix *matrix)
{
	LoadDrivingSettings();
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT)
		return;
	if(!IsVrCarActive() || !gCarWheelGrabbed[hand] ||
	   gWheelHandPullBackMm == 0)
		return;
	CMatrix wheel;
	if(!BuildCarWheelMatrix(hand, &wheel, true))
		return;
	// Forward is the wheel's own axis and points down the car, so the
	// negative is towards the driver. Moving within the wheel plane can
	// never separate the rim from a wrist; only leaving the plane can.
	matrix->GetPosition() -= wheel.GetForward()*
		(gWheelHandPullBackMm*0.001f);
}

void
ToggleQuestVehicleHandleHighlights()
{
	LoadDrivingSettings();
	const int kind = gVehicleKindEdit;
	static const char *const key[VR_VEHICLE_KIND_COUNT] = {
		"CarHandleHighlights", "BikeHandleHighlights",
		"BoatHandleHighlights"
	};
	gHandleHighlights[kind] = !gHandleHighlights[kind];
	SaveSetting(key[kind], gHandleHighlights[kind]);
}

bool
IsQuestBikeHorizonLocked()
{
	LoadDrivingSettings();
	return gBikeHorizonLocked;
}

void
ToggleQuestBikeHorizonLock()
{
	LoadDrivingSettings();
	gBikeHorizonLocked = !gBikeHorizonLocked;
	SaveSetting("BikeLockHorizon", gBikeHorizonLocked);
}

// Train passenger & Xbox train transition camera live in VrDrivingTrainCamera.cpp.
bool
IsQuestVehicleThirdPerson()
{
	LoadDrivingSettings();
	if(IsQuestTrainPassenger())
		return false;
	// The kind being driven decides, so a player who wants the chase
	// camera on a bike still gets the cockpit in a car.
	return gVehicleThirdPerson[VehicleKindFor(FindPlayerVehicle())];
}

void
ToggleQuestVehicleThirdPerson()
{
	LoadDrivingSettings();
	const int kind = gVehicleKindEdit;
	static const char *const key[VR_VEHICLE_KIND_COUNT] = {
		"VehicleThirdPersonCar", "VehicleThirdPersonBike",
		"VehicleThirdPersonBoat"
	};
	gVehicleThirdPerson[kind] = !gVehicleThirdPerson[kind];
	SaveSetting(key[kind], gVehicleThirdPerson[kind]);
	ResetQuestDrivingInteraction();
}


void
SetQuestVehicleCalibrationPreview(bool visible)
{
	gCalibrationPreview = visible;
}

void
ApplyQuestVehicleViewOffset(CMatrix *eyeCamera)
{
	if(!eyeCamera)
		return;
	LoadDrivingSettings();
	CVehicle *vehicle = FindPlayerVehicle();
	if(!vehicle)
		NetGameSession::GetLocalPassengerVehicleAndSeat(&vehicle, nullptr);
	if(!vehicle)
		return;
	const int modelId = vehicle->GetModelIndex();
	const int defaultViewType = GetDefaultVehicleViewTypeForCurrentVehicle();
	const bool useDefaultView = (defaultViewType >= 0);
	const DefaultVehicleViewOffset *defaultOffset =
		useDefaultView ? &gDefaultVehicleViewOffset[defaultViewType] : nil;
	VehicleViewPlacement::ApplySeatOffset(
		eyeCamera,
		vehicle->GetForward(),
		PlacementSet(modelId),
		modelId,
		useDefaultView,
		defaultOffset,
		useDefaultView ? nil : GetCategoryCalibration(vehicle),
		GetViewCalibration(modelId),
		VehiclePlacement::runtime());
}

void
ApplyQuestBikeHorizonLock(CMatrix *baseCamera)
{
	if(!baseCamera)
		return;
	LoadDrivingSettings();
	CVehicle *vehicle = FindPlayerVehicle();
	if(!gBikeHorizonLocked || !vehicle || !vehicle->IsBike() ||
	   gGameState != GS_PLAYING_GAME ||
	   CCutsceneMgr::IsRunning() ||
	   CCutsceneMgr::IsCutsceneProcessing() ||
	   TheCamera.m_WideScreenOn)
		return;
	CVector forward = baseCamera->GetForward();
	if(forward.MagnitudeSqr() <= 0.0001f)
		return;
	forward.Normalise();
	const CVector worldUp(0.0f, 0.0f, 1.0f);
	CVector left = CrossProduct(worldUp, forward);
	if(left.MagnitudeSqr() <= 0.0001f)
		return;
	left.Normalise();
	CVector up = CrossProduct(forward, left);
	up.Normalise();
	baseCamera->GetRight() = left;
	baseCamera->GetUp() = up;
	baseCamera->GetForward() = forward;
}

bool
GetQuestCabinVisuals(QuestCabinVisuals *out)
{
	if(!out || !gCabinVisuals.active)
		return false;
	*out = gCabinVisuals;
	// Re-transform cabin controls using the live post-physics vehicle and door
	// matrices at render time so controls stay 100% locked to the car at any speed.
	if(out->handbrakeVisible || out->sirenVisible || out->interiorDoorVisible){
		CVehicle *car = FindPlayerVehicle();
		if(!car)
			NetGameSession::GetLocalPassengerVehicleAndSeat(&car, nullptr);
		if(car && car == gCabinSyncCache.inCarVehicle){
			const CVector cPos = car->GetPosition();
			const CVector cRight = car->GetRight();
			const CVector cFwd = car->GetForward();
			const CVector cUp = car->GetUp();
			out->right = cRight;
			out->forward = cFwd;
			out->up = cUp;
			if(out->handbrakeVisible){
				const CVector &loc = gCabinSyncCache.handbrakeLocal;
				out->handbrakePos = cPos + cRight * loc.x + cFwd * loc.y + cUp * loc.z;
			}
			if(out->sirenVisible){
				const CVector &loc = gCabinSyncCache.sirenLocal;
				out->sirenPos = cPos + cRight * loc.x + cFwd * loc.y + cUp * loc.z;
				out->sirenOn = car->m_bSirenOrAlarm != 0;
			}
			if(out->interiorDoorVisible){
				CVector dPos, dR, dF, dU;
				bool ok = ComputeCarDoorHandleWorld(car, gCabinSyncCache.intDoorRightSide, /*interior=*/true,
				                                    &dPos, &dR, &dF, &dU, gCabinSyncCache.intDoorRear);
				if(!ok && (gCabinSyncCache.intDoorRightSide || gCabinSyncCache.intDoorRear)){
					ok = ComputeCarDoorHandleWorld(car, gCabinSyncCache.intDoorRightSide, /*interior=*/false,
					                               &dPos, &dR, &dF, &dU, gCabinSyncCache.intDoorRear);
				}
				if(ok){
					const CVector &uOff = gCabinSyncCache.intDoorUserOffset;
					out->interiorDoorPos = dPos + cRight * uOff.x + cFwd * uOff.y + cUp * uOff.z;
					out->intDoorRight = dR;
					out->intDoorForward = dF;
					out->intDoorUp = dU;
				}
			}
		}
	}
	if(out->exteriorDoorVisible && gCabinSyncCache.extVehicleRef >= 0){
		if(CVehicle *extVeh = CPools::GetVehiclePool()->GetAt(gCabinSyncCache.extVehicleRef)){
			CVector dPos, dR, dF, dU;
			if(ComputeCarDoorHandleWorld(extVeh, out->exteriorDoorRightSide, /*interior=*/false,
			                             &dPos, &dR, &dF, &dU, gCabinSyncCache.extDoorRear)){
				out->exteriorDoorPos = dPos;
				out->extRight = dR;
				out->extForward = dF;
				out->extUp = dU;
			}
		}
	}
	return true;
}

bool
IsGrabbingVehicleCabinControl(int hand)
{
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return false;
	return (gCabinCapturedMask & (1u << hand)) != 0;
}

} // namespace OculusVR

#endif
