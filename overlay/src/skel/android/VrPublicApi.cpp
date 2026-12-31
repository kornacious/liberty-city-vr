// Public androidgame::Vr* query/state API, PDA settings bridge, and HUD overlay.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrPersistentModes.h"
#include "World.h"
#include "Vehicle.h"
#include "OculusVR.h"
#include "QuestRadio.h"
#include "QuestPda.h"
#include "QuestGameSettings.h"
#include "QuestNativeSettings.h"
#include "QuestNativeMultiplayer.h"
#include "VrComfortPresets.h"
#include "VrComfortVignette.h"
#include "VrStickResponse.h"
#include "QuestProfiler.h"
#include "SimulationReplay.h"
#include "xr_vulkan_session.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "QuestNeoEffects.h"
#include "VehiclePlacement.h"
#include "vulkan/rwvk.h"
#include "Frontend.h"
#include "WorldSession.h"
#include "PointLights.h"
#include "Timecycle.h"
#include "VrCheatMenu.h"
#include "Camera.h"
#include "PlayerPed.h"
#include "Timer.h"

namespace androidgame {

bool
VrMenuConsumesInput(void)
{
	// Keep the service chord from leaking through as Pause when the menu is
	// opened or closed. Gameplay resumes only after Menu has been released.
	// When the in-game 3D LovePad 2001 is open, gameplay stays active and only
	// hands actively interacting with the PDA are suppressed.
	const bool modalMenu = gVrMenuVisible && (!QuestPda::IsActive() || QuestPda::IsLockModeActive());
	return modalMenu || gSettingsReleaseGate || gMultiplayerReleaseGate ||
		androidgame::VrIsNativeMultiplayerOpen() || gVrMenuShortcutDown ||
		gVrCheatShortcutDown || gVrReplayShortcutDown ||
		gVrAboutReleaseGate ||
		gCutsceneAnchorConsumeUntilRelease ||
		androidgame::VrCutsceneCameraAnchorCalibrationActive();
}

bool
VrColorFilterEnabled(void)
{
	LoadVrSettings();
	return gViceCityColorEnabled;
}

bool
VrViceCityColorEnabled(void)
{
	return VrColorFilterEnabled();
}

bool
VrBodyIKEnabled(void)
{
	LoadVrSettings();
	LoadPersistentBodyIKSettings();
	return gBodyIKEnabled != 0;
}

bool
VrVehicleBodyIKEnabled(void)
{
	LoadVrSettings();
	LoadPersistentBodyIKSettings();
	return gVehicleBodyIKEnabled != 0;
}

int
VrCutsceneCamera(void)
{
	return gCutsceneCamera;
}

int
VrCutsceneMode(void)
{
	if(IsNonVrFlatscreenMode()) return 0;
	LoadVrSettings();
	return gCutsceneMode;
}

int
VrFoliageSoftness(void)
{
	LoadVrSettings();
	return gFoliageSoftness;
}

bool
VrRenderDiagnostics(void)
{
	LoadVrSettings();
	return gRenderDiagnostics != 0;
}

bool
VrOpaqueOrderExperiment(void)
{
	LoadVrSettings();
	return gOpaqueOrderExperiment != 0;
}

bool
VrLodFadeTransitions(void)
{
	LoadVrSettings();
	return gLodFadeTransitions != 0;
}

bool
VrFxaaIntegerStencil(void)
{
	LoadVrSettings();
	return gFxaaIntegerStencil != 0;
}

bool
VrWorldOcclusion(void)
{
	LoadVrSettings();
	return gWorldOcclusion != 0;
}

bool
VrWorldBackface(void)
{
	LoadVrSettings();
	return gWorldBackface != 0;
}

bool
VrStaticInstances(void)
{
	LoadVrSettings();
	return gStaticInstances != 0;
}

bool
VrOpaqueMeshBatch(void)
{
	LoadVrSettings();
	return gOpaqueMeshBatch != 0;
}

bool
VrMaskedAlphaPassSkip(void)
{
	LoadVrSettings();
	return gMaskedAlphaPassSkip != 0;
}

int
VrWorldLodMode(void)
{
	LoadVrSettings();
	return gWorldLodMode;
}

bool
VrOpaqueWorldAlphaFastPath(void)
{
	LoadVrSettings();
	return gOpaqueWorldAlphaFastPath != 0;
}

bool
VrPs2AlphaTest(void)
{
	LoadVrSettings();
	return gPs2AlphaTest != 0;
}

bool
VrGenerateMipmaps(void)
{
	LoadVrSettings();
	return gGenerateMipmaps != 0;
}

// Hands the backend this frame's dynamic lights, nearest first. Read before
// Step runs, so the list is the one the previous frame completed --
// InitPerFrame clears it early in Idle and the entities refill it during
// simulation and PreRender. One frame of latency on a light pool is
// invisible; reading a half-built list is not.
void
VrPushDynamicLights(void)
{
	LoadVrSettings();
	QuestNeoEffects::Update(gNeoEffects!=0,gNeoDroplets!=0);
	rw::vulkan::setCarReflectionsEnabled(gCarReflections);
	rw::vulkan::setCarReflectionParams(gCarReflectionIntensity/100.0f,
		gCarReflectionSsr/100.0f,
		gCarReflectionSsrDistance == 0 ?
			100000.0f : (float)gCarReflectionSsrDistance);
	rw::vulkan::setModernWaterEnabled(gModernWater);
	rw::vulkan::setWaterParams(gWaterWaves/100.0f, gWaterSpeed/100.0f,
		gWaterDistortion/100.0f, gWaterReflection/100.0f,
		gWaterSheen/100.0f, gWaterGlint/100.0f, gWaterSparks/100.0f);
	rw::vulkan::setWetRoadStrength(gWetRoadPuddles ? CWeather::WetRoads : 0.0f);
	rw::vulkan::setSunShadowsEnabled(gSunShadows != 0);
	rw::vulkan::setSunBuildingShadowsEnabled(gSunShadows != 0 && gBuildingShadows != 0);
	rw::vulkan::setGtaoEnabled(gGtao != 0);
	rw::vulkan::setSharpeningStrength(gRcasSharpening/100.0f);
	rw::vulkan::setMaxAnisotropy((float)gMaxAnisotropy);
	// Game time, so the ripples freeze with the pause menu. Wrapped as
	// milliseconds, before the float: past four hours of play a 32-bit
	// millisecond count no longer fits a float mantissa exactly, and
	// wrapping after the conversion would have left the ripples
	// stepping in whole frames.
	rw::vulkan::setEffectsTime(
		(float)(CTimer::GetTimeInMilliseconds() % 3600000u)*0.001f);
	const CVector &sunDirection = CTimeCycle::GetSunDirection();
	rw::vulkan::setWaterSun(&sunDirection.x,
		CTimeCycle::GetSunCoreRed()/255.0f,
		CTimeCycle::GetSunCoreGreen()/255.0f,
		CTimeCycle::GetSunCoreBlue()/255.0f);
	// The vehicle the player sits in, if any: its bonnet is the least
	// rewarding case a screen-space lookup has -- it mostly finds the car
	// itself -- so the backend keeps that one car on the panorama layer.
	const bool carSsrActive = gCarReflections &&
		gCarReflectionIntensity > 0 && gCarReflectionSsr > 0;
	CVehicle *playerVehicle = carSsrActive ? FindPlayerVehicle() : nil;
	if(playerVehicle != nil){
		const CVector vehiclePosition = playerVehicle->GetPosition();
		rw::vulkan::setPlayerVehicle(&vehiclePosition.x,
			playerVehicle->GetColModel()->boundingSphere.radius, true);
	}else
		rw::vulkan::setPlayerVehicle(nil, 0.0f, false);
	if(!gDynamicLights){
		rw::vulkan::setPointLights(nil, 0, 0.0f);
		return;
	}

	struct Candidate { float distance; int index; };
	Candidate candidates[NUMPOINTLIGHTS];
	int candidateCount = 0;
	const CVector camPos = TheCamera.GetPosition();
	for(int i = 0; i < CPointLights::NumLights; i++){
		const CRegisteredPointLight &light = CPointLights::aLights[i];
		// Fog-only entries feed CPointLights::RenderFogEffect, and DARKEN
		// scales the ambient down instead of adding anything; neither is a
		// light source the shaders could apply.
		if(light.type != CPointLights::LIGHT_POINT &&
		   light.type != CPointLights::LIGHT_DIRECTIONAL)
			continue;
		// Street lamps that are off still register a black light for their
		// static shadow; skip those and anything degenerate.
		if(light.radius <= 0.0f ||
		   (light.red <= 0.0f && light.green <= 0.0f && light.blue <= 0.0f))
			continue;
		Candidate candidate;
		candidate.distance =
			(light.coors - camPos).Magnitude() - light.radius;
		candidate.index = i;
		candidates[candidateCount++] = candidate;
	}

	// Selection hysteresis. With a small MAX LIGHTS the runner-up scores sit
	// close together, and while driving the winners traded places every few
	// frames -- the cabin pulsed between the tail light's red and the street
	// lamps' white. A light keeps its seat until a challenger beats it by a
	// clear margin; matching is by position, loose enough to follow the
	// player's own lights down the road.
	static CVector heldPicks[rw::vulkan::MAX_POINT_LIGHTS];
	static int heldPickCount;
	for(int i = 0; i < candidateCount; i++){
		const CVector &coors =
			CPointLights::aLights[candidates[i].index].coors;
		for(int j = 0; j < heldPickCount; j++)
			if((coors - heldPicks[j]).MagnitudeSqr() < 9.0f){
				candidates[i].distance -= 5.0f;
				break;
			}
	}

	// The backend takes up to sixteen of up to thirty-two; the ones whose spheres
	// reach closest to the camera matter most.
	for(int i = 1; i < candidateCount; i++){
		const Candidate candidate = candidates[i];
		int j = i-1;
		for(; j >= 0 && candidates[j].distance > candidate.distance; j--)
			candidates[j+1] = candidates[j];
		candidates[j+1] = candidate;
	}

	rw::vulkan::PointLight lights[rw::vulkan::MAX_POINT_LIGHTS];
	const int count = Min(candidateCount,
		Min(gDynamicLightMax, (int)rw::vulkan::MAX_POINT_LIGHTS));
	const float intensity = gDynamicLightIntensity/100.0f;
	// A light that joins the nearest-N set deep inside its own radius would
	// pop in at full strength -- driving down a lamp-lined street it reads
	// as blinking. Fading the tail of the selection against the first light
	// that did NOT make the cut keeps membership changes silent: by the
	// time a light crosses the boundary its weight is already zero.
	const float boundary = candidateCount > count ?
		candidates[count].distance : 1e9f;
	for(int i = 0; i < count; i++){
		const CRegisteredPointLight &src =
			CPointLights::aLights[candidates[i].index];
		const float fade =
			Min(1.0f, (boundary - candidates[i].distance)/6.0f);
		rw::vulkan::PointLight &dst = lights[i];
		dst.position[0] = src.coors.x;
		dst.position[1] = src.coors.y;
		dst.position[2] = src.coors.z;
		dst.radius = src.radius;
		dst.colour[0] = src.red*intensity*fade;
		dst.colour[1] = src.green*intensity*fade;
		dst.colour[2] = src.blue*intensity*fade;
		dst.spot = src.type == CPointLights::LIGHT_DIRECTIONAL;
		dst.direction[0] = src.dir.x;
		dst.direction[1] = src.dir.y;
		dst.direction[2] = src.dir.z;
	}
	heldPickCount = count;
	for(int i = 0; i < count; i++)
		heldPicks[i] = CPointLights::aLights[candidates[i].index].coors;

	// The glow scale is on top of the light colours, which already carry the
	// intensity; 0.14 is the tuned baseline the shader used to hard-code.
	rw::vulkan::setPointLights(lights, count, gDynamicLights >= 2 ?
		0.14f*(gDynamicLightGlowIntensity/100.0f) : 0.0f);
}

bool
VrFxaaEnabled(void)
{
	LoadVrSettings();
	return gSpatialAaMode != 0;
}

int
VrSpatialAaMode(void)
{
	LoadVrSettings();
	return gSpatialAaMode;
}

bool
VrWristPanelEnabled(int panel)
{
	if(IsNonVrFlatscreenMode())
		return false;
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return false;
	return gWristPanelOn[panel];
}

bool
VrWristPanelUnderside(int panel)
{
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return false;
	return gWristPanelUnderside[panel];
}

bool
VrWristPanelGazeReveal(void)
{
	LoadVrSettings();
	// A panel being placed has to stay up while its numbers are read off
	// the menu, which is not where the arm is.
	if(gVrMenuVisible)
		return false;
	return gWristPanelGaze;
}

float
VrWristPanelGazeRange(void)
{
	LoadVrSettings();
	return (float)gWristPanelGazeRangeCm*0.01f;
}

int
VrWristPanelHand(int panel)
{
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return 0;
	return gWristPanelHand[panel];
}

void
VrGetWristPanelCalibration(int panel, float *alongCm, float *acrossCm,
                           float *liftCm, float *pitchDeg, float *yawDeg,
                           float *rollDeg, float *scale)
{
	LoadVrSettings();
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		panel = WRIST_PANEL_MAP;
	const int side = gWristPanelUnderside[panel] ?
		WRIST_SIDE_INNER : WRIST_SIDE_OUTER;
	const int slot = WRIST_SLOT(ResolvedWristContext(panel), side);
	if(alongCm) *alongCm = (float)gWristAlong[panel][slot]*0.1f;
	if(acrossCm) *acrossCm = (float)gWristAcross[panel][slot]*0.1f;
	if(liftCm) *liftCm = (float)gWristLift[panel][slot]*0.1f;
	if(pitchDeg) *pitchDeg = (float)gWristPitch[panel][slot]*0.1f;
	if(yawDeg) *yawDeg = (float)gWristYaw[panel][slot]*0.1f;
	if(rollDeg) *rollDeg = (float)gWristRoll[panel][slot]*0.1f;
	if(scale) *scale = (float)gWristSize[panel][slot]/100.0f;
	CVehicle *vehicle=FindPlayerVehicle();
	if(vehicle && (vehicle->IsCar() || vehicle->IsBoat())){
		const int model=vehicle->GetModelIndex();
		const int set=ModelSets::GetVehiclePlacementSet(model);
		const std::string p=VehiclePlacement::panelName(panel);
		const VehiclePlacement::Store &s=VehiclePlacement::runtime();
		const float group=s.value(set,model,"DashSize",100.f)*.01f;
		if(acrossCm)*acrossCm=s.value(set,model,p+"X",*acrossCm)*group;
		if(alongCm)*alongCm=s.value(set,model,p+"Y",*alongCm)*group;
		if(liftCm)*liftCm=s.value(set,model,p+"Z",*liftCm)*group;
		if(pitchDeg)*pitchDeg=s.value(set,model,p+"Pitch",0);
		if(yawDeg)*yawDeg=s.value(set,model,p+"Yaw",0);
		if(rollDeg)*rollDeg=s.value(set,model,p+"Roll",0);
		if(scale)*scale=s.value(set,model,p+"Size",*scale*100.f)*.01f*group;
	}
}

bool
VrWristPanelsInVehicle(void)
{
	LoadVrSettings();
	return gWristPanelsInVehicle;
}

void
VrWristAmmoColour(unsigned char *red, unsigned char *green,
                  unsigned char *blue)
{
	LoadVrSettings();
	if(red) *red = (unsigned char)gAmmoColour[0];
	if(green) *green = (unsigned char)gAmmoColour[1];
	if(blue) *blue = (unsigned char)gAmmoColour[2];
}

bool
VrDistanceFogEnabled(void)
{
	LoadVrSettings();
	return gDistanceFog;
}

static FlatscreenHudOverrides gFlatscreenHudOverrides{};

void
SetFlatscreenHudOverrides(const FlatscreenHudOverrides &overrides)
{
	gFlatscreenHudOverrides = overrides;
}

bool
VrHudWeaponPanelEnabled(void)
{
	if(IsNonVrFlatscreenMode()) return gFlatscreenHudOverrides.weaponPanel;
	LoadVrSettings();
	return gHudWeaponPanel;
}

bool
VrHudClockEnabled(void)
{
	if(IsNonVrFlatscreenMode()) return gFlatscreenHudOverrides.clock;
	LoadVrSettings();
	return gHudClock;
}

bool
VrHudNotificationEnabled(HudNotification notification)
{
	if(IsNonVrFlatscreenMode()){
		switch(notification){
		case HudNotification::AreaName: return gFlatscreenHudOverrides.areaName;
		case HudNotification::VehicleName: return gFlatscreenHudOverrides.vehicleName;
		case HudNotification::MissionTitle: return gFlatscreenHudOverrides.missionTitle;
		case HudNotification::MissionPassed: return gFlatscreenHudOverrides.missionPassed;
		case HudNotification::Tips: return gFlatscreenHudOverrides.tips;
		case HudNotification::RadioStation: return gFlatscreenHudOverrides.radioStation;
		default: return true;
		}
	}
	LoadVrSettings();
	return gHudNotifications[static_cast<int>(notification)].enabled;
}

bool
VrGameplayHudEnabled(void)
{
	if(IsNonVrFlatscreenMode()) return gFlatscreenHudOverrides.gameplayHud;
	LoadVrSettings();
	return gGameplayHudEnabled;
}

void
VrGetGameplayHudSettings(int *widthPercent, int *scalePercent,
                         int *offsetXCm, int *offsetYCm)
{
	LoadVrSettings();
	if(widthPercent) *widthPercent = gHudWidthPercent;
	if(scalePercent) *scalePercent = gHudScalePercent;
	if(offsetXCm) *offsetXCm = gHudOffsetXCm;
	if(offsetYCm) *offsetYCm = gHudOffsetYCm;
}

bool
VrHeadBobbingEnabled(void)
{
	LoadVrSettings();
	return gQuestHeadBobbing != 0;
}



bool
VrUsesHeadRelativeMovement(void)
{
	LoadVrSettings();
	return gQuestMovementOrientation != QUEST_MOVEMENT_ORIENTATION_BODY;
}

bool
VrUsesHeadDirectedMovement(void)
{
	LoadVrSettings();
	return gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_HEAD ||
		gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_LEFT_HAND ||
		gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_RIGHT_HAND;
}

int
VrMovementOrientationHand(void)
{
	LoadVrSettings();
	if(gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_LEFT_HAND)
		return 0;
	if(gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_RIGHT_HAND)
		return 1;
	return -1;
}

bool
VrTeleportLocomotionEnabled(void)
{
	LoadVrSettings();
	return gTeleportLocomotion != 0;
}

bool
VrConsumeOnboardingStartRequest(void)
{
	LoadVrSettings();
	if(!gVrOnboardingStartRequested)
		return false;
	gVrOnboardingStartRequested = false;
	return true;
}

void
VrMarkOnboardingCompleted(void)
{
	gVrOnboardingDone = 1;
	WritePrivateProfileStringA("VR", "OnboardingDone", "1", ".\\vr_settings.ini");
}

bool
VrUsesExperimentalHeadTurning(void)
{
	LoadVrSettings();
	return gQuestMovementOrientation ==
		QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL;
}

float
VrHeadTurnScale(void)
{
	LoadVrSettings();
	return (float)gQuestHeadSteeringSensitivityPercent/100.0f;
}

bool
VrUsesSnapTurn(void)
{
	LoadVrSettings();
	return gQuestTurnMode == QUEST_TURN_SNAP;
}

float
VrSmoothTurnScale(void)
{
	LoadVrSettings();
	return (float)gQuestTurnSensitivityPercent/100.0f;
}

int
VrSnapTurnAngleDegrees(void)
{
	LoadVrSettings();
	return gQuestSnapTurnAngleDegrees;
}

float
VrStickDeadzone(void)
{
	LoadVrSettings();
	return VrStickResponse::ClampDeadzone(gStickDeadzonePercent * 0.01f);
}

float
VrStickResponseCurve(void)
{
	LoadVrSettings();
	return VrStickResponse::ClampCurveExponent(gStickResponseCurvePercent * 0.01f);
}

bool
VrSouthpawEnabled(void)
{
	LoadVrSettings();
	return gSouthpawMode != 0;
}

float
VrHapticStrengthScale(void)
{
	LoadVrSettings();
	return clamp(gHapticStrengthPercent, 0, 200) * 0.01f;
}

bool
VrDrivingGripToggleEnabled(void)
{
	LoadVrSettings();
	return gDrivingGripToggle != 0;
}

bool
VrForegripToggleEnabled(void)
{
	LoadVrSettings();
	return gForegripToggle != 0;
}

bool
VrVehicleRemappingEnabled(void)
{
	LoadVrSettings();
	return gVehicleRemapping != 0;
}

void
ApplyVrComfortPreset(int presetId)
{
	LoadVrSettings();
	const VrComfortPresets::ComfortPresetId clamped = VrComfortPresets::ClampPreset(presetId);
	const VrComfortPresets::ComfortPresetValues p = VrComfortPresets::GetComfortPreset(clamped);
	gVrComfortPreset = int(clamped);
	gSeatedMode = p.seatedMode ? 1 : 0;
	gQuestTurnMode = p.snapTurn ? QUEST_TURN_SNAP : QUEST_TURN_SMOOTH;
	if(p.snapTurnDegrees >= 15 && p.snapTurnDegrees <= 90)
		gQuestSnapTurnAngleDegrees = p.snapTurnDegrees;
	if(p.smoothTurnSpeed > 0)
		gQuestTurnSensitivityPercent = clamp(p.smoothTurnSpeed * 2, 25, 300);
	gComfortVignette = p.vignetteEnabled ? 1 : 0;
	gComfortVignetteStrength = VrComfortVignette::ClampStrengthPercent(p.vignetteStrengthPercent);
	OculusVR::SetQuestPhysicalDrivingEnabled(p.physicalDriving);
	gQuestMovementOrientation = p.bodyRelativeMovement ?
		QUEST_MOVEMENT_ORIENTATION_BODY : QUEST_MOVEMENT_ORIENTATION_HEAD;
	LoadPersistentCutsceneModeSettings();
	gCutsceneMode = p.immersiveCutscenes ? 1 : 0;
	SavePersistentCutsceneModeSettings();
	SaveVrInteger("ComfortPreset", gVrComfortPreset);
	SaveVrInteger("SeatedMode", gSeatedMode);
	SaveVrInteger("TurnMode", gQuestTurnMode);
	SaveVrInteger("SnapTurnAngleDegrees", gQuestSnapTurnAngleDegrees);
	SaveVrInteger("TurnSensitivityPercent", gQuestTurnSensitivityPercent);
	SaveVrInteger("ComfortVignette", gComfortVignette);
	SaveVrInteger("ComfortVignetteStrength", gComfortVignetteStrength);
	SaveVrInteger("MovementOrientation", gQuestMovementOrientation);
	SaveVrInteger("CutsceneMode", gCutsceneMode);
}

bool
VrComfortVignetteEnabled(void)
{
	LoadVrSettings();
	return gComfortVignette != 0;
}

int
VrComfortVignetteStrengthPercent(void)
{
	LoadVrSettings();
	return VrComfortVignette::ClampStrengthPercent(gComfortVignetteStrength);
}

bool
VrSeatedModeEnabled(void)
{
	LoadVrSettings();
	return gSeatedMode != 0;
}

float
VrSeatedHeightOffsetMeters(void)
{
	LoadVrSettings();
	return clamp(gSeatedHeightOffsetCm, -40, 60) * 0.01f;
}

bool
VrPhysicalCrouchEnabled(void)
{
	LoadVrSettings();
	return gPhysicalCrouch != 0;
}

bool
VrVirtualStockEnabled(void)
{
	LoadVrSettings();
	return gVirtualStock != 0;
}

bool
VrAimSmoothingEnabled(void)
{
	LoadVrSettings();
	return gAimSmoothing != 0;
}

int
VrPadBinding(int source)
{
	LoadVrSettings();
	if(source < 0 || source >= VR_PAD_SOURCE_COUNT)
		return VR_PAD_TARGET_NONE;
	const auto ctrl = gVrProfileStore.EffectiveController();
	return gVrProfileStore.ActiveProfile(ctrl).bindings[source];
}

int
VrPadBindingForContext(int source, bool inVehicle)
{
	LoadVrSettings();
	if(source < 0 || source >= VR_PAD_SOURCE_COUNT)
		return VR_PAD_TARGET_NONE;
	const auto ctrl = gVrProfileStore.EffectiveController();
	return VrControllerProfiles::GetEffectiveBinding(
		gVrProfileStore.ActiveProfile(ctrl), source, inVehicle);
}

int
VrPadBindingDefault(int source)
{
	LoadVrSettings();
	if(source < 0 || source >= VR_PAD_SOURCE_COUNT)
		return VR_PAD_TARGET_NONE;
	const auto ctrl = gVrProfileStore.EffectiveController();
	return gVrProfileStore.DefaultProfile(ctrl).bindings[source];
}

float
VrScopeZoomFactor(void)
{
	// A physical optic magnifies only its lens. The 2D mode retains the
	// legacy main-view zoom; the physical mode requests an offscreen pass.
	rw::vulkan::setPhysicalScopeWanted(
		OculusVR::IsTrackedScopeActive() &&
		OculusVR::GetQuestScopeAimMode() == 2 &&
		OculusVR::GetTrackedScopeWeaponType() == WEAPONTYPE_SNIPERRIFLE);
	if(!OculusVR::IsTrackedScopeOverlayActive())
		return 1.0f;
	if(OculusVR::GetTrackedScopeWeaponType() == WEAPONTYPE_SNIPERRIFLE)
		return 2.5f;
	return 1.0f;
}


} // namespace androidgame
