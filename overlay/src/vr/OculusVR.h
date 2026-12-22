#pragma once

#if defined(GTA_VR_OCULUS) || defined(GTA_VR_WEAPONS)

class CMatrix;
class CVector;
class CControllerState;
class CEntity;
class CPed;
class CVehicle;

// Shared native version for the flat main menu, VR About page and profiler.
// Driven from overlay/VERSION via CMake; fallbacks keep standalone host tests self-contained.
#ifndef LIBERTYVR_VERSION_TEXT
#define LIBERTYVR_VERSION_TEXT "0.9.17"
#endif
#ifndef LIBERTYVR_VERSION_CODE
#define LIBERTYVR_VERSION_CODE 917
#endif
#ifndef LIBERTYVR_RELEASE_STAGE
#define LIBERTYVR_RELEASE_STAGE "RELEASE CANDIDATE"
#endif

namespace OculusVR
{
enum ePerfPhase
{
	PERF_PHASE_GAME,
	PERF_PHASE_AUDIO,
	PERF_PHASE_STREAMING,
	PERF_PHASE_WORLD_LIST,
	PERF_PHASE_PRE_RENDER,
	PERF_PHASE_SCENE_SETUP,
	PERF_PHASE_DESKTOP_RENDER,
	PERF_PHASE_UI,
	PERF_PHASE_CINEMA_SUBMIT,
	PERF_PHASE_LEFT_EYE,
	PERF_PHASE_RIGHT_EYE,
	PERF_PHASE_SUBMIT,
	PERF_PHASE_DESKTOP_PRESENT,
	PERF_PHASE_COUNT
};

enum ePerfVisibleType
{
	PERF_VISIBLE_BUILDING,
	PERF_VISIBLE_OBJECT,
	PERF_VISIBLE_PED,
	PERF_VISIBLE_VEHICLE
};

bool BeginStereoFrame(RwCamera *camera, const CMatrix &baseCamera);
bool GetEyeCamera(int eye, CMatrix *eyeCamera);
bool BeginEye(RwCamera *camera, int eye, CMatrix *eyeCamera, float *horizontalFov);
void GetTemporalJitterClip(float *x, float *y);
bool SubmitStereoFrame(RwCamera *camera);
bool SubmitCinemaFrame(RwCamera *camera, bool holdLastFrame = false);
void BeginNewGameCinemaHold();
bool IsNewGameCinemaHoldActive();
void EndNewGameCinemaHold();
void InitializeTemporalAAEarly();
void StartEarly();
bool SubmitStartupFrame(void *nativeWindow);
void CancelStereoFrame(RwCamera *camera);
void SetInactive();
void PrepareForGameShutdown();
void ReleaseAllVrHolsterWeapons();
int GetStereoScalePercent();
bool IsStereoReversed();
bool IsFirstPersonEnabled();
bool CanSkipDesktopGameplayRender();
bool UseFullStereoSinglePass();
bool AreTrackedHandsEnabled();
bool AreWeaponHolsterHighlightsEnabled();
bool ShouldUseTrackedHands();
bool IsTrackedHandReady(int hand);
bool IsTrackedWeaponLaserEnabled();
bool IsTrackedScopeActive();
bool IsTrackedScopeActiveForHand(int hand);
bool IsTrackedScopeOverlayActive();
bool IsTrackedScopeOverlayActiveForHand(int hand);
float GetTrackedPhysicalScopeZoom();
int GetTrackedScopeWeaponType();
int GetQuestScopeAimMode();
void CycleQuestScopeAimMode(int direction);
const char *GetQuestScopeAimModeName();
bool GetTrackedScopeReticlePos(float *screenX, float *screenY, float *worldTarget = nullptr);
bool ShouldUseTrackedWeapon(int hand);
bool IsTrackedWeaponTriggerPressed(int hand);
bool IsTrackedWeaponTriggerJustPressed(int hand);
bool IsTrackedWeaponTriggerJustReleased(int hand);
bool IsTrackedWeaponFireTriggerPressed(int hand, int weaponType);
bool IsTrackedWeaponFireTriggerJustPressed(int hand, int weaponType);
bool IsTrackedDetonatorActive(int hand);
bool IsTrackedDetonatorTriggerJustPressed(int hand);
void NotifyTrackedDetonatorActivated(int hand);
bool IsManualReloadWeaponType(int weaponType);
void SetManualReloadWeaponState(int weaponHand, int slot, int weaponType, bool available,
	bool fromEmpty = false);
bool ShouldUseManualReload();
bool ConsumeManualReloadRequest(int weaponHand, int slot, int weaponType);
bool GetManualReloadMagazineMatrix(int weaponHand, CMatrix *matrix,
	int *weaponType = nil, bool *held = nil);
bool GetManualReloadActionHandlePosition(int weaponHand, CVector *position,
	bool *grabbed = nil);
bool IsManualReloadHandActive(int hand);
void RenderManualReloadVisuals();
void SetWeaponHolsterMask(uint32 mask);
bool ConsumeWeaponHolsterSelection(int hand, int *slot);
bool GetWeaponHolsterMatrix(int slot, CMatrix *matrix, int copy = -1);
bool IsPhysicalGunType(int weaponType);
bool IsPhysicalMeleeType(int weaponType);
bool IsPhysicalThrowableType(int weaponType);
bool IsPhysicalWeaponType(int weaponType);
bool IsPhysicalWeaponInteractionActive();
// True while the world is rendered around the player's own head on foot.
bool IsQuestFirstPersonOnFoot();
// Includes boarding/alighting; independent of driving and camera preferences.
bool IsQuestTrainPassenger();
bool IsQuestTrainCinematic();
bool IsQuestTrainInterior();
bool IsQuestXboxTrainTransition();
void FinishQuestXboxTrainExit(CPed *ped, CVehicle *train);
void UpdateQuestTrainCamera(bool r3Down, bool blocked);
bool IsTrackedWeaponHeld(int hand);
int GetHeldWeaponSlot(int hand);
int GetHeldWeaponCopy(int hand);
bool IsQuestDualWieldEligible(int weaponType);
bool IsQuestDualWieldEnabled(int weaponType);
void ToggleQuestDualWield(int weaponType);
int GetVrWeaponTypeForSlot(int slot);
const char *GetVrHolsterSlotName(int slot);
bool IsVrWeaponSlotOwned(int slot);
// Applies the baked position-only LEFT-hand weapon correction selected from
// the player's final completed calibration. There is no runtime calibration mode.
void ApplyBakedLeftWeaponPositionToMatrix(int hand, CMatrix *matrix);
bool IsRunWithoutLimitsEnabled();
void SetRunWithoutLimitsEnabled(bool enabled);
void SetTrackedWeaponRenderMatrix(int hand, int slot, int weaponType,
	const CMatrix *matrix,
	const CMatrix *contactMatrix = nil);
bool GetTrackedWeaponContactMatrix(int hand, CMatrix *matrix, int *weaponType = nil);
int GetDroppedWeaponSlot(int hand);
bool GetDroppedWeaponMatrix(int slot, CMatrix *matrix, int copy = -1);
void GetTrackedWeaponOffset(float *offsetX, float *offsetY, float *offsetZ);
void GetTrackedWeaponRotation(float *rotationX, float *rotationY, float *rotationZ);
void GetTrackedWeaponOffsetForType(int hand, int weaponType, float *offsetX, float *offsetY, float *offsetZ);
void GetTrackedWeaponRotationForType(int hand, int weaponType, float *rotationX, float *rotationY, float *rotationZ);
bool ApplyTrackedWeaponTwoHandTransform(int primaryHand, int weaponType,
	CMatrix *matrix);
bool GetTrackedWeaponSupportAnchor(int primaryHand, int weaponType,
	CVector *position, bool *engaged = nil);
bool GetTrackedWeaponAim(int hand, int weaponType, CVector *source, CVector *direction);
bool GetTrackedWeaponLocalBore(int weaponType, CVector *localMuzzle, CVector *localDirection);
bool GetTrackedThrowableLaunch(int hand, int weaponType, CVector *source,
	CVector *velocity);
void SetTrackedThrowablePreviewActive(int hand, bool active);
bool IsTrackedThrowablePreviewActive(int hand);
void BeginTrackedWeaponFire(int hand, int weaponType, const CVector &source,
	const CVector &direction);
void EndTrackedWeaponFire();
void NotifyTrackedWeaponDryFire(int hand, int weaponType);
bool GetActiveTrackedWeaponAim(CVector *source, CVector *direction);
// Where the held weapon points this frame, for anything that has to
// know it is being aimed at.
bool GetHeldTrackedWeaponAim(CVector *source, CVector *direction);
bool GetActiveTrackedThrowableLaunch(CVector *source, CVector *velocity);
void ReleaseTrackedWeaponAfterUse(int hand, int slot);
bool GetTrackedHandMatrix(int hand, CMatrix *handMatrix, float *grip = nil, float *trigger = nil);
bool GetTrackedHandAimRay(int hand, CVector *origin, CVector *direction);
#ifdef GTA_VR_WEAPONS
bool GetTrackedVisualHandMatrix(int hand, CMatrix *handMatrix,
	float *grip = nil, float *trigger = nil);
// Left car grip mesh orientation from the controller; leaves the rim position
// and steering constraint untouched. False for other hands/interactions.
bool GetCarWheelHandVisualBasis(int hand, CVector *right, CVector *up,
	CVector *forward);
bool GetTrackedIndexTip(int hand, CVector *tip);
bool GetTrackedRawIndexTip(int hand, CVector *tip);
bool GetQuestHolsterBodyFrame(CVector *origin, CVector *right, CVector *up, CVector *forward);
bool IsHandNearHeldWeaponSupportOrBody(int hand);
// Replaces only an active two-handed weapon's support-hand presentation pose
// with the exact weapon support socket. Unlike GetTrackedVisualHandMatrix(),
// this does not apply wheel or steering presentation offsets.
bool ApplyTrackedWeaponSupportHandLock(int hand, CMatrix *handMatrix,
	bool useCurrentWeaponSocket = false);
bool GetTrackedVisualHandAimRay(int hand, CVector *origin,
	CVector *direction);
#endif
bool IsImmersiveDrivingActive();
bool IsQuestBikeManualThrottle();
// Fraction of the physical lean the bike is drawn with, 1.0 outside VR riding.
float QuestBikeVisualLeanScale(CVehicle *vehicle);
int GetQuestBikeVisualLeanPercent();
bool IsQuestBikeViewFollowingTilt();
void ToggleQuestBikeViewFollowsTilt();
bool CanQuestBikeRiderBeThrown();
void ToggleQuestBikeRiderCanBeThrown();
void AdjustQuestBikeVisualLeanPercent(int direction);
void ToggleQuestBikeManualThrottle();
bool IsQuestCarDrivingDefault();
bool IsQuestBikeDrivingDefault();
// Neutral control centre of the vehicle being driven, for the dashboard HUD.
bool GetQuestVehicleHudAnchor(CMatrix *matrix);
bool IsQuestVehicleHudActive();
bool IsImmersiveCarDrivingActive();
bool IsVehicleMirrorDrivingActive(CVehicle *vehicle);
bool IsImmersiveBikeDrivingActive();
bool IsVrCarDrivingActive();
bool IsVrBikeDrivingActive();
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
// Current button shot: -1 inactive, 0 forward, 1 left, 2 right.
int GetQuestVehicleButtonFireDirection(CVehicle *vehicle);
bool IsQuestVehicleForwardFireEnabled();
void SetQuestVehicleForwardFireEnabled(bool enabled);
void ApplyQuestVehicleButtonInput(CControllerState *state, bool blocked);
void ApplyQuestPhysicalDoorPulseToPad(CControllerState *state);
#endif
bool IsVrRadioControlActive();
bool ConsumeVrRadioChange();
bool GetImmersiveCarSteering(CVehicle *car, float *steering);
bool GetImmersivePlanePitch(CVehicle *vehicle, float *pitch);
void SetQuestPhysicalDrivingEnabled(bool enabled);
bool GetImmersiveBikeSteering(CVehicle *bike, float *steering);
bool GetImmersiveBikeThrottle(CVehicle *bike, float *throttle);
bool GetQuestBikeVisualSteerAngle(CVehicle *bike, float *angle);
bool GetImmersiveBikeLean(CVehicle *bike, float *lean);
bool GetImmersiveBikeHandleMatrix(int hand, CMatrix *matrix);
bool IsImmersiveBikeHandleGrabbed(int hand);
bool ShouldRenderImmersiveBikeHandleMarker(int hand);
bool GetImmersiveSteeringHandleMatrix(int hand, CMatrix *matrix);
// Returns only the actual steering rotation applied to the grabbed
// vehicle control, without exporting the control socket's absolute
// pitch/yaw/roll wrist basis.
bool GetQuestVehicleHandSteerRotation(int hand, CVector *axis,
	float *angle);
bool IsImmersiveSteeringHandleGrabbed(int hand);
bool ShouldRenderImmersiveSteeringHandleMarker(int hand);
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
void UpdateImmersiveCarModelSteeringWheel(CVehicle *vehicle);
#endif
bool IsImmersiveBikeSidearm(int weaponType);
bool IsImmersiveVehicleSidearm(int weaponType);
struct QuestCabinVisuals
{
	bool active;
	CVector right;
	CVector forward;
	CVector up;
	bool handbrakeVisible;
	bool handbrakeNear;
	bool handbrakeGrabbed;
	CVector handbrakePos;
	float handbrakePull;
	bool sirenVisible;
	bool sirenNear;
	bool sirenOn;
	CVector sirenPos;
	bool interiorDoorVisible;
	bool interiorDoorNear;
	bool interiorDoorArmed;
	bool interiorDoorRightSide;
	float interiorDoorPull;
	CVector interiorDoorPos;
	CVector intDoorRight;
	CVector intDoorForward;
	CVector intDoorUp;
	bool exteriorDoorVisible;
	bool exteriorDoorNear;
	bool exteriorDoorArmed;
	bool exteriorDoorRightSide;
	bool exteriorDoorRear;
	float exteriorDoorPull;
	CVector exteriorDoorPos;
	CVector extRight;
	CVector extForward;
	CVector extUp;
};
bool GetQuestCabinVisuals(QuestCabinVisuals *out);
bool IsGrabbingVehicleCabinControl(int hand);
bool ConsumePhysicalMeleeStrike(int hand, int *slot, int *weaponType,
	CVector *sweepStart, CVector *sweepEnd, float *speed = nil,
	CVector *rootStart = nil, CVector *rootEnd = nil,
	float *impactScale = nil);
void ResolvePhysicalMeleeStrike(int hand, bool contact);
void ResolvePhysicalMeleeWorldStrike(int hand, float speed,
	const CVector &impactPoint, const CVector &impactNormal);

#ifdef GTA_VR_WEAPONS
// Small runtime configuration bridge used by the native Quest in-headset
// menu. Values are persisted in the same vr_settings.ini schema as desktop.
enum eQuestVehicleCalibrationItem
{
	QUEST_VEHICLE_CAL_HAND = 0,
	QUEST_VEHICLE_CAL_OFFSET_X,
	QUEST_VEHICLE_CAL_OFFSET_Y,
	QUEST_VEHICLE_CAL_OFFSET_Z,
	QUEST_VEHICLE_CAL_ROT_X,
	QUEST_VEHICLE_CAL_ROT_Y,
	QUEST_VEHICLE_CAL_ROT_Z,
	QUEST_VEHICLE_CAL_GLOBAL_CENTER_X,
	QUEST_VEHICLE_CAL_GLOBAL_CENTER_Y,
	QUEST_VEHICLE_CAL_GLOBAL_CENTER_Z,
	QUEST_VEHICLE_CAL_GLOBAL_RADIUS,
	QUEST_VEHICLE_CAL_MODEL_CENTER_X,
	QUEST_VEHICLE_CAL_MODEL_CENTER_Y,
	QUEST_VEHICLE_CAL_MODEL_CENTER_Z,
	QUEST_VEHICLE_CAL_MODEL_RADIUS,
	QUEST_VEHICLE_CAL_GLOBAL_PITCH,
	QUEST_VEHICLE_CAL_GLOBAL_YAW,
	QUEST_VEHICLE_CAL_GLOBAL_ROLL,
	QUEST_VEHICLE_CAL_MODEL_PITCH,
	QUEST_VEHICLE_CAL_MODEL_YAW,
	QUEST_VEHICLE_CAL_MODEL_ROLL,
	QUEST_VEHICLE_CAL_WHEELIE_HEIGHT,
	QUEST_VEHICLE_CAL_STAND_HEIGHT,
	QUEST_VEHICLE_CAL_ITEM_COUNT
};

// Called after the Android layer has supplied the current tracked poses.
// The returned bit mask identifies hands captured by a physical vehicle grip.
uint32 UpdateQuestDrivingInput(CControllerState *state, bool blocked);
void ResetQuestDrivingInteraction();
// Reprojects the already sampled OpenXR poses after the game has advanced
// physics and refreshed its first-person anchor. This updates render matrices
// only; input edges, hand velocity and interaction state remain single-update.
void RefreshQuestTrackedHandWorldPosesForRender();
bool GetQuestRawTrackedHandMatrix(int hand, CMatrix *matrix,
	float *grip = nil, float *trigger = nil);
bool GetQuestRawTrackedHandAimMatrix(int hand, CMatrix *matrix);
bool IsQuestDrivingHandUnavailable(int hand);
void RestrictQuestVehicleWeaponsToSidearms();

const char *GetQuestCarDrivingTypeName();
const char *GetQuestBikeDrivingTypeName();
const char *GetQuestBoatDrivingTypeName();
bool IsQuestBoatDrivingDefault();
// The vehicle page works on one kind at a time; these follow that choice.
int GetQuestVehicleKind();
const char *GetQuestVehicleKindName();
void CycleQuestVehicleKind(int direction);
const char *GetQuestVehicleKindDrivingTypeName();
void CycleQuestVehicleKindDrivingType(int direction);
bool IsQuestVehicleKindDrivingDefault();
bool IsQuestVehicleKindThirdPerson();
void CycleQuestBoatDrivingType(int direction);
void CycleQuestCarDrivingType(int direction);
void CycleQuestBikeDrivingType(int direction);
bool HasQuestVehicleSeatCalibrationTarget();
const char *GetQuestVehicleCategoryName();
int GetQuestVehicleGlobalSeatHeightCm();
int GetQuestVehicleGlobalSeatDistanceCm();
int GetQuestVehicleModelSeatHeightCm();
int GetQuestVehicleModelSeatDistanceCm();
void AdjustQuestVehicleGlobalSeatHeightCm(int direction);
void AdjustQuestVehicleGlobalSeatDistanceCm(int direction);
void AdjustQuestVehicleModelSeatHeightCm(int direction);
void AdjustQuestVehicleModelSeatDistanceCm(int direction);
bool HasQuestDefaultVehicleViewOffsetTarget();
const char *GetQuestDefaultVehicleViewOffsetName();
int GetQuestDefaultVehicleSeatHeightCm();
int GetQuestDefaultVehicleSeatDistanceCm();
void AdjustQuestDefaultVehicleSeatHeightCm(int direction);
void AdjustQuestDefaultVehicleSeatDistanceCm(int direction);
int GetQuestMotionSteeringHand();
void ToggleQuestMotionSteeringHand();
bool AreQuestCarWindowsVisible();
void ToggleQuestCarWindowsVisible();
bool IsQuestPhysicalCabinControlsEnabled();
void ToggleQuestPhysicalCabinControls();
bool ShouldHideQuestCarWindows(CVehicle *vehicle);
int GetQuestDamagedHoodMode();
const char *GetQuestDamagedHoodModeName();
void CycleQuestDamagedHoodMode(int direction);
int GetQuestDamagedHoodModeForVehicle(CVehicle *vehicle);
bool IsQuestImmersiveCarWheelVisible();
bool ShouldRenderQuestImmersiveCarWheel();
void ToggleQuestImmersiveCarWheelVisible();
const char *GetQuestVehicleModelWheelVisibilityName();
void ToggleQuestVehicleModelWheelVisibility();
bool AreQuestVehicleHandleHighlightsEnabled();
// How far a hand gripping the virtual wheel is pulled off the wheel plane
// towards the driver, millimetres; negative pushes it away. Only the
// immersive car wheel uses it; nothing else places a hand on a rim.
int GetQuestWheelHandPullBackMm();
void AdjustQuestWheelHandPullBackMm(int direction);
// Applied to the rendered hand after every other visual adjustment, so it
// cannot disturb the anchor the wheel maths and the grab test use.
void ApplyQuestWheelHandPullBack(int hand, CMatrix *matrix);
void ToggleQuestVehicleHandleHighlights();
bool IsQuestBikeHorizonLocked();
// Third-person vehicle view: the stock chase camera in stereo with default
// controls, for players who do not want to sit inside the vehicle.
bool IsQuestVehicleThirdPerson();
void ToggleQuestVehicleThirdPerson();
void ToggleQuestBikeHorizonLock();
const char *GetQuestActiveVehicleName();
bool IsQuestVehicleCalibrationAvailable();
bool IsQuestVehicleCalibrationBike();
int GetQuestVehicleCalibrationItemCount();
int GetQuestVehicleCalibrationItemForRow(int row);
const char *GetQuestVehicleCalibrationItemName(int item);
bool IsQuestVehicleCalibrationRotation(int item);
bool IsQuestVehicleCalibrationWholeCentimeters(int item);
int GetQuestVehicleCalibrationValue(int hand, int item);
void AdjustQuestVehicleCalibrationValue(int hand, int item, int direction);
void SetQuestVehicleCalibrationPreview(bool visible);
void SetQuestWeaponCalibrationPreview(bool visible);
void ApplyQuestVehicleViewOffset(CMatrix *eyeCamera);
void ApplyQuestBikeHorizonLock(CMatrix *baseCamera);

int GetQuestWeaponSettingCount();
const char *GetQuestWeaponSettingName(int setting);
bool GetQuestWeaponSetting(int setting);
void ToggleQuestWeaponSetting(int setting);
bool IsQuestPistolHoldToRepeatEnabled();
int GetQuestCalibrationWeaponType(int hand);
// Per-weapon laser: -1 follows the master switch, 0 off, 1 on when enabled.
bool IsTrackedWeaponLaserEnabledForType(int weaponType);
int GetQuestWeaponLaserOverride(int weaponType);
void CycleQuestWeaponLaserOverride(int weaponType, int direction);
void InvalidateQuestWeaponLaserOverrides();
int GetQuestCalibrationValue(int hand, int weaponType, int item);
void AdjustQuestCalibrationValue(int hand, int weaponType, int item,
	int direction);
void SaveQuestCalibrationDefault(int hand, int weaponType);
void RestoreQuestCalibrationDefault(int hand, int weaponType, bool factory = false);
void CopyQuestCalibrationToOtherHand(int hand, int weaponType);
const char *GetQuestHolsterGrabDistanceName();
bool AreQuestHolsteredWeaponsVisible();
void ToggleQuestHolsteredWeaponsVisible();
void CycleQuestHolsterGrabDistance(int direction);
int GetQuestHolsterPointCount();
const char *GetQuestHolsterPointName(int point);
int GetQuestHolsterPointSlot(int point);
void CycleQuestHolsterPointSlot(int point, int direction);
#endif

void PerfBeginFrame();
void PerfAbortFrame();
void PerfEndFrame(float playerX, float playerY, float playerZ);
void PerfBeginPhase(ePerfPhase phase);
void PerfEndPhase(ePerfPhase phase);
void PerfSetStreamingStats(int requestedModels, uint64 memoryUsed);
void PerfBeginStreamItem(int streamId, int streamType);
void PerfEndStreamItem();
void PerfCountVisibleEntity(ePerfVisibleType type);
void PerfCountEntityRender();

bool ApplyTouchInput(CControllerState *state);
void Shutdown();
}

#endif
