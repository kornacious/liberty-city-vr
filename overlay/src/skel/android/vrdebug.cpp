// VR debug/settings state storage, menu navigation/input controller, and
// visibility rules. Persistence, page rendering, public getters, and
// RendererSettings live in VrSettingsPersistence.cpp, VrMenuPages.cpp,
// VrPublicApi.cpp, and VrRendererSettings.cpp.

#include "common.h"
#include "VrDebugInternal.h"

bool gDebugVisible;
int gDebugFps;
int gProfilerDisplayMode; // 0: off, 1: full, 2: minimal, 3: rendering details
double gDebugPreviousFrameMs;
float gDebugSmoothedFrameMs;
bool gTouchRecenterShortcutDown;
VrControllerProfiles::ProfileStore gVrProfileStore;
bool gVrControlsDeleteArmed;
int gVrDiagramLegendMode = VrControllerDiagram::LEGEND_ON_FOOT;
int gVrDiagramSelection;
bool gVrLeftTrackpadWasDown;
bool gVrRightTrackpadWasDown;
bool gVrMenuVisible;
bool gSettingsFromFrontend;
bool gSettingsReleaseGate;
bool gVrMenuShortcutDown;
bool gVrCheatShortcutDown;
bool gVrReplayShortcutDown;
bool gVrMenuSelectDown;
bool gVrMenuBackDown;
int gVrMenuNavigateDirection;
double gVrMenuNavigateRepeatAt;
bool gVrMenuIncreaseDown;
bool gVrMenuDecreaseDown;
bool gVrCheatCycleDown;
double gVrMenuIncreaseRepeatAt;
double gVrMenuDecreaseRepeatAt;
double gVrMenuIncreaseHoldStart;
double gVrMenuDecreaseHoldStart;
bool gVrSettingsLoaded;
bool gViceCityColorEnabled = true;
int gSpatialAaMode = 1;
int gGenerateMipmaps = 1;
int gPs2AlphaTest = 0;
int gWorldLodMode = WorldLodPolicy::On;
int gLodFadeTransitions = 0;
int gFxaaIntegerStencil = 0;
int gOpaqueWorldAlphaFastPath = 1;
int gOpaqueOrderExperiment = 0;
int gOpaqueMeshBatch = 1;
int gStaticInstances = 1;
int gStaticSubmissionCache = 1;
int gStaticMeshCull = 1;
int gStaticArrayBatch = 1;
int gCrossArrayBatch = 1;
int gWorldBackface = 1;
int gWorldOcclusion = 1;
int gMaskedAlphaPassSkip = 1;
int gClassicFoliageCutout = 0;
int gFoveationLevel =
#ifdef __ANDROID__
	xrvk::FOVEATION_LEVEL_MEDIUM;
#else
	xrvk::FOVEATION_LEVEL_OFF;
#endif
int gSpaceWarp = 0;
int gEyeTrackedFoveation = 1;
int gCompositorSharpening = xrvk::COMPOSITOR_SHARPENING_NORMAL;
int gCurvedTheater = 1;
int gVisibilityMask = 1;
int gDepthLayerSubmit = 0;
int gDynamicLights = 0;
int gDynamicLightIntensity = 100;
int gDynamicLightGlowIntensity = 100;
int gDynamicLightMax = 4;
int gSunShadows = 0;
#ifdef __ANDROID__
int gWetRoadPuddles = 0;
int gMaxAnisotropy = 4;
#else
int gWetRoadPuddles = 1;
int gMaxAnisotropy = 16;
#endif
int gHdrBloom = 0;
int gRcasSharpening = 0;
int gCarReflections = 0;
int gNeoEffects = 1;
int gNeoDroplets = 0;
int gCarReflectionIntensity = 100;
int gCarReflectionSsr = 100;
int gCarReflectionSsrDistance = 0;
int gModernWater = 0;
int gWaterWaves = 100;
int gWaterSpeed = 80;
int gWaterDistortion = 55;
int gWaterReflection = 80;
int gWaterSheen = 100;
int gWaterGlint = 100;
int gWaterSparks = 100;
int gCarReflectionScale = 1;
int gRenderDiagnostics;
int gFoliageSoftness;
int gCutsceneCamera;
char gCutsceneCameraScene[32];
bool gCutsceneCycleDown;
bool gCutsceneStoreDown;
bool gCutsceneAnchorCalibrationChordDown;
bool gCutsceneAnchorSaveDown;
bool gCutsceneAnchorCancelDown;
bool gCutsceneAnchorConsumeUntilRelease;
double gCutsceneAnchorLastAdjustMs;
char gCutsceneAnchorNotice[64];
double gCutsceneAnchorNoticeUntilMs;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
bool gQuestQuickTestStart;
#endif
int gQuestRenderScalePercent = 100;
int gQuestSgsrMode = rw::vulkan::SGSR_OFF;
int gQuestMsaaSamples = 1;
int gOcclusionCullingMode = VR_OCCLUSION_CULLING_AUTHORED;
bool gGameplayHudEnabled = true;
bool gDistanceFog = true;
int gAmmoColour[3] = { 90, 235, 120 };
bool gWristPanelOn[WRIST_PANEL_COUNT] = { false, false, false, false };
bool gWristPanelUnderside[WRIST_PANEL_COUNT] = { true, true, false, false };
int gWristPanelHand[WRIST_PANEL_COUNT] = { 0, 1, 1, 1 };
bool gWristPanelGaze = true;
int gWristPanelGazeRangeCm = 60;
bool gWristPanelsInVehicle;
int gWristAlong[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
int gWristAcross[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
int gWristLift[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
int gWristPitch[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
int gWristYaw[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
int gWristRoll[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
int gWristSize[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
bool gWristContextOwned[WRIST_PANEL_COUNT][WRIST_CONTEXT_COUNT];
int gVrWristContextEdit;
bool gHudWeaponPanel = true;
bool gHudClock = true;
HudNotificationSetting gHudNotifications[] = {
	{ "AREA NAME", "HudAreaName", true },
	{ "VEHICLE NAME", "HudVehicleName", true },
	{ "MISSION START TITLE", "HudMissionTitle", true },
	{ "MISSION PASSED", "HudMissionPassed", true },
	{ "GAMEPLAY TIPS", "HudTips", true },
	{ "RADIO STATION NAME", "HudRadioStation", true },
};
static_assert(ARRAY_SIZE(gHudNotifications) == kHudNotificationCount,
	"Every HUD notification needs a setting");
int gHudWidthPercent = 100;
int gHudScalePercent = 130;
int gHudOffsetXCm;
int gHudOffsetYCm;
int gQuestMovementOrientation = 1;
int gQuestHeadBobbing = 0;
int gQuestRefreshRateHz = 72;
int gQuestTurnMode;
int gQuestTurnSensitivityPercent = 100;
int gQuestHeadSteeringSensitivityPercent = 50;
int gQuestSnapTurnAngleDegrees = 30;
int gVrComfortPreset = VrComfortPresets::COMFORT_PRESET_STANDARD;
int gComfortVignette = 0;
int gComfortVignetteStrength = VrComfortVignette::kDefaultStrengthPercent;
int gSeatedMode = 0;
int gSeatedHeightOffsetCm = 0;
int gPhysicalCrouch = 1;
int gVirtualStock = 0;
int gAimSmoothing = 0;
int gStickDeadzonePercent = VrStickResponse::kDefaultDeadzonePercent;
int gStickResponseCurvePercent = VrStickResponse::kDefaultCurvePercent;
int gSouthpawMode = 0;
int gHapticStrengthPercent = 100;
int gDrivingGripToggle = 0;
int gForegripToggle = 0;
int gVehicleRemapping = 0;
int gVrMenuPage;
int gVrMenuSelection;
int gVrPdaSelection;
bool gPdaPendingAction;
int gPdaPendingMode;
int gVrGraphicsSelection;
int gVrVisualizationSelection;
int gVrOptimizationSelection;
int gVrLightingSelection;
int gVrWaterSelection;
int gVrWeaponsSelection;
int gVrHudSelection;
int gVrHudNotificationSelection;
int gVrWristRadarSelection;
bool gVrWristCalibrationTurbo;
bool gVrWristCalibrationTurboDown;
int gVrWristPanelEdit;
int gVrTrafficSelection;
int gVrRagdollSelection;
int gVrDeformationSelection;
int gVrModelAssetsSelection;
int gVrTriPackSelection;
bool gVrTriPackSaveFailed;
bool gVrUpstateAvailable, gVrUpstateRequested, gVrUpstateSaveFailed;
int gVrCheatSelection;
int gVrSpawnVehiclePage;
bool gVrSpawnInsideVehicle;
int gVrCheatCategory = -1;
int gVrCheatCategorySelection;
int gVrVehicleSelection;
int gVrVehicleSubpage;
int gVrRadioSelection;
int gVrVehicleCalibrationSelection;
int gVrVehicleCalibrationHand;
int gVrLocomotionSelection;
int gVrHeadCalibrationSelection;
QuestHeadCalibration::Settings gXboxHeadFit;
bool gXboxHeadFitLoaded;
char gXboxHeadFitNotice[96];
int gVrControlsSelection;
int gVrCalibrationSelection;
int gVrCalibrationHand = 1;
int gVrCalibrationGroup = -1;
bool gVrCalibrationTurbo;
bool gVrCalibrationTurboDown;
char gVrCalibrationNotice[96];
int gVrHolsterSelection;
bool gVrWelcomePending;
bool gVrWelcomeFirstRun;
bool gVrAboutDismissArmed;
bool gVrAboutReleaseGate;
bool gVrWelcomeBaselineValid;
CVector gVrWelcomeBaseline;
int gVrCheatStatusFrames;
char gVrCheatStatus[48];
int gVrMissionCategory = -1;
int gVrMissionCategorySelection;
int gVrMissionSelection;
int gTrafficPedPercent = 100;
int gTrafficCarPercent = 100;
int gRagdolls;
int gQuestCpuPerformanceMode;
int gQuestCpuPerformanceSavedMode;
int gQuestGpuPerformanceMode = 1; // SUSTAINED; enum is declared below.



int gVrSpeedometerReturnPage = VR_MENU_PAGE_VEHICLE;

bool
androidgame::VrStickLookBehindEnabled(void)
{
	androidgame::LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	return gVrProfileStore.ActiveProfile(ctrl).stickLookBehind;
}
bool
androidgame::VrStickCrouchEnabled(void)
{
	androidgame::LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	return gVrProfileStore.ActiveProfile(ctrl).stickCrouch;
}
extern void ResetQuestPhysicalCrouchBaseline(void);
void
androidgame::VrRecenterView(void)
{
	rw::vulkan::setFirstPersonAnchor(nil, 0.0f, 0, 0);
	OculusVR::ResetQuestDrivingInteraction();
	ResetQuestPhysicalCrouchBaseline();
}

namespace androidgame {

static void
LoadXboxHeadFit()
{
	if(gXboxHeadFitLoaded) return;
	gXboxHeadFitLoaded=true;
	for(int i=0;i<QuestHeadCalibration::VALUE_COUNT;++i){
		const char *key=QuestHeadCalibration::Key(i);
		gXboxHeadFit.value[i]=QuestHeadCalibration::Limit(i,(int)(int32)
			GetPrivateProfileIntA("VR",key,QuestHeadCalibration::Factory(i),".\\vr_settings.ini"));
		char savedKey[80]; snprintf(savedKey,sizeof(savedKey),"%sDefault",key);
		gXboxHeadFit.saved[i]=QuestHeadCalibration::Limit(i,(int)(int32)
			GetPrivateProfileIntA("VR",savedKey,QuestHeadCalibration::Factory(i),".\\vr_settings.ini"));
	}
}

static void
SaveXboxHeadFit(bool saveDefault=false)
{
	for(int i=0;i<QuestHeadCalibration::VALUE_COUNT;++i){
		const char *key=QuestHeadCalibration::Key(i);
		SaveVrInteger(key,gXboxHeadFit.value[i]);
		if(saveDefault){
			char savedKey[80]; snprintf(savedKey,sizeof(savedKey),"%sDefault",key);
			SaveVrInteger(savedKey,gXboxHeadFit.saved[i]);
		}
	}
}

const char *
VrPadSourceName(int source)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	return VrControllerProfiles::InputLabel(ctrl, source);
}

const char *
VrPadTargetName(int target)
{
	return VrControllerProfiles::ActionTargetName(target);
}

void
FormatControllerSelectorLabel(char *out, size_t cap)
{
	const auto mode = gVrProfileStore.SelectionMode();
	if(mode == VrControllerProfiles::CONTROLLER_SELECT_AUTO){
		const auto &det = VrControllerProfiles::GetControllerDescriptor(
			gVrProfileStore.DetectedController());
		snprintf(out, cap, "AUTO (%s)", det.displayName);
	}else{
		const auto &eff = VrControllerProfiles::GetControllerDescriptor(
			gVrProfileStore.EffectiveController());
		snprintf(out, cap, "%s", eff.displayName);
	}
}

void
VrNotifyDetectedController(int controllerType, bool known)
{
	LoadVrSettings();
	gVrProfileStore.SetDetectedController(
		VrControllerProfiles::ClampControllerType(controllerType), known);
}

void
VrResolveActivePadInput(PadInput &pad)
{
	LoadVrSettings();
	pad.rawLeftGrip = pad.leftGrip;
	pad.rawRightGrip = pad.rightGrip;
	pad.rawMenu = pad.menu;

	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
	const auto &desc = VrControllerProfiles::GetControllerDescriptor(ctrl);

	gVrLeftTrackpadWasDown = VrControllerProfiles::EvaluateTrackpadClick(
		gVrLeftTrackpadWasDown, pad.leftTrackpadForce,
		profile.trackpadForceThresholdPercent);
	gVrRightTrackpadWasDown = VrControllerProfiles::EvaluateTrackpadClick(
		gVrRightTrackpadWasDown, pad.rightTrackpadForce,
		profile.trackpadForceThresholdPercent);
	pad.leftTrackpadClick = gVrLeftTrackpadWasDown;
	pad.rightTrackpadClick = gVrRightTrackpadWasDown;

	pad.leftGrip = VrControllerProfiles::ComputeEffectiveGrip(
		profile, pad.rawLeftGrip, pad.leftGripForce);
	pad.rightGrip = VrControllerProfiles::ComputeEffectiveGrip(
		profile, pad.rawRightGrip, pad.rightGripForce);

	auto sourcePressed = [&](int source) -> bool {
		switch(source){
		case VrControllerProfiles::INPUT_RIGHT_FACE_PRIMARY:   return pad.a;
		case VrControllerProfiles::INPUT_RIGHT_FACE_SECONDARY: return pad.b;
		case VrControllerProfiles::INPUT_LEFT_FACE_PRIMARY:    return pad.x;
		case VrControllerProfiles::INPUT_LEFT_FACE_SECONDARY:  return pad.y;
		case VrControllerProfiles::INPUT_LEFT_GRIP:            return pad.leftGrip >= 0.55f;
		case VrControllerProfiles::INPUT_RIGHT_GRIP:           return pad.rightGrip >= 0.55f;
		case VrControllerProfiles::INPUT_LEFT_STICK_CLICK:     return pad.leftStickClick;
		case VrControllerProfiles::INPUT_RIGHT_STICK_CLICK:    return pad.rightStickClick;
		case VrControllerProfiles::INPUT_LEFT_TRACKPAD_CLICK:  return pad.leftTrackpadClick;
		case VrControllerProfiles::INPUT_RIGHT_TRACKPAD_CLICK: return pad.rightTrackpadClick;
		case VrControllerProfiles::INPUT_LEFT_MENU:            return pad.rawMenu;
		default: return false;
		}
	};

	bool pausePressed = false;
	for(int src = 0; src < VrControllerProfiles::INPUT_SOURCE_COUNT; ++src){
		if((desc.supportedInputMask & VrControllerProfiles::InputBit(src)) == 0)
			continue;
		if(profile.bindings[src] == VrControllerProfiles::ACTION_PAUSE_MENU &&
		   sourcePressed(src)){
			pausePressed = true;
			break;
		}
	}
	if((VrMenuConsumesInput() || FrontEndMenuManager.m_bMenuActive) && pad.rawMenu)
		pausePressed = true;
	pad.menu = pausePressed;
}

int
VrGetEffectiveControllerType(void)
{
	LoadVrSettings();
	return static_cast<int>(gVrProfileStore.EffectiveController());
}

int
VrGetDetectedControllerType(void)
{
	LoadVrSettings();
	return static_cast<int>(gVrProfileStore.DetectedController());
}

bool
VrIsDetectedControllerKnown(void)
{
	LoadVrSettings();
	return gVrProfileStore.IsDetectedControllerKnown();
}

bool
VrControlsCanDeleteActiveProfile(void)
{
	LoadVrSettings();
	return gVrProfileStore.CanDeleteActiveProfile(gVrProfileStore.EffectiveController());
}

bool
VrControlsIsDeleteProfileRow(int rowIndex)
{
	LoadVrSettings();
	std::vector<VrControlsRow> rows;
	BuildVrControlsRows(rows);
	return rowIndex >= 0 && rowIndex < static_cast<int>(rows.size()) &&
	       rows[rowIndex].kind == VR_CTRL_ROW_DELETE_PROFILE;
}

const char *
VrControlsActiveProfileName(void)
{
	LoadVrSettings();
	return gVrProfileStore.ActiveProfile(gVrProfileStore.EffectiveController()).name.c_str();
}

bool
VrControlsDeleteActiveProfileConfirmed(void)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const bool ok = gVrProfileStore.DeleteActiveProfile(ctrl);
	if(ok){
		gVrProfileStore.Save(VrProfilesIniPath());
		gVrControlsDeleteArmed = false;
	}
	return ok;
}

void
VrDiagramCycleController(int direction)
{
	LoadVrSettings();
	const int cur = static_cast<int>(gVrProfileStore.EffectiveController());
	const int step = direction < 0 ? -1 : 1;
	const int next = (cur + VrControllerProfiles::CONTROLLER_COUNT + step) %
	                 VrControllerProfiles::CONTROLLER_COUNT;
	gVrProfileStore.SetSelectionMode(
		static_cast<VrControllerProfiles::ControllerSelectionMode>(next + 1));
	gVrProfileStore.Save(VrProfilesIniPath());
}

void
VrDiagramCycleProfile(int direction)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	if(gVrProfileStore.CycleActiveProfile(ctrl, direction))
		gVrProfileStore.Save(VrProfilesIniPath());
}

void
VrDiagramToggleLegendMode(void)
{
	gVrDiagramLegendMode =
		(gVrDiagramLegendMode == VrControllerDiagram::LEGEND_ON_FOOT) ?
		VrControllerDiagram::LEGEND_VEHICLE :
		VrControllerDiagram::LEGEND_ON_FOOT;
}

void
CopyMenuText(char *destination, int capacity, const char *source)
{
	if(capacity <= 0)
		return;
	if(!source)
		source = "UNKNOWN";
	const int maxCharacters = capacity-1;
	int count = (int)strlen(source);
	if(count <= maxCharacters){
		memcpy(destination, source, count+1);
		return;
	}
	if(maxCharacters <= 3){
		destination[0] = '\0';
		return;
	}
	memcpy(destination, source, maxCharacters-3);
	memcpy(destination+maxCharacters-3, "...", 4);
}

double
MonotonicMilliseconds(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec*1000.0+ts.tv_nsec/1e6;
}

static bool
MenuRepeatPulse(bool down, bool &wasDown, double &repeatAt,
	double &holdStart, double now,
                bool allowRepeat)
{
	if(!down){
		wasDown = false;
		repeatAt = 0.0;
		holdStart = 0.0;
		return false;
	}
	if(!wasDown){
		wasDown = true;
		holdStart = now;
		repeatAt = now+420.0;
		return true;
	}
	if(!allowRepeat)
		return false;
	if(now >= repeatAt){
		repeatAt = now+85.0;
		return true;
	}
	return false;
}

static int
MenuRepeatMagnitude(bool down, double holdStart, double now)
{
	if(!down || holdStart <= 0.0)
		return 1;
	const double held = now-holdStart;
	return held >= 3500.0 ? 10 : (held >= 1500.0 ? 3 : 1);
}

// Navigation needs two things at once: a deliberate tap must always move one
// row, while a held stick must eventually scroll long lists such as CHEATS.
// Separate engage/release thresholds prevent Touch-stick noise around a single
// threshold from manufacturing extra taps.
static int
MenuNavigationPulse(float axis, double now)
{
	const float engage = 0.68f;
	const float release = 0.34f;
	int requested = axis >= engage ? -1 : (axis <= -engage ? 1 : 0);

	if(gVrMenuNavigateDirection == 0){
		if(requested == 0)
			return 0;
		gVrMenuNavigateDirection = requested;
		gVrMenuNavigateRepeatAt = now+430.0;
		return requested;
	}

	if(Abs(axis) <= release){
		gVrMenuNavigateDirection = 0;
		gVrMenuNavigateRepeatAt = 0.0;
		return 0;
	}

	// A deliberate reversal is a new navigation edge even if the stick crossed
	// the centre too quickly for a rendered frame to observe the release band.
	if(requested != 0 && requested != gVrMenuNavigateDirection){
		gVrMenuNavigateDirection = requested;
		gVrMenuNavigateRepeatAt = now+430.0;
		return requested;
	}

	if(now >= gVrMenuNavigateRepeatAt){
		gVrMenuNavigateRepeatAt = now+110.0;
		return gVrMenuNavigateDirection;
	}
	return 0;
}

static void
ResetMenuNavigationRepeat(void)
{
	gVrMenuNavigateDirection = 0;
	gVrMenuNavigateRepeatAt = 0.0;
}

static void
OpenRagdollMenu(void)
{
	gVrMenuPage = VR_MENU_PAGE_RAGDOLL;
	gVrRagdollSelection = VR_RAGDOLL_ENABLED;
	ResetMenuNavigationRepeat();
}

static void
ReturnFromRagdollMenu(void)
{
	gVrMenuPage = VR_MENU_PAGE_TRAFFIC;
	gVrTrafficSelection = VR_TRAFFIC_RAGDOLLS;
	ResetMenuNavigationRepeat();
}

static void
AdjustRagdollMenuValue(int direction)
{
	switch(gVrRagdollSelection){
	case VR_RAGDOLL_ENABLED:
		gRagdolls = !VrRagdoll::IsEnabled();
		VrRagdoll::SetEnabled(gRagdolls);
		SaveVrInteger("Ragdolls", gRagdolls);
		break;
	case VR_RAGDOLL_BRAKING: {
		const int current = VrRagdoll::GetBrakePercent();
		const int step = current > 500 || (current == 500 && direction > 0) ? 100 : 25;
		const int next = current+direction*step;
		VrRagdoll::SetBrakePercent(current > 500 && direction < 0 ? Max(500,next) : next);
		SaveVrInteger("RagdollBrakePercent", VrRagdoll::GetBrakePercent());
		break;
	}
	case VR_RAGDOLL_GRIP:
		VrRagdoll::SetGripPercent(VrRagdoll::GetGripPercent()+direction*25);
		SaveVrInteger("RagdollGripPercent", VrRagdoll::GetGripPercent());
		break;
	case VR_RAGDOLL_WEIGHT:
		VrRagdoll::SetWeightPercent(VrRagdoll::GetWeightPercent()+direction*25);
		SaveVrInteger("RagdollWeightPercent", VrRagdoll::GetWeightPercent());
		break;
	case VR_RAGDOLL_SHOTS:
		VrRagdoll::SetShotPercent(VrRagdoll::GetShotPercent()+direction*25);
		SaveVrInteger("RagdollShotPercent", VrRagdoll::GetShotPercent());
		break;
	case VR_RAGDOLL_DEFAULTS:
		gRagdolls = 0;
		VrRagdoll::SetEnabled(false);
		SaveVrInteger("Ragdolls", 0);
		VrRagdoll::SetBrakePercent(200);
		VrRagdoll::SetGripPercent(150);
		VrRagdoll::SetShotPercent(100);
		VrRagdoll::SetWeightPercent(200);
		SaveVrInteger("RagdollBrakePercent", VrRagdoll::GetBrakePercent());
		SaveVrInteger("RagdollGripPercent", VrRagdoll::GetGripPercent());
		SaveVrInteger("RagdollShotPercent", VrRagdoll::GetShotPercent());
		SaveVrInteger("RagdollWeightPercent", VrRagdoll::GetWeightPercent());
		break;
	case VR_RAGDOLL_BACK:
		ReturnFromRagdollMenu();
		break;
	}
}

static void
OpenDeformationMenu(void)
{
	gVrMenuPage = VR_MENU_PAGE_DEFORMATION;
	gVrDeformationSelection = VR_DEFORMATION_ENABLED;
	ResetMenuNavigationRepeat();
}

static void
ReturnFromDeformationMenu(void)
{
	gVrMenuPage = VR_MENU_PAGE_TRAFFIC;
	gVrTrafficSelection = VR_TRAFFIC_VEHICLE_DEFORMATION;
	ResetMenuNavigationRepeat();
}

static void
SaveDeformationTuning(void)
{
	SaveVrInteger("VehicleDeformationStrengthPercent", VehicleDeformation::GetStrengthPercent());
	SaveVrInteger("VehicleDeformationRadiusPercent", VehicleDeformation::GetRadiusPercent());
	SaveVrInteger("VehicleDeformationMaxDentCm", VehicleDeformation::GetMaxDentCentimeters());
	SaveVrInteger("VehicleDeformationThresholdPercent", VehicleDeformation::GetThresholdPercent());
}

static void
AdjustDeformationMenuValue(int direction)
{
	switch(gVrDeformationSelection){
	case VR_DEFORMATION_ENABLED:
		VehicleDeformation::SetVehicleDeformationEnabled(!VehicleDeformation::IsVehicleDeformationEnabled());
		SaveVrInteger("VehicleDeformation", VehicleDeformation::IsVehicleDeformationEnabled() ? 1 : 0);
		break;
	case VR_DEFORMATION_STRENGTH:
		VehicleDeformation::SetStrengthPercent(VehicleDeformation::GetStrengthPercent()+direction*25);
		SaveVrInteger("VehicleDeformationStrengthPercent", VehicleDeformation::GetStrengthPercent());
		break;
	case VR_DEFORMATION_RADIUS:
		VehicleDeformation::SetRadiusPercent(VehicleDeformation::GetRadiusPercent()+direction*10);
		SaveVrInteger("VehicleDeformationRadiusPercent", VehicleDeformation::GetRadiusPercent());
		break;
	case VR_DEFORMATION_MAX_DENT:
		VehicleDeformation::SetMaxDentCentimeters(VehicleDeformation::GetMaxDentCentimeters()+direction*2);
		SaveVrInteger("VehicleDeformationMaxDentCm", VehicleDeformation::GetMaxDentCentimeters());
		break;
	case VR_DEFORMATION_THRESHOLD:
		VehicleDeformation::SetThresholdPercent(VehicleDeformation::GetThresholdPercent()+direction*25);
		SaveVrInteger("VehicleDeformationThresholdPercent", VehicleDeformation::GetThresholdPercent());
		break;
	case VR_DEFORMATION_DEFAULTS:
		VehicleDeformation::SetVehicleDeformationEnabled(false);
		SaveVrInteger("VehicleDeformation", 0);
		VehicleDeformation::ResetTuning();
		SaveDeformationTuning();
		break;
	case VR_DEFORMATION_BACK:
		ReturnFromDeformationMenu();
		break;
	}
}

int
QuestWeaponSettingForWeaponItem(int item)
{
	switch(item){
	case VR_WEAPONS_HANDS: return 0;
	case VR_WEAPONS_LASER: return 1;
	case VR_WEAPONS_HOLSTER_HIGHLIGHTS: return 2;
	case VR_WEAPONS_MANUAL_RELOAD: return 3;
	case VR_WEAPONS_PISTOL_FIRE: return 6;
	case VR_WEAPONS_SCOPE_AIM: return 4;
	case VR_WEAPONS_GRIP_LOCK: return 5;
	default: return -1;
	}
}

void
OpenCheatMenu(void)
{
	gVrMenuPage = VR_MENU_PAGE_CHEATS;
	gVrCheatCategory = -1;
	gVrCheatCategorySelection = 0;
	gVrCheatSelection = 0;
	gVrCheatStatusFrames = 0;
	ResetMenuNavigationRepeat();
}

static void
ReturnFromCheatMenu(void)
{
	if(gVrCheatCategory >= 0){
		gVrCheatCategorySelection = gVrCheatCategory;
		gVrCheatCategory = -1;
	}else{
		gVrMenuPage = VR_MENU_PAGE_SETTINGS;
		gVrMenuSelection = VR_MAIN_CHEATS;
	}
	gVrCheatStatusFrames = 0;
	ResetMenuNavigationRepeat();
}

int
SpawnVehiclePageCount(void)
{
	return Max(1, (GetVrSpawnVehicleCount()+VR_SPAWN_VEHICLES_PER_PAGE-1)/VR_SPAWN_VEHICLES_PER_PAGE);
}

int
SpawnVehiclePageSize(void)
{
	return Max(0, Min((int)VR_SPAWN_VEHICLES_PER_PAGE, GetVrSpawnVehicleCount()-gVrSpawnVehiclePage*VR_SPAWN_VEHICLES_PER_PAGE));
}

bool
CycleQuestCheatMenuSelection(int direction)
{
	if(gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR){
		if(direction == 0) return false;
		const int pages = SpawnVehiclePageCount();
		gVrSpawnVehiclePage = (gVrSpawnVehiclePage+pages+(direction > 0 ? 1 : -1))%pages;
		gVrCheatSelection = 0;
		return true;
	}
	const int source = VrCheatMenu::SourceIndex(gVrCheatCategory,
		gVrCheatSelection, GetVrCheatCount());
	if(source < 0 || !CycleVrCheatSelection(source, direction))
		return false;
	snprintf(gVrCheatStatus, sizeof(gVrCheatStatus), "MODEL SELECTED");
	gVrCheatStatusFrames = 60;
	return true;
}

static void
ActivateQuestCheatMenuSelection(void)
{
	if(gVrCheatCategory < 0){
		if(gVrCheatCategorySelection == VrCheatMenu::CATEGORY_COUNT){
			gVrMenuPage = VR_MENU_PAGE_MISSIONS;
			gVrMissionCategory = -1;
			gVrMissionCategorySelection = 0;
			gVrMissionSelection = 0;
		}else if(gVrCheatCategorySelection == VrCheatMenu::CATEGORY_COUNT+1){
			ReturnFromCheatMenu();
		}else if(gVrCheatCategorySelection >= 0 &&
		         gVrCheatCategorySelection < VrCheatMenu::CATEGORY_COUNT){
			gVrCheatCategory = gVrCheatCategorySelection;
			gVrSpawnVehiclePage = 0;
			gVrCheatSelection = 0;
		}
		gVrCheatStatusFrames = 0;
		ResetMenuNavigationRepeat();
		return;
	}
	if(gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR){
		const int vehicles = SpawnVehiclePageSize();
		if(gVrCheatSelection == 0){
			gVrSpawnInsideVehicle = !gVrSpawnInsideVehicle;
		}else if(gVrCheatSelection > 0 && gVrCheatSelection <= vehicles){
			const int model = GetVrSpawnVehicleModel(gVrSpawnVehiclePage*VR_SPAWN_VEHICLES_PER_PAGE+gVrCheatSelection-1);
			const bool spawned = SpawnVrVehicle(model, gVrSpawnInsideVehicle);
			snprintf(gVrCheatStatus, sizeof(gVrCheatStatus), "%s",
				spawned ? "VEHICLE SPAWNED" : "UNAVAILABLE RIGHT NOW");
			gVrCheatStatusFrames = 120;
		}
		return;
	}
	const int source = VrCheatMenu::SourceIndex(gVrCheatCategory,
		gVrCheatSelection, GetVrCheatCount());
	if(source < 0 && gVrCheatCategory != VrCheatMenu::WEAPONS) return;
	const bool activated = gVrCheatCategory == VrCheatMenu::WEAPONS && gVrCheatSelection > 0 ?
		VrCheatWeapons::Give(FindPlayerPed(), gVrCheatSelection-1) : ActivateVrCheat(source);
	snprintf(gVrCheatStatus, sizeof(gVrCheatStatus), "%s",
		activated ? "CHEAT ACTIVATED" : "UNAVAILABLE RIGHT NOW");
	gVrCheatStatusFrames = 120;
}

int *
CurrentMenuSelection(void)
{
	static int simulationSelection = 0;
	static int audioSelection = 0;
	static int languageSelection = 0;
	static int speedometerSelection = 0;
	static int mirrorSelection = 0;
	switch(gVrMenuPage){
	case VR_MENU_PAGE_SIMULATION: return &simulationSelection;
	case VR_MENU_PAGE_AUDIO: return &audioSelection;
	case VR_MENU_PAGE_LANGUAGE: return &languageSelection;
	case VR_MENU_PAGE_GRAPHICS: return &gVrGraphicsSelection;
	case VR_MENU_PAGE_VISUALIZATION: return &gVrVisualizationSelection;
	case VR_MENU_PAGE_OPTIMIZATIONS: return &gVrOptimizationSelection;
	case VR_MENU_PAGE_LIGHTING: return &gVrLightingSelection;
	case VR_MENU_PAGE_WATER: return &gVrWaterSelection;
	case VR_MENU_PAGE_WEAPONS: return &gVrWeaponsSelection;
	case VR_MENU_PAGE_HUD: return &gVrHudSelection;
	case VR_MENU_PAGE_HUD_NOTIFICATIONS: return &gVrHudNotificationSelection;
	case VR_MENU_PAGE_WRIST_RADAR: return &gVrWristRadarSelection;
	case VR_MENU_PAGE_TRAFFIC: return &gVrTrafficSelection;
	case VR_MENU_PAGE_RAGDOLL: return &gVrRagdollSelection;
	case VR_MENU_PAGE_DEFORMATION: return &gVrDeformationSelection;
	case VR_MENU_PAGE_MODEL_ASSETS: return &gVrModelAssetsSelection;
	case VR_MENU_PAGE_TRI_PACK: return &gVrTriPackSelection;
	case VR_MENU_PAGE_RADIO: return &gVrRadioSelection;
	case VR_MENU_PAGE_PDA: return &gVrPdaSelection;
	case VR_MENU_PAGE_SPEEDOMETER: return &speedometerSelection;
	case VR_MENU_PAGE_MIRRORS: return &mirrorSelection;
	case VR_MENU_PAGE_VEHICLE: return &gVrVehicleSelection;
	case VR_MENU_PAGE_VEHICLE_CALIBRATION:
		return &gVrVehicleCalibrationSelection;
	case VR_MENU_PAGE_LOCOMOTION: return &gVrLocomotionSelection;
	case VR_MENU_PAGE_HEAD_CALIBRATION: return &gVrHeadCalibrationSelection;
	case VR_MENU_PAGE_CONTROLS: return &gVrControlsSelection;
	case VR_MENU_PAGE_CONTROLLER_DIAGRAM: return &gVrDiagramSelection;
	case VR_MENU_PAGE_CALIBRATION: return &gVrCalibrationSelection;
	case VR_MENU_PAGE_HOLSTERS: return &gVrHolsterSelection;
	case VR_MENU_PAGE_CHEATS:
		return gVrCheatCategory < 0 ?
			&gVrCheatCategorySelection : &gVrCheatSelection;
	case VR_MENU_PAGE_MISSIONS:
		return gVrMissionCategory < 0 ?
			&gVrMissionCategorySelection : &gVrMissionSelection;
	default: return &gVrMenuSelection;
	}
}

int
CurrentMenuItemCount(void)
{
	switch(gVrMenuPage){
	case VR_MENU_PAGE_SIMULATION: return SimulationReplayMenuRows;
	case VR_MENU_PAGE_AUDIO: return QuestGameSettings::AudioCount;
	case VR_MENU_PAGE_LANGUAGE: return QuestGameSettings::LanguageCount;
	case VR_MENU_PAGE_SETTINGS: return VR_MAIN_ITEM_COUNT;
	case VR_MENU_PAGE_GRAPHICS: return VR_GRAPHICS_ITEM_COUNT;
	case VR_MENU_PAGE_VISUALIZATION: return VR_VIZ_ITEM_COUNT;
	case VR_MENU_PAGE_OPTIMIZATIONS: return VR_OPT_ITEM_COUNT;
	case VR_MENU_PAGE_LIGHTING: return VR_LIGHTING_ITEM_COUNT;
	case VR_MENU_PAGE_WATER: return VR_WATER_ITEM_COUNT;
	case VR_MENU_PAGE_WEAPONS: return VR_WEAPONS_ITEM_COUNT;
	case VR_MENU_PAGE_HUD: return VR_HUD_ITEM_COUNT;
	case VR_MENU_PAGE_HUD_NOTIFICATIONS: return kHudNotificationCount+1;
	case VR_MENU_PAGE_WRIST_RADAR: return VR_WRIST_ITEM_COUNT;
	case VR_MENU_PAGE_TRAFFIC: return VR_TRAFFIC_ITEM_COUNT;
	case VR_MENU_PAGE_RAGDOLL: return VR_RAGDOLL_ITEM_COUNT;
	case VR_MENU_PAGE_DEFORMATION: return VR_DEFORMATION_ITEM_COUNT;
	case VR_MENU_PAGE_MODEL_ASSETS: return VR_MODEL_ASSETS_ITEM_COUNT;
	case VR_MENU_PAGE_TRI_PACK: return 11;
	case VR_MENU_PAGE_RADIO: return QuestRadio::MenuRows;
	case VR_MENU_PAGE_PDA: return QuestPda::MenuRows;
	case VR_MENU_PAGE_SPEEDOMETER: return QuestSpeedometer::MenuRows;
	case VR_MENU_PAGE_MIRRORS: return QuestVehicleMirrors::MenuRows;
	case VR_MENU_PAGE_VEHICLE: return VR_VEHICLE_ITEM_COUNT;
	case VR_MENU_PAGE_VEHICLE_CALIBRATION:
		return Max(1,
			OculusVR::GetQuestVehicleCalibrationItemCount()+1);
	case VR_MENU_PAGE_LOCOMOTION: return VR_LOCOMOTION_ITEM_COUNT;
	case VR_MENU_PAGE_HEAD_CALIBRATION: return QuestHeadCalibration::COUNT;
	case VR_MENU_PAGE_CONTROLS: {
		std::vector<VrControlsRow> rows;
		BuildVrControlsRows(rows);
		return static_cast<int>(rows.size());
	}
	case VR_MENU_PAGE_CONTROLLER_DIAGRAM: return 1;
	case VR_MENU_PAGE_CALIBRATION: return VrWeaponCalibrationMenu::Count(gVrCalibrationGroup);
	case VR_MENU_PAGE_HOLSTERS:
		return OculusVR::GetQuestHolsterPointCount()+3;
	case VR_MENU_PAGE_CHEATS:
		return gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR ? SpawnVehiclePageSize()+1 :
			gVrCheatCategory < 0 ? VrCheatMenu::CATEGORY_COUNT+2 :
			gVrCheatCategory == VrCheatMenu::WEAPONS ? 1+VrCheatWeapons::Count() :
			VrCheatMenu::Count(gVrCheatCategory, GetVrCheatCount());
	case VR_MENU_PAGE_MISSIONS:
		return Max(1, gVrMissionCategory < 0 ?
			GetVrMissionCategoryCount() :
			GetVrMissionCount(gVrMissionCategory));
	default: return 1;
	}
}

// Rows that cannot do anything in the current configuration are not drawn and
// cannot be reached: a wrist placement under CLASSIC, or a steering wheel
// under a DEFAULT view, is a control with nothing behind it.
bool
IsSimulationReplayAvailable(void)
{
	// Replay records and profiles the live world; frontend settings pause it.
	return gGameState == GS_PLAYING_GAME && !FrontEndMenuManager.m_bGameNotLoaded &&
		!FrontEndMenuManager.m_bMenuActive;
}

bool
IsFrontendMenuItemVisible(int page, int item)
{
	switch(page) {
	case VR_MENU_PAGE_CALIBRATION: case VR_MENU_PAGE_HEAD_CALIBRATION:
	case VR_MENU_PAGE_WRIST_RADAR: case VR_MENU_PAGE_VEHICLE_CALIBRATION:
	case VR_MENU_PAGE_HOLSTERS: case VR_MENU_PAGE_CHEATS:
	case VR_MENU_PAGE_MISSIONS: case VR_MENU_PAGE_SIMULATION: case VR_MENU_PAGE_ABOUT: return false;
	case VR_MENU_PAGE_SETTINGS:
		return item != VR_MAIN_HOLSTERS && item != VR_MAIN_CHEATS && item != VR_MAIN_ABOUT;
	case VR_MENU_PAGE_GRAPHICS:
		return item != VR_GRAPHICS_PROFILER && item != VR_GRAPHICS_DIAGNOSTICS && item != VR_GRAPHICS_VISUALIZATION
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
			&& item != VR_GRAPHICS_CULL_VIZ && item != VR_GRAPHICS_QUICK_START
#endif
			;
	case VR_MENU_PAGE_OPTIMIZATIONS: return item != VR_OPT_SIMULATION;
	case VR_MENU_PAGE_WEAPONS: return item != VR_WEAPONS_CALIBRATION && item != VR_WEAPONS_DUAL_WIELD;
	case VR_MENU_PAGE_HUD:
		return !(item >= VR_HUD_HORIZONTAL_SCALE && item <= VR_HUD_OFFSET_Y) &&
			item != VR_HUD_PANEL_HAND && item != VR_HUD_PANEL_SIDE && item != VR_HUD_PANEL_CALIBRATE;
	case VR_MENU_PAGE_LOCOMOTION:
		return item != VR_LOCOMOTION_HEAD_CALIBRATION && item != VR_LOCOMOTION_RECENTER;
	case VR_MENU_PAGE_VEHICLE:
		return !(item >= VR_VEHICLE_DEFAULT_SEAT_HEIGHT && item <= VR_VEHICLE_MODEL_SEAT_FORWARD) &&
			item != VR_VEHICLE_WHEEL_HAND_PULL_BACK && item != VR_VEHICLE_MODEL_WHEEL_VISIBLE &&
			item != VR_VEHICLE_CALIBRATION;
	case VR_MENU_PAGE_RADIO:
		return item == 0 || item == QuestRadio::BackRow-1 || item == QuestRadio::BackRow;
	case VR_MENU_PAGE_MIRRORS:
		return item == 0 || item == QuestVehicleMirrors::BackRow;
	case VR_MENU_PAGE_SPEEDOMETER:
		return item < QuestSpeedometer::FirstPlacementRow || item == QuestSpeedometer::BackRow;
	default: return true;
	}
}

bool
IsMenuItemVisible(int page, int item)
{
	if(page == VR_MENU_PAGE_WEAPONS && item == VR_WEAPONS_DUAL_WIELD)
		return false;
	if((FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) &&
	   !IsFrontendMenuItemVisible(page, item)) return false;
	if(page == VR_MENU_PAGE_OPTIMIZATIONS && item == VR_OPT_SIMULATION)
		return IsSimulationReplayAvailable();
	if(page == VR_MENU_PAGE_HUD){
		const int preset = CurrentHudPreset();
		switch(item){
		case VR_HUD_HORIZONTAL_SCALE:
		case VR_HUD_SCALE:
		case VR_HUD_OFFSET_X:
		case VR_HUD_OFFSET_Y:
		case VR_HUD_WEAPON_PANEL:
		case VR_HUD_CLOCK:
			return preset != VR_HUD_PRESET_IMMERSIVE;
		case VR_HUD_PANEL:
		case VR_HUD_PANEL_SHOW:
		case VR_HUD_PANEL_HAND:
		case VR_HUD_PANEL_SIDE:
		case VR_HUD_PANEL_GAZE:
		case VR_HUD_PANEL_CALIBRATE:
			return preset != VR_HUD_PRESET_CLASSIC;
		case VR_HUD_PANEL_GAZE_RANGE:
			// Nothing to set a range for while everything is always up.
			return preset != VR_HUD_PRESET_CLASSIC && gWristPanelGaze;
		case VR_HUD_WRIST_IN_VEHICLE:
			return preset != VR_HUD_PRESET_CLASSIC;
		}
		return true;
	}
	if(page == VR_MENU_PAGE_WRIST_RADAR){
		if(item == VR_WRIST_COLOUR_RED || item == VR_WRIST_COLOUR_GREEN ||
		   item == VR_WRIST_COLOUR_BLUE)
			return gVrWristPanelEdit == WRIST_PANEL_AMMO;
		if(gVrWristContextEdit == WRIST_CONTEXT_DEFAULT)
			return true;
		// A vehicle panel is bolted to the control centre. Its hand, the
		// wrist side it is worn on and the panel rotations have nothing to
		// act on there.
		switch(item){
		case VR_WRIST_CONTEXT:
		case VR_WRIST_ALONG:
		case VR_WRIST_ACROSS:
		case VR_WRIST_LIFT:
		case VR_WRIST_PITCH:
		case VR_WRIST_YAW:
		case VR_WRIST_ROLL:
		case VR_WRIST_SIZE:
		case VR_WRIST_RESET:
		case VR_WRIST_BACK:
			return true;
		}
		return false;
	}
	if(page == VR_MENU_PAGE_MIRRORS) return QuestVehicleMirrors::MenuRowVisible(item);
	if(page == VR_MENU_PAGE_VEHICLE){
		const bool controlItem = (item >= VR_VEHICLE_MOTION_HAND &&
			item <= VR_VEHICLE_BIKE_THROW_RIDER) || item == VR_VEHICLE_CALIBRATION;
		if(item != VR_VEHICLE_KIND && item != VR_VEHICLE_PAGE &&
		   item != VR_VEHICLE_BACK && controlItem != (gVrVehicleSubpage == 1))
			return false;
		const int kind = OculusVR::GetQuestVehicleKind();
		const bool thirdPerson = OculusVR::IsQuestVehicleKindThirdPerson();
		const bool driven =
			!thirdPerson && !OculusVR::IsQuestVehicleKindDrivingDefault();
		const bool wheelKind = kind != 1;
		// A helm is the same wheel as a car's, so those rows serve both.
		const bool carDriven = driven && wheelKind;
		const bool bikeDriven = driven && !wheelKind;
		switch(item){
		case VR_VEHICLE_WINDOWS_VISIBLE:
		case VR_VEHICLE_DAMAGED_HOOD:
			return kind == 0 && !thirdPerson;
		case VR_VEHICLE_FORWARD_FIRE:
			return !driven && kind != 2;
		case VR_VEHICLE_WHEEL_VISIBLE:
		case VR_VEHICLE_MODEL_WHEEL_VISIBLE:
		case VR_VEHICLE_WHEEL_HAND_PULL_BACK:
			return carDriven;
		case VR_VEHICLE_BIKE_LOCK_HORIZON:
		case VR_VEHICLE_BIKE_THROTTLE:
		case VR_VEHICLE_BIKE_VISUAL_LEAN:
		case VR_VEHICLE_BIKE_VIEW_TILT:
		case VR_VEHICLE_BIKE_THROW_RIDER:
			return bikeDriven;
		case VR_VEHICLE_HANDLE_HIGHLIGHTS:
		case VR_VEHICLE_MOTION_HAND:
		case VR_VEHICLE_CALIBRATION:
			return carDriven || bikeDriven;
		case VR_VEHICLE_CABIN_CONTROLS:
			return kind == 0 && carDriven;
		case VR_VEHICLE_DEFAULT_SEAT_HEIGHT:
		case VR_VEHICLE_DEFAULT_SEAT_FORWARD:
			return OculusVR::HasQuestDefaultVehicleViewOffsetTarget();
		case VR_VEHICLE_GLOBAL_SEAT_HEIGHT:
		case VR_VEHICLE_GLOBAL_SEAT_FORWARD:
			return OculusVR::HasQuestVehicleSeatCalibrationTarget() &&
				!OculusVR::HasQuestDefaultVehicleViewOffsetTarget();
		case VR_VEHICLE_MODEL_SEAT_HEIGHT:
		case VR_VEHICLE_MODEL_SEAT_FORWARD:
			return OculusVR::HasQuestVehicleSeatCalibrationTarget();
		}
		return true;
	}
	return true;
}

void
NormalizeMenuSelection(void)
{
	int *selection = CurrentMenuSelection();
	const int count = CurrentMenuItemCount();
	for(int attempt = 0; attempt < count; ++attempt) {
		if(*selection >= 0 && *selection < count && IsMenuItemVisible(gVrMenuPage, *selection)) return;
		*selection = (*selection+1+count)%count;
	}
	// A saved/live page can lose its context when the frontend takes ownership.
	gVrMenuPage = VR_MENU_PAGE_SETTINGS;
	gVrMenuSelection = 0;
}

static bool
CurrentMenuValueRepeats(void)
{
	if(gVrMenuPage == VR_MENU_PAGE_AUDIO) return *CurrentMenuSelection() == QuestGameSettings::Music || *CurrentMenuSelection() == QuestGameSettings::Effects;
	if(gVrMenuPage == VR_MENU_PAGE_SPEEDOMETER) return *CurrentMenuSelection() >= QuestSpeedometer::FirstPlacementRow && *CurrentMenuSelection() <= QuestSpeedometer::LastPlacementRow;
	if(gVrMenuPage == VR_MENU_PAGE_RADIO) return gVrRadioSelection >= QuestRadio::FirstPlacementRow && gVrRadioSelection <= QuestRadio::LastPlacementRow;
	if(gVrMenuPage == VR_MENU_PAGE_CALIBRATION)
		return VrWeaponCalibrationMenu::ValueItem(
			gVrCalibrationGroup, gVrCalibrationSelection) >= 0;
	if(gVrMenuPage == VR_MENU_PAGE_HUD)
		return gVrHudSelection >= VR_HUD_HORIZONTAL_SCALE &&
			gVrHudSelection <= VR_HUD_OFFSET_Y;
	if(gVrMenuPage == VR_MENU_PAGE_WRIST_RADAR)
		return gVrWristRadarSelection >= VR_WRIST_ALONG &&
			gVrWristRadarSelection <= VR_WRIST_SIZE;
	if(gVrMenuPage == VR_MENU_PAGE_TRAFFIC)
		return gVrTrafficSelection == VR_TRAFFIC_PEDESTRIANS ||
			gVrTrafficSelection == VR_TRAFFIC_VEHICLES;
	if(gVrMenuPage == VR_MENU_PAGE_RAGDOLL)
		return gVrRagdollSelection >= VR_RAGDOLL_BRAKING &&
			gVrRagdollSelection <= VR_RAGDOLL_SHOTS;
	if(gVrMenuPage == VR_MENU_PAGE_DEFORMATION)
		return gVrDeformationSelection >= VR_DEFORMATION_STRENGTH &&
			gVrDeformationSelection <= VR_DEFORMATION_THRESHOLD;
	if(gVrMenuPage == VR_MENU_PAGE_LIGHTING)
		return gVrLightingSelection == VR_LIGHTING_INTENSITY ||
			gVrLightingSelection == VR_LIGHTING_GLOW_INTENSITY ||
			gVrLightingSelection == VR_LIGHTING_REFLECTION_INTENSITY ||
			gVrLightingSelection == VR_LIGHTING_REFLECTION_SSR ||
			gVrLightingSelection == VR_LIGHTING_SSR_DISTANCE ||
			gVrLightingSelection == VR_LIGHTING_RCAS_SHARPENING;
	if(gVrMenuPage == VR_MENU_PAGE_WATER)
		return gVrWaterSelection >= VR_WATER_WAVES &&
			gVrWaterSelection <= VR_WATER_SPARKS;
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE)
		return gVrVehicleSelection >= VR_VEHICLE_DEFAULT_SEAT_HEIGHT &&
			gVrVehicleSelection <= VR_VEHICLE_MODEL_SEAT_FORWARD;
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION){
		const int row = gVrVehicleCalibrationSelection;
		const int item = OculusVR::GetQuestVehicleCalibrationItemForRow(row);
		return row < OculusVR::GetQuestVehicleCalibrationItemCount() &&
			item != OculusVR::QUEST_VEHICLE_CAL_HAND;
	}
	if(gVrMenuPage == VR_MENU_PAGE_LOCOMOTION)
		return gVrLocomotionSelection == VR_LOCOMOTION_TURN_SENSITIVITY ||
			gVrLocomotionSelection == VR_LOCOMOTION_VIGNETTE_STRENGTH ||
			gVrLocomotionSelection == VR_LOCOMOTION_SEATED_HEIGHT;
	if(gVrMenuPage == VR_MENU_PAGE_CONTROLS){
		std::vector<VrControlsRow> rows;
		BuildVrControlsRows(rows);
		if(gVrControlsSelection >= 0 &&
		   gVrControlsSelection < static_cast<int>(rows.size())){
			const int kind = rows[gVrControlsSelection].kind;
			return kind == VR_CTRL_ROW_GRIP_THRESHOLD ||
				kind == VR_CTRL_ROW_STICK_DEADZONE ||
				kind == VR_CTRL_ROW_STICK_CURVE ||
				kind == VR_CTRL_ROW_HAPTIC_STRENGTH;
		}
		return false;
	}
	if(gVrMenuPage == VR_MENU_PAGE_HEAD_CALIBRATION)
		return gVrHeadCalibrationSelection < QuestHeadCalibration::LOCK;
	return false;
}

void
ReturnFromCurrentMenuPage(void)
{
	if(gVrMenuPage == VR_MENU_PAGE_SIMULATION){
		gVrMenuPage = VR_MENU_PAGE_OPTIMIZATIONS;
		gVrOptimizationSelection = VR_OPT_SIMULATION;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CONTROLLER_DIAGRAM){
		gVrControlsDeleteArmed = false;
		gVrMenuPage = VR_MENU_PAGE_CONTROLS;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CONTROLS)
		gVrControlsDeleteArmed = false;
	if(gVrMenuPage == VR_MENU_PAGE_HEAD_CALIBRATION){
		gVrMenuPage=VR_MENU_PAGE_LOCOMOTION; return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_SPEEDOMETER) { gVrMenuPage = gVrSpeedometerReturnPage; return; }
	if(gVrMenuPage == VR_MENU_PAGE_MIRRORS) { gVrMenuPage = VR_MENU_PAGE_VEHICLE; return; }
	if(gVrMenuPage == VR_MENU_PAGE_TRI_PACK) { gVrMenuPage = VR_MENU_PAGE_MODEL_ASSETS; return; }
	if(gVrMenuPage == VR_MENU_PAGE_CALIBRATION){
		if(gVrCalibrationGroup >= 0){
			gVrCalibrationSelection = VrWeaponCalibrationMenu::AIM_OFFSET+gVrCalibrationGroup;
			gVrCalibrationGroup = -1;
		}else
			gVrMenuPage = VR_MENU_PAGE_WEAPONS;
		gVrCalibrationNotice[0] = '\0';
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_RADIO) {
		QuestRadio::CloseEditor();
		gVrMenuPage = VR_MENU_PAGE_AUDIO;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_PDA) {
		gVrMenuPage = VR_MENU_PAGE_HUD;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS){
		ReturnFromCheatMenu();
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_RAGDOLL){
		ReturnFromRagdollMenu();
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_DEFORMATION){
		ReturnFromDeformationMenu();
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_SETTINGS){
		gVrMenuVisible = false;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_MISSIONS){
		if(gVrMissionCategory >= 0)
			gVrMissionCategory = -1;
		else{
			gVrMenuPage = VR_MENU_PAGE_CHEATS;
			gVrCheatCategory = -1;
			gVrCheatCategorySelection = VrCheatMenu::CATEGORY_COUNT;
		}
		gVrCheatStatusFrames = 0;
		ResetMenuNavigationRepeat();
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE && gVrVehicleSubpage == 1){
		gVrVehicleSubpage = 0;
		gVrVehicleSelection = VR_VEHICLE_PAGE;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION){
		OculusVR::SetQuestVehicleCalibrationPreview(false);
		gVrMenuPage = VR_MENU_PAGE_VEHICLE;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_WRIST_RADAR ||
	   gVrMenuPage == VR_MENU_PAGE_HUD_NOTIFICATIONS){
		gVrMenuPage = VR_MENU_PAGE_HUD;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_LIGHTING || gVrMenuPage == VR_MENU_PAGE_OPTIMIZATIONS || gVrMenuPage == VR_MENU_PAGE_VISUALIZATION){
		gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		return;
	}
	if(gVrMenuPage == VR_MENU_PAGE_WATER){
		gVrMenuPage = VR_MENU_PAGE_LIGHTING;
		return;
	}
	gVrMenuPage = VR_MENU_PAGE_SETTINGS;
	gVrCheatStatusFrames = 0;
}

static bool
AnyVrAboutButtonDown(const PadInput &in)
{
	return in.a || in.b || in.x || in.y || in.menu ||
		in.leftStickClick || in.rightStickClick ||
		in.leftTrigger >= 0.55f || in.rightTrigger >= 0.55f ||
		in.leftGrip >= 0.65f || in.rightGrip >= 0.65f;
}

static bool
DidPlayerTakeWelcomeStep(const PadInput &in)
{
	CPlayerPed *player = FindPlayerPed();
	if(!player || gGameState != GS_PLAYING_GAME ||
	   FrontEndMenuManager.m_bMenuActive || CCutsceneMgr::IsRunning() ||
	   FindPlayerVehicle()){
		gVrWelcomeBaselineValid = false;
		return false;
	}
	const CVector position = player->GetPosition();
	if(!gVrWelcomeBaselineValid){
		gVrWelcomeBaseline = position;
		gVrWelcomeBaselineValid = true;
		return false;
	}
	const bool movementInput = Abs(in.leftStickX) >= 0.20f ||
		Abs(in.leftStickY) >= 0.20f;
	const CVector moved = position-gVrWelcomeBaseline;
	return movementInput && moved.x*moved.x+moved.y*moved.y >= 0.0025f;
}

// Both entry points use the same pages. Only exit ownership differs.
static bool
ServiceFrontendSettings(const PadInput &in)
{
	// Opening the regular Pause / Frontend menu while the in-game PDA or VR
	// overlay was open must close the in-game overlay so the Pause menu owns input.
	if(!gSettingsFromFrontend && gVrMenuVisible &&
	   FrontEndMenuManager.m_bMenuActive &&
	   FrontEndMenuManager.m_nCurrScreen != MENUPAGE_OPTIONS) {
		gVrMenuVisible = false;
		QuestPda::OnMenuClosed();
	}
	if(gSettingsFromFrontend && (!gVrMenuVisible || !FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_nCurrScreen != MENUPAGE_OPTIONS)) {
		gSettingsFromFrontend = false;
		gVrMenuVisible = false;
		if(FrontEndMenuManager.m_nCurrScreen == MENUPAGE_OPTIONS) {
			FrontEndMenuManager.m_nPrevScreen = MENUPAGE_OPTIONS;
			FrontEndMenuManager.m_nCurrScreen = FrontEndMenuManager.m_bGameNotLoaded ? MENUPAGE_START_MENU : MENUPAGE_PAUSE_MENU;
			FrontEndMenuManager.m_nCurrOption = 0;
			const auto &parent = aScreens[FrontEndMenuManager.m_nCurrScreen];
			for(int row = 0; row < NUM_MENUROWS; ++row)
				if(parent.m_aEntries[row].m_TargetMenu == MENUPAGE_OPTIONS)
					FrontEndMenuManager.m_nCurrOption = row;
		}
		gSettingsReleaseGate = true;
	}
	if(gSettingsReleaseGate) {
		if(!AnyVrAboutButtonDown(in)) gSettingsReleaseGate = false;
		return true;
	}
	if(!gSettingsFromFrontend && FrontEndMenuManager.m_bMenuActive &&
	   FrontEndMenuManager.m_nCurrScreen == MENUPAGE_OPTIONS) {
		gSettingsFromFrontend = true;
		gVrMenuVisible = true;
		gVrMenuPage = VR_MENU_PAGE_SETTINGS;
		gVrMenuSelection = 0;
		gVrMenuSelectDown = in.a || in.rightStickClick;
		gVrMenuBackDown = in.b || in.leftStickClick;
		gVrMenuIncreaseDown = in.rightTrigger >= 0.55f || in.leftStickX >= 0.65f;
		gVrMenuDecreaseDown = in.leftTrigger >= 0.55f || in.leftStickX <= -0.65f;
		gVrMenuIncreaseRepeatAt = gVrMenuDecreaseRepeatAt = 0.0;
		ResetMenuNavigationRepeat();
		return true;
	}
	return false;
}

// Runs once per rendered frame from the pad path. All menu state changes are
// edge/repeat driven so a tap remains one exact step while a held trigger can
// traverse large calibration ranges without hundreds of clicks.
static void
PlaySharedSettingsFeedback(int previousPage, int selectedItem, int itemCount,
                           bool activated, bool back, bool navigated)
{
	const bool changedPage = previousPage != gVrMenuPage || !gVrMenuVisible;
	const bool backItem = activated && previousPage != VR_MENU_PAGE_SETTINGS && selectedItem == itemCount-1;
	if(back || (changedPage && backItem))
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
	else if(changedPage)
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
	else if(activated)
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_SETTING_CHANGE, 0);
	else if(navigated)
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NAVIGATION, 0);
}

void
VrDebugUpdate(const PadInput &in)
{
	LoadVrSettings();
	QuestGameSettings::ServiceFrontendAudioPreview(gSettingsFromFrontend && gVrMenuVisible &&
		FrontEndMenuManager.m_bMenuActive && FrontEndMenuManager.m_nCurrScreen == MENUPAGE_OPTIONS &&
		gVrMenuPage == VR_MENU_PAGE_AUDIO);
	if(ServiceFrontendSettings(in)) return;
	OculusVR::UpdateQuestTrainCamera(in.rightStickClick,
		gVrMenuVisible || FrontEndMenuManager.m_bMenuActive ||
		CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing());
	gProfilerDisplayMode = QuestProfilerGetDisplayMode();
	if(SimulationReplayConsumeStartFailure()){
		gVrMenuVisible = true;
		gVrMenuPage = VR_MENU_PAGE_SIMULATION;
		ResetMenuNavigationRepeat();
	}
	gQuestCpuPerformanceMode = Min(Max(xrvk::getPerformanceMode(),
		(int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_COUNT-1);
	// The VR menu is available before CGame::Initialise loads gta3.ini. Keep
	// the persisted headset values authoritative after that later load too.
	ApplyTrafficSettings();
	// The game supplies alpha-test state; the overlay owns the Vulkan toggle.
	gPS2alphaTest = true;
	const double now = MonotonicMilliseconds();
	if(gCutsceneAnchorConsumeUntilRelease && !in.a && !in.b &&
	   !in.leftStickClick && !in.rightStickClick)
		gCutsceneAnchorConsumeUntilRelease = false;
	if(gVrWelcomePending && DidPlayerTakeWelcomeStep(in)){
		gVrWelcomePending = false;
		gVrMenuVisible = true;
		gVrMenuPage = VR_MENU_PAGE_ABOUT;
		gVrWelcomeFirstRun = true;
		gVrAboutDismissArmed = false;
		gVrAboutReleaseGate = false;
		QuestPda::OnMenuClosed();
	}
	if(gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_ABOUT){
		const bool button = AnyVrAboutButtonDown(in);
		if(!button)
			gVrAboutDismissArmed = true;
		else if(gVrAboutDismissArmed){
			gVrMenuVisible = !gVrWelcomeFirstRun;
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
			gVrAboutDismissArmed = false;
			gVrAboutReleaseGate = true;
			if(gVrWelcomeFirstRun){
				WritePrivateProfileStringA("VR", "WelcomeShown", "1",
					".\\vr_settings.ini");
				gVrWelcomeFirstRun = false;
			}
		}
		return;
	}
	if(gVrAboutReleaseGate){
		if(!AnyVrAboutButtonDown(in))
			gVrAboutReleaseGate = false;
		return;
	}
	const bool bothGrips =
		in.leftGrip >= 0.75f && in.rightGrip >= 0.75f;
	// As on desktop, service shortcuts other than the settings panel must not
	// steal B/A while the player is holding a physical gun or detonator.
	const bool modifier = bothGrips && !FrontEndMenuManager.m_bMenuActive &&
		!FrontEndMenuManager.m_bGameNotLoaded &&
		OculusVR::GetHeldWeaponSlot(0) < 0 &&
		OculusVR::GetHeldWeaponSlot(1) < 0 &&
		!OculusVR::IsTrackedDetonatorActive(0) &&
		!OculusVR::IsTrackedDetonatorActive(1);
	// Match the desktop service chords.  Menu remains the primary shortcut,
	// while both triggers + X is the fallback for controllers which do not
	// expose a usable Menu action to the application.
	const bool alternateMenuShortcut = bothGrips &&
		in.leftTrigger >= 0.75f && in.rightTrigger >= 0.75f &&
		(in.x || in.leftStickClick);
	const bool menuShortcut =
		(bothGrips && in.menu) || alternateMenuShortcut;
	if(menuShortcut && !gVrMenuShortcutDown){
		DMAudio.PlayFrontEndSound(gVrMenuVisible ? SOUND_FRONTEND_MENU_BACK : SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(gVrMenuVisible &&
		   gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION)
			OculusVR::SetQuestVehicleCalibrationPreview(false);
		gVrMenuVisible = !gVrMenuVisible;
		if(gVrMenuVisible) {
			OculusVR::InvalidateQuestWeaponLaserOverrides();
			QuestPda::OnMenuOpened();
		} else {
			QuestPda::OnMenuClosed();
		}
		gVrMenuPage = VR_MENU_PAGE_SETTINGS;
		gVrMenuSelection = 0;
		gVrMenuSelectDown = false;
		gVrMenuBackDown = in.b || in.leftStickClick;
		ResetMenuNavigationRepeat();
		// The fallback chord holds both triggers.  Seed their latches so
		// opening the panel cannot also change its first value.
		gVrMenuIncreaseDown = in.rightTrigger >= 0.55f;
		gVrMenuDecreaseDown = in.leftTrigger >= 0.55f;
		gVrMenuIncreaseRepeatAt = 0.0;
		gVrMenuDecreaseRepeatAt = 0.0;
	}
	if(menuShortcut && !gVrMenuShortcutDown && FrontEndMenuManager.m_bMenuActive && !gSettingsFromFrontend)
		FrontEndMenuManager.m_nCurrScreen = MENUPAGE_OPTIONS;
	gVrMenuShortcutDown = menuShortcut;

	// Vehicle grips belong to steering/drive-by controls; B must remain the
	// vehicle action even when both grips and B are pressed together.
	const bool cheatShortcut = modifier && in.b && !FindPlayerVehicle();
	if(cheatShortcut && !gVrCheatShortcutDown){
		const bool closingCheats =
			gVrMenuVisible && (gVrMenuPage == VR_MENU_PAGE_CHEATS ||
			gVrMenuPage == VR_MENU_PAGE_MISSIONS);
		if(gVrMenuVisible &&
		   gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION)
			OculusVR::SetQuestVehicleCalibrationPreview(false);
		gVrMenuVisible = !closingCheats;
		if(gVrMenuVisible) {
			OculusVR::InvalidateQuestWeaponLaserOverrides();
			QuestPda::OnMenuOpened();
			QuestPda::OpenApp(QuestPdaLayout::AppSettings);
		} else {
			QuestPda::OnMenuClosed();
		}
		OpenCheatMenu();
		gVrMenuSelectDown = false;
		gVrMenuBackDown = in.b || in.leftStickClick;
		ResetMenuNavigationRepeat();
		gVrMenuIncreaseDown = false;
		gVrMenuDecreaseDown = false;
		gVrMenuIncreaseRepeatAt = 0.0;
		gVrMenuDecreaseRepeatAt = 0.0;
	}
	gVrCheatShortcutDown = cheatShortcut;

	const bool replayShortcut = modifier && in.y && IsSimulationReplayAvailable();
	if(replayShortcut && !gVrReplayShortcutDown){
		const bool closingReplay = gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_SIMULATION;
		DMAudio.PlayFrontEndSound(closingReplay ? SOUND_FRONTEND_MENU_BACK : SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION)
			OculusVR::SetQuestVehicleCalibrationPreview(false);
		gVrMenuVisible = !closingReplay;
		if(gVrMenuVisible){
			OculusVR::InvalidateQuestWeaponLaserOverrides();
			QuestPda::OnMenuOpened();
			QuestPda::OpenApp(QuestPdaLayout::AppSettings);
			gVrMenuPage = VR_MENU_PAGE_SIMULATION;
			*CurrentMenuSelection() = 0;
			SimulationReplayMenuAction(-1, 0);
		} else {
			QuestPda::OnMenuClosed();
		}
		gVrMenuSelectDown = in.a || in.rightStickClick;
		gVrMenuBackDown = in.b || in.leftStickClick;
		ResetMenuNavigationRepeat();
		// Holding the triggers while opening must not activate the first row.
		gVrMenuIncreaseDown = in.rightTrigger >= 0.55f;
		gVrMenuDecreaseDown = in.leftTrigger >= 0.55f;
		gVrMenuIncreaseRepeatAt = 0.0;
		gVrMenuDecreaseRepeatAt = 0.0;
	}
	gVrReplayShortcutDown = replayShortcut;

	// During stereo cutscenes, R3 cycles camera source and L3 remembers it
	// per scene. L3+R3 instead toggles model-specific anchor calibration, so
	// there is no diagnostic INI switch or desktop file-editing step.
	const bool cutsceneCameras = !OculusVR::IsQuestTrainPassenger() && !gVrMenuVisible && gCutsceneMode != 0 &&
		(CCutsceneMgr::IsRunning() || TheCamera.m_WideScreenOn);
	if(cutsceneCameras){
		const char *scene = CCutsceneMgr::IsRunning() ?
			CCutsceneMgr::GetCutsceneName() : "scripted";
		if(scene != nil &&
		   strncmp(scene, gCutsceneCameraScene,
		     sizeof(gCutsceneCameraScene)-1) != 0){
			strncpy(gCutsceneCameraScene, scene,
				sizeof(gCutsceneCameraScene)-1);
			gCutsceneCameraScene[sizeof(gCutsceneCameraScene)-1] = '\0';
			LoadCutsceneCameraForScene(gCutsceneCameraScene);
		}
		const bool calibrationChord = in.leftStickClick && in.rightStickClick;
		if(calibrationChord && !gCutsceneAnchorCalibrationChordDown){
			if(androidgame::VrCutsceneCameraAnchorCalibrationActive()){
				androidgame::VrCancelCutsceneCameraAnchorCalibration();
				gCutsceneAnchorConsumeUntilRelease = true;
				gCutsceneAnchorLastAdjustMs = 0.0;
				snprintf(gCutsceneAnchorNotice, sizeof(gCutsceneAnchorNotice),
					"CHANGES DISCARDED");
				gCutsceneAnchorNoticeUntilMs = now+1800.0;
			}else if(androidgame::VrStartCutsceneCameraAnchorCalibration()){
				gCutsceneAnchorLastAdjustMs = now;
				gCutsceneAnchorNotice[0] = '\0';
			}else{
				snprintf(gCutsceneAnchorNotice, sizeof(gCutsceneAnchorNotice),
					"SELECT ACTOR CAMERA WITH R3 FIRST");
				gCutsceneAnchorNoticeUntilMs = now+2600.0;
			}
		}
		gCutsceneAnchorCalibrationChordDown = calibrationChord;

		if(androidgame::VrCutsceneCameraAnchorCalibrationActive()){
			// Controller axes move the anchor in the actor-local frame. Keep a
			// small deadzone and rate-limit the motion so calibration is precise.
			const double elapsed = gCutsceneAnchorLastAdjustMs > 0.0 ?
				Min(Max((now-gCutsceneAnchorLastAdjustMs)/1000.0, 0.0), 0.05) :
				0.0;
			gCutsceneAnchorLastAdjustMs = now;
			auto calibrationAxis = [](float value) -> float {
				return Abs(value) < 0.18f ? 0.0f : value;
			};
			const float speedCmPerSecond = 12.0f;
			androidgame::VrAdjustCutsceneCameraAnchor(
				calibrationAxis(in.leftStickX)*speedCmPerSecond*(float)elapsed,
				calibrationAxis(in.rightStickY)*speedCmPerSecond*(float)elapsed,
				calibrationAxis(in.leftStickY)*speedCmPerSecond*(float)elapsed);
			const bool save = in.a && !gCutsceneAnchorSaveDown;
			const bool cancel = in.b && !gCutsceneAnchorCancelDown;
			if(save){
				gCutsceneAnchorConsumeUntilRelease = true;
				if(androidgame::VrSaveCutsceneCameraAnchorCalibration()){
					__android_log_print(ANDROID_LOG_INFO, "LibertyVR",
						"cutscene anchor saved from in-headset calibration");
					snprintf(gCutsceneAnchorNotice, sizeof(gCutsceneAnchorNotice),
						"ANCHOR SAVED");
					gCutsceneAnchorNoticeUntilMs = now+1800.0;
				}else{
					snprintf(gCutsceneAnchorNotice, sizeof(gCutsceneAnchorNotice),
						"SAVE FAILED - PRESS A TO RETRY");
					gCutsceneAnchorNoticeUntilMs = now+1800.0;
				}
			}
			if(cancel){
				gCutsceneAnchorConsumeUntilRelease = true;
				androidgame::VrCancelCutsceneCameraAnchorCalibration();
				snprintf(gCutsceneAnchorNotice, sizeof(gCutsceneAnchorNotice),
					"CHANGES DISCARDED");
				gCutsceneAnchorNoticeUntilMs = now+1800.0;
			}
			gCutsceneAnchorSaveDown = in.a;
			gCutsceneAnchorCancelDown = in.b;
			gCutsceneCycleDown = false;
			gCutsceneStoreDown = false;
		}else{
			const bool cycle = in.rightStickClick && !in.leftStickClick;
			const bool store = in.leftStickClick && !in.rightStickClick;
			if(cycle && !gCutsceneCycleDown){
				// One past the last actor wraps back to the director.
				const int cameras = androidgame::VrCutsceneCameraCount();
				gCutsceneCamera = cameras > 0 ?
					(gCutsceneCamera+1)%cameras : 0;
			}
			if(store && !gCutsceneStoreDown &&
			   gCutsceneCameraScene[0] != '\0')
				SaveCutsceneCameraForScene(gCutsceneCameraScene);
			gCutsceneCycleDown = cycle;
			gCutsceneStoreDown = store;
			gCutsceneAnchorSaveDown = false;
			gCutsceneAnchorCancelDown = false;
		}
	}else{
		if(androidgame::VrCutsceneCameraAnchorCalibrationActive())
			androidgame::VrCancelCutsceneCameraAnchorCalibration();
		gCutsceneCycleDown = false;
		gCutsceneStoreDown = false;
		gCutsceneAnchorCalibrationChordDown = false;
		gCutsceneAnchorSaveDown = false;
		gCutsceneAnchorCancelDown = false;
		gCutsceneAnchorLastAdjustMs = 0.0;
		gCutsceneCameraScene[0] = '\0';
	}

	// Both stick clicks rebuild the gameplay reference space, the desktop
	// chord's job. No grips in it: reaching for one picks a weapon up. The
	// clicks are free for it because R3 and L3 hand their pad behaviour to
	// CONTROLS, off by default.
	const bool recenterShortcut =
		!gVrMenuVisible && !VrShouldUseTheaterMode() && !cutsceneCameras &&
		in.leftStickClick && in.rightStickClick;
	if(recenterShortcut && !gTouchRecenterShortcutDown)
		androidgame::VrRecenterView();
	gTouchRecenterShortcutDown = recenterShortcut;

	// The profiler remains available through GRAPHICS; grips + Y opens replay.

	// Armed from the page itself rather than cleared on every exit: the menu
	// can be left in half a dozen ways and each one would have to remember.
	OculusVR::SetQuestWeaponCalibrationPreview(
		gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_CALIBRATION);
	if(gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_CALIBRATION &&
	   in.y && !gVrCalibrationTurboDown)
		gVrCalibrationTurbo = !gVrCalibrationTurbo;
	gVrCalibrationTurboDown = in.y;
	if(gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_WRIST_RADAR &&
	   in.y && !gVrWristCalibrationTurboDown)
		gVrWristCalibrationTurbo = !gVrWristCalibrationTurbo;
	gVrWristCalibrationTurboDown = in.y;
	if(!gVrMenuVisible || gVrMenuPage != VR_MENU_PAGE_RADIO) QuestRadio::CloseEditor();
	if(gVrMenuVisible){
		if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION &&
		   !OculusVR::IsQuestVehicleCalibrationAvailable()){
			OculusVR::SetQuestVehicleCalibrationPreview(false);
			gVrMenuPage = VR_MENU_PAGE_VEHICLE;
		}
		NormalizeMenuSelection();
		const int itemCount = CurrentMenuItemCount();
		const bool pdaActive = QuestPda::IsActive();
		bool pdaLocked = pdaActive && QuestPda::IsLockModeActive();
		bool allowLockedSettings = false;
		bool lockedSettingsHomeReturn = false;
		if(pdaLocked) {
			QuestPda::UpdateLockedInput(in, now, allowLockedSettings, lockedSettingsHomeReturn);
			pdaLocked = QuestPda::IsActive() && QuestPda::IsLockModeActive();
			if(lockedSettingsHomeReturn) {
				QuestPda::OpenApp(QuestPdaLayout::AppHome);
			}
		}
		const bool pdaWorldMode = pdaActive && !(pdaLocked && allowLockedSettings);
		const int previousPage = gVrMenuPage;
		const int previousSelection = *CurrentMenuSelection();
		const int navigationPulse = pdaWorldMode ? 0 : MenuNavigationPulse(in.leftStickY, now);
		if(navigationPulse != 0 && itemCount > 0){
			int *selection = CurrentMenuSelection();
			int guard = itemCount;
			do{
				*selection =
					(*selection+navigationPulse+itemCount)%itemCount;
			}while(!IsMenuItemVisible(gVrMenuPage, *selection) &&
			       --guard > 0);
		}
		const bool cheatCycle = !pdaWorldMode && gVrMenuPage == VR_MENU_PAGE_CHEATS &&
			(Abs(in.leftStickX) >= 0.65f);
		if(cheatCycle && !gVrCheatCycleDown){
			const int direction = in.leftStickX > 0.0f ? 1 : -1;
			CycleQuestCheatMenuSelection(direction);
		}
		gVrCheatCycleDown = cheatCycle;
		const int actionSelection = *CurrentMenuSelection();

		const bool select = !pdaWorldMode && (in.a || (!pdaLocked && in.rightStickClick));
		bool selectPulse = select && !gVrMenuSelectDown;
		gVrMenuSelectDown = select;
		const bool repeatValue = CurrentMenuValueRepeats();
		const bool increaseHeld = !pdaWorldMode && (in.rightTrigger >= 0.55f || (gSettingsFromFrontend && in.leftStickX >= 0.65f));
		const bool decreaseHeld = !pdaWorldMode && (in.leftTrigger >= 0.55f || (gSettingsFromFrontend && in.leftStickX <= -0.65f));
		bool increasePulse = !pdaWorldMode && MenuRepeatPulse(
			increaseHeld, gVrMenuIncreaseDown,
			gVrMenuIncreaseRepeatAt, gVrMenuIncreaseHoldStart,
			now, repeatValue);
		bool decreasePulse = !pdaWorldMode && MenuRepeatPulse(
			decreaseHeld, gVrMenuDecreaseDown,
			gVrMenuDecreaseRepeatAt, gVrMenuDecreaseHoldStart,
			now, repeatValue);
		int repeatMagnitude = decreasePulse ?
			MenuRepeatMagnitude(decreaseHeld,
				gVrMenuDecreaseHoldStart, now) :
			MenuRepeatMagnitude(increaseHeld,
				gVrMenuIncreaseHoldStart, now);
		if(pdaActive && gPdaPendingAction) {
			selectPulse = (gPdaPendingMode == 0);
			increasePulse = (gPdaPendingMode > 0);
			decreasePulse = (gPdaPendingMode < 0);
			repeatMagnitude = 1;
			gPdaPendingAction = false;
			gPdaPendingMode = 0;
		}
		const bool positivePulse = selectPulse || increasePulse;

		if(gVrMenuPage == VR_MENU_PAGE_SETTINGS &&
		   (positivePulse || decreasePulse)){
			const int category = gVrMenuSelection;
			gVrMenuPage = QuestSettingsCategories[category].page;
			if(gVrMenuPage == VR_MENU_PAGE_MODEL_ASSETS){
				const char *root = platform::gameDataRoot();
				gVrUpstateAvailable = !WorldSession::IsViewer() && QuestUpstate::Available(root);
				gVrUpstateRequested = gVrUpstateAvailable && QuestUpstate::Requested(root);
				gVrUpstateSaveFailed = false;
			}
			if(category != VR_MAIN_ABOUT) *CurrentMenuSelection() = 0;
			if(category == VR_MAIN_VEHICLE_SETTINGS) gVrVehicleSubpage = 0;
			if(category == VR_MAIN_CHEATS) OpenCheatMenu();
			if(category == VR_MAIN_ABOUT) {
				gVrWelcomeFirstRun = false;
				gVrWelcomePending = false;
				gVrAboutDismissArmed = false;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_AUDIO && (positivePulse || decreasePulse)) {
			const int row = *CurrentMenuSelection();
			const int direction = decreasePulse ? -1 : 1;
			if(row == QuestGameSettings::RadioBoard) {
				gVrMenuPage = VR_MENU_PAGE_RADIO;
				gVrRadioSelection = 0;
			} else if(row == QuestGameSettings::HrtfProfile) {
				const int cur = int(QuestHrtf::GetHeadProfile());
				const auto next = QuestHrtfProfiles::ClampProfile(
					(cur + QuestHrtfProfiles::HRTF_PROFILE_COUNT + direction) %
					QuestHrtfProfiles::HRTF_PROFILE_COUNT);
				if(next == QuestHrtfProfiles::HRTF_PROFILE_CUSTOM && !QuestHrtf::HasCustomTable()){
					const char *storage = platform::storageRoot();
					if(storage && storage[0]){
						const std::string hrirPath = std::string(storage) + "/custom_hrtf.hrir";
						QuestHrtf::LoadCustomTable(hrirPath.c_str());
					}
				}
				QuestHrtf::SetHeadProfile(next);
				SaveVrInteger("HrtfHeadProfile", int(next));
			} else if(row == QuestGameSettings::DashboardRadio3D) {
				const bool next = !QuestAudio::IsDashboardRadio3DEnabled();
				QuestAudio::SetDashboardRadio3DEnabled(next);
				SaveVrInteger("DashboardRadio3D", next ? 1 : 0);
			} else if(row == QuestGameSettings::AudioDefaults) {
				QuestGameSettings::AudioAction(row, direction);
				QuestHrtf::SetHeadProfile(QuestHrtfProfiles::HRTF_PROFILE_KEMAR);
				SaveVrInteger("HrtfHeadProfile", int(QuestHrtfProfiles::HRTF_PROFILE_KEMAR));
				QuestAudio::SetDashboardRadio3DEnabled(false);
				SaveVrInteger("DashboardRadio3D", 0);
			} else if(row == QuestGameSettings::AudioBack) ReturnFromCurrentMenuPage();
			else QuestGameSettings::AudioAction(row, direction);
		}else if(gVrMenuPage == VR_MENU_PAGE_LANGUAGE && (positivePulse || decreasePulse)) {
			const int row = *CurrentMenuSelection();
			if(row == QuestGameSettings::LanguageBack) ReturnFromCurrentMenuPage();
			else QuestGameSettings::LanguageAction(row, decreasePulse ? -1 : 1);
		}else if(gVrMenuPage == VR_MENU_PAGE_SIMULATION &&
		         (positivePulse || decreasePulse)){
			const int row = *CurrentMenuSelection();
			if(row == SimulationReplayMenuRows-1) ReturnFromCurrentMenuPage();
			else if(SimulationReplayMenuAction(row, decreasePulse ? -1 : 1)) gVrMenuVisible = false;
		}else if(gVrMenuPage == VR_MENU_PAGE_VISUALIZATION && (positivePulse || decreasePulse)){
            using namespace rw::vulkan::DebugVisualization;
            auto &s=Get();
            const int row=gVrVisualizationSelection, direction=decreasePulse?-1:1;
            if(row==VR_VIZ_BACK) ReturnFromCurrentMenuPage();
            else if(row==VR_VIZ_RESET) Reset();
            else if(row==VR_VIZ_MESH) s.mesh=(s.mesh+MeshCount+direction)%MeshCount;
            else if(row==VR_VIZ_SHADING) s.shading=(s.shading+ShadingCount+direction)%ShadingCount;
            else if(row==VR_VIZ_BOUNDS) s.bounds=!s.bounds;
            else if(row==VR_VIZ_COLLISION) s.collision=!s.collision;
            else if(row==VR_VIZ_VELOCITY) s.velocity=!s.velocity;
            else if(row==VR_VIZ_RANGE) s.range=s.range==25?(direction>0?50:100):s.range==50?(direction>0?100:25):(direction>0?25:50);
            else if(row>=VR_VIZ_FIRST_LAYER && row<VR_VIZ_RESET) s.visible[row-VR_VIZ_FIRST_LAYER]=!s.visible[row-VR_VIZ_FIRST_LAYER];
        }else if(gVrMenuPage == VR_MENU_PAGE_OPTIMIZATIONS && (positivePulse || decreasePulse)){
			if(gVrOptimizationSelection == VR_OPT_FOVEATION){
				if(xrvk::isFoveationSupported()){
					gFoveationLevel = (gFoveationLevel+(positivePulse?1:xrvk::FOVEATION_LEVEL_COUNT-1))%xrvk::FOVEATION_LEVEL_COUNT;
					SaveVrInteger("FoveationLevel", gFoveationLevel);
					xrvk::setFoveationLevel(gFoveationLevel);
				}
			}else if(gVrOptimizationSelection == VR_OPT_EYE_TRACKED_FOVEATION){
				if(xrvk::isEyeTrackedFoveationSupported()){
					gEyeTrackedFoveation = !gEyeTrackedFoveation;
					SaveVrInteger("EyeTrackedFoveation", gEyeTrackedFoveation);
					xrvk::setEyeTrackedFoveationEnabled(gEyeTrackedFoveation != 0);
				}
			}else if(gVrOptimizationSelection == VR_OPT_SPACE_WARP){
				if(xrvk::isSpaceWarpSupported()){
					gSpaceWarp = !gSpaceWarp;
					SaveVrInteger("SpaceWarp", gSpaceWarp);
					if(gSpaceWarp) rw::vulkan::setDepthSamplingRequested(1);
					xrvk::setSpaceWarpEnabled(gSpaceWarp != 0);
				}
			}else if(gVrOptimizationSelection == VR_OPT_COMPOSITOR_SHARPENING){
				if(xrvk::isCompositorSharpeningSupported()){
					gCompositorSharpening = (gCompositorSharpening+(positivePulse?1:xrvk::COMPOSITOR_SHARPENING_COUNT-1))%xrvk::COMPOSITOR_SHARPENING_COUNT;
					SaveVrInteger("CompositorSharpening", gCompositorSharpening);
					xrvk::setCompositorSharpeningMode(gCompositorSharpening);
				}
			}else if(gVrOptimizationSelection == VR_OPT_CURVED_THEATER){
				if(xrvk::isCurvedTheaterSupported()){
					gCurvedTheater = !gCurvedTheater;
					SaveVrInteger("CurvedTheater", gCurvedTheater);
					xrvk::setCurvedTheaterEnabled(gCurvedTheater != 0);
				}
			}else if(gVrOptimizationSelection == VR_OPT_VISIBILITY_MASK){
				if(xrvk::isVisibilityMaskSupported()){
					gVisibilityMask = !gVisibilityMask;
					SaveVrInteger("VisibilityMask", gVisibilityMask);
					xrvk::setVisibilityMaskEnabled(gVisibilityMask != 0);
				}
			}else if(gVrOptimizationSelection == VR_OPT_DEPTH_LAYER){
				gDepthLayerSubmit = !gDepthLayerSubmit;
				SaveVrInteger("DepthLayerSubmit", gDepthLayerSubmit);
				if(gDepthLayerSubmit) rw::vulkan::setDepthSamplingRequested(1);
				xrvk::setDepthLayerEnabled(gDepthLayerSubmit != 0);
			}else if(gVrOptimizationSelection == VR_OPT_WORLD_LOD){
				gWorldLodMode = (gWorldLodMode+(positivePulse?1:WorldLodPolicy::Count-1))%WorldLodPolicy::Count;
				SaveVrInteger("WorldLodMode",gWorldLodMode);
				VrWorldLod::SetMode(gWorldLodMode);
			}else if(gVrOptimizationSelection == VR_OPT_FXAA_INTEGER){
                gFxaaIntegerStencil=!gFxaaIntegerStencil;
                SaveVrInteger("FxaaIntegerStencil",gFxaaIntegerStencil);
                rw::vulkan::setFxaaIntegerStencilEnabled(gFxaaIntegerStencil);
			}else if(gVrOptimizationSelection == VR_OPT_LOD_FADE){
                gLodFadeTransitions=!gLodFadeTransitions;
                SaveVrInteger("LodFadeTransitions",gLodFadeTransitions);
                VrWorldLod::SetFadeTransitions(gLodFadeTransitions!=0);
			}else if(gVrOptimizationSelection == VR_OPT_WORLD_OCCLUSION){
                gWorldOcclusion=!gWorldOcclusion;
                SaveVrInteger("WorldOcclusion",gWorldOcclusion);
                if(gWorldOcclusion) rw::vulkan::setDepthSamplingRequested(1);
                rw::vulkan::setWorldOcclusionEnabled(gWorldOcclusion);
			}else if(gVrOptimizationSelection == VR_OPT_WORLD_BACKFACE){
                gWorldBackface=!gWorldBackface;
                SaveVrInteger("WorldBackface",gWorldBackface);
                rw::vulkan::setWorldBackfaceEnabled(gWorldBackface);
			}else if(gVrOptimizationSelection == VR_OPT_CROSS_ARRAY_BATCH){
				gCrossArrayBatch = !gCrossArrayBatch;
				SaveVrInteger("CrossArrayBatch", gCrossArrayBatch);
				rw::vulkan::setCrossArrayBatchEnabled(gCrossArrayBatch);
			}else if(gVrOptimizationSelection == VR_OPT_STATIC_ARRAY_BATCH){
				gStaticArrayBatch = !gStaticArrayBatch;
				SaveVrInteger("StaticArrayBatch", gStaticArrayBatch);
				rw::vulkan::setStaticArrayBatchEnabled(gStaticArrayBatch);
			}else if(gVrOptimizationSelection == VR_OPT_STATIC_MESH_CULL){
				gStaticMeshCull = !gStaticMeshCull;
				SaveVrInteger("StaticMeshCull", gStaticMeshCull);
				rw::vulkan::setStaticMeshCullEnabled(gStaticMeshCull);
			}else if(gVrOptimizationSelection == VR_OPT_STATIC_SUBMISSION_CACHE){
				gStaticSubmissionCache = !gStaticSubmissionCache;
				SaveVrInteger("StaticSubmissionCache", gStaticSubmissionCache);
				rw::vulkan::setStaticSubmissionCacheEnabled(gStaticSubmissionCache);
			}else if(gVrOptimizationSelection == VR_OPT_STATIC_INSTANCES){
				gStaticInstances = !gStaticInstances;
				SaveVrInteger("StaticInstances", gStaticInstances);
				rw::vulkan::setStaticInstancesEnabled(gStaticInstances);
			}else if(gVrOptimizationSelection == VR_OPT_OPAQUE_MESH_BATCH){
				gOpaqueMeshBatch = !gOpaqueMeshBatch;
				SaveVrInteger("OpaqueMeshBatch", gOpaqueMeshBatch);
				rw::vulkan::setOpaqueMeshBatchEnabled(gOpaqueMeshBatch);
			}else if(gVrOptimizationSelection == VR_OPT_MASKED_ALPHA_SKIP){
				gMaskedAlphaPassSkip = !gMaskedAlphaPassSkip;
				SaveVrInteger("MaskedAlphaPassSkip", gMaskedAlphaPassSkip);
				rw::vulkan::setMaskedAlphaPassSkipEnabled(gMaskedAlphaPassSkip);
			}else if(gVrOptimizationSelection == VR_OPT_CLASSIC_FOLIAGE_CUTOUT){
				gClassicFoliageCutout = !gClassicFoliageCutout;
				SaveVrInteger("ClassicFoliageCutout", gClassicFoliageCutout);
				rw::vulkan::setClassicFoliageCutoutEnabled(gClassicFoliageCutout);
			}else if(gVrOptimizationSelection == VR_OPT_OPAQUE_ORDER){
				gOpaqueOrderExperiment = !gOpaqueOrderExperiment;
				SaveVrInteger("OpaqueOrderExperiment", gOpaqueOrderExperiment);
				rw::vulkan::setOpaqueOrderEnabled(gOpaqueOrderExperiment);
			}else if(gVrOptimizationSelection == VR_OPT_OPAQUE_WORLD){
				gOpaqueWorldAlphaFastPath = !gOpaqueWorldAlphaFastPath;
				SaveVrInteger("OpaqueWorldAlphaFastPath", gOpaqueWorldAlphaFastPath);
				rw::vulkan::setOpaqueWorldAlphaFastPathEnabled(gOpaqueWorldAlphaFastPath);
			}else if(gVrOptimizationSelection == VR_OPT_SIMULATION && IsSimulationReplayAvailable()){
				gVrMenuPage = VR_MENU_PAGE_SIMULATION;
				*CurrentMenuSelection() = 0;
				SimulationReplayMenuAction(-1, 0);
			}else if(gVrOptimizationSelection == VR_OPT_BACK){
				gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_GRAPHICS &&
		         (positivePulse || decreasePulse)){
			if(gVrGraphicsSelection == VR_GRAPHICS_VISUALIZATION){
                gVrMenuPage=VR_MENU_PAGE_VISUALIZATION;
            }else if(gVrGraphicsSelection == VR_GRAPHICS_OPTIMIZATIONS){
				gVrMenuPage = VR_MENU_PAGE_OPTIMIZATIONS;
				gVrOptimizationSelection = 0;
			}else if(gVrGraphicsSelection == VR_GRAPHICS_RENDER_SCALE){
				const auto &scales = xrvk::kRenderScalePresets;
				int index = 0;
				for(int i = 0; i < (int)ARRAY_SIZE(scales); i++)
					if(scales[i] == gQuestRenderScalePercent)
						index = i;
				const int direction = decreasePulse ? -1 : 1;
				index = (index+direction+(int)ARRAY_SIZE(scales)) %
					(int)ARRAY_SIZE(scales);
				gQuestRenderScalePercent = scales[index];
				SaveVrInteger("RenderScalePercent", gQuestRenderScalePercent);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_MSAA){
				// Off, 2x, 4x. It smooths the geometry it was made
				// for -- railings, poles, wires. Masks are left to the
				// mip chain; turning them into coverage instead put a
				// dither lattice across every leaf and neon tube.
				gQuestMsaaSamples = gQuestMsaaSamples >= 4 ? 1 :
					gQuestMsaaSamples >= 2 ? 4 : 2;
				SaveVrInteger("MsaaSamples", gQuestMsaaSamples);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_FOLIAGE){
				gFoliageSoftness = (gFoliageSoftness+4+
					(decreasePulse ? -1 : 1))%4;
				SaveVrInteger("FoliageSoftness", gFoliageSoftness);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_DIAGNOSTICS){
				gRenderDiagnostics = !gRenderDiagnostics;
				SaveVrInteger("RenderDiagnostics", gRenderDiagnostics);
				rw::vulkan::setRenderDiagnostics(gRenderDiagnostics);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_PS2_ALPHA){
				gPs2AlphaTest = !gPs2AlphaTest;
				SaveVrInteger("Ps2AlphaTest", gPs2AlphaTest);
				rw::vulkan::setPs2AlphaTestEnabled(gPs2AlphaTest);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_MIPMAPS){
				gGenerateMipmaps = !gGenerateMipmaps;
				SaveVrInteger("GenerateMipmaps", gGenerateMipmaps);
				rw::vulkan::setGenerateMipmaps(gGenerateMipmaps);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_FXAA){
				gSpatialAaMode = !gSpatialAaMode;
				SaveFxaa();
			}else if(gVrGraphicsSelection == VR_GRAPHICS_COLOR){
				gViceCityColorEnabled = !gViceCityColorEnabled;
				SaveViceCityColor();
			}else if(gVrGraphicsSelection == VR_GRAPHICS_PROFILER){
				const int direction = decreasePulse ? -1 : 1;
				gProfilerDisplayMode = (gProfilerDisplayMode+direction+4)%4;
				QuestProfilerSetDisplayMode(gProfilerDisplayMode);
				SaveVrInteger("ShowProfiler", gProfilerDisplayMode);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_CPU_PERFORMANCE){
				if(xrvk::isPerformanceModeSupported()){
					const int direction = decreasePulse ? -1 : 1;
					gQuestCpuPerformanceMode =
						(gQuestCpuPerformanceMode+direction+
						 QUEST_CPU_PERFORMANCE_COUNT)%
						QUEST_CPU_PERFORMANCE_COUNT;
					if(gQuestCpuPerformanceMode <=
					   QUEST_CPU_PERFORMANCE_SUSTAINED){
						gQuestCpuPerformanceSavedMode =
							gQuestCpuPerformanceMode;
						SaveVrInteger("CpuPerformanceMode",
							gQuestCpuPerformanceSavedMode);
					}
					xrvk::setPerformanceMode(gQuestCpuPerformanceMode);
				}
			}else if(gVrGraphicsSelection == VR_GRAPHICS_GPU_PERFORMANCE){
				if(xrvk::isPerformanceModeSupported()){
					const int direction = decreasePulse ? -1 : 1;
					gQuestGpuPerformanceMode =
						(gQuestGpuPerformanceMode+direction+
						 QUEST_CPU_PERFORMANCE_COUNT)%
						QUEST_CPU_PERFORMANCE_COUNT;
					SaveVrInteger("GpuPerformanceMode",
					              gQuestGpuPerformanceMode);
					xrvk::setGpuPerformanceMode(gQuestGpuPerformanceMode);
				}
			}else if(gVrGraphicsSelection == VR_GRAPHICS_SHADOWS){
				CShadows::SetRenderEnabled(!CShadows::IsRenderEnabled());
				SaveVrInteger("ShadowsEnabled",
					CShadows::IsRenderEnabled() ? 1 : 0);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_DYNAMIC_LIGHTS){
				gVrMenuPage = VR_MENU_PAGE_LIGHTING;
				gVrLightingSelection = 0;
			}else if(gVrGraphicsSelection == VR_GRAPHICS_OCCLUSION){
				const int direction = decreasePulse ? -1 : 1;
				gOcclusionCullingMode =
					(gOcclusionCullingMode+direction+
					 VR_OCCLUSION_CULLING_MODE_COUNT)%
					VR_OCCLUSION_CULLING_MODE_COUNT;
				CRenderer::SetVrOcclusionCullingMode(gOcclusionCullingMode);
				SaveVrInteger("OcclusionCullingModeV2", gOcclusionCullingMode);
				// Keep older builds able to honour the explicit OFF fallback.
				SaveVrInteger("OcclusionCulling",
					gOcclusionCullingMode != VR_OCCLUSION_CULLING_OFF ? 1 : 0);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_ACTIVE_PROFILING){
				const bool active = !QuestProfilerIsRecording();
				QuestProfilerSetEnabled(active);
				SaveVrInteger("ActivePerformanceProfiling", active ? 1 : 0);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_FOG){
				gDistanceFog = !gDistanceFog;
				SaveVrInteger("DistanceFog", gDistanceFog ? 1 : 0);
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
			}else if(gVrGraphicsSelection == VR_GRAPHICS_CULL_VIZ){
				VrCullViz::Toggle();
			}else if(gVrGraphicsSelection == VR_GRAPHICS_QUICK_START){
				gQuestQuickTestStart = !gQuestQuickTestStart;
				SaveVrInteger("QuickTestStart",
					gQuestQuickTestStart ? 1 : 0);
#endif
			}else if(gVrGraphicsSelection == VR_GRAPHICS_DRAW_DISTANCE){
				QuestGameSettings::AdjustDrawDistance(decreasePulse ? -1 : 1);
			}else if(gVrGraphicsSelection == VR_GRAPHICS_BACK){
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_WEAPONS &&
		         (positivePulse || decreasePulse)){
			if(gVrWeaponsSelection == VR_WEAPONS_DUAL_WIELD){
				OculusVR::ToggleQuestDualWield(OculusVR::GetQuestCalibrationWeaponType(1));
			}else if(gVrWeaponsSelection == VR_WEAPONS_SCOPE_AIM){
				OculusVR::CycleQuestScopeAimMode(decreasePulse ? -1 : 1);
			}else{
				const int weaponSetting =
					QuestWeaponSettingForWeaponItem(gVrWeaponsSelection);
				if(weaponSetting >= 0 && weaponSetting <
				   OculusVR::GetQuestWeaponSettingCount())
					OculusVR::ToggleQuestWeaponSetting(weaponSetting);
				else if(gVrWeaponsSelection == VR_WEAPONS_VIRTUAL_STOCK){
					gVirtualStock = gVirtualStock ? 0 : 1;
					SaveVrInteger("VirtualStock", gVirtualStock);
				}else if(gVrWeaponsSelection == VR_WEAPONS_AIM_SMOOTHING){
					gAimSmoothing = gAimSmoothing ? 0 : 1;
					SaveVrInteger("AimSmoothing", gAimSmoothing);
				}else if(gVrWeaponsSelection == VR_WEAPONS_CALIBRATION){
					gVrMenuPage = VR_MENU_PAGE_CALIBRATION;
					gVrCalibrationSelection = 0;
					gVrCalibrationGroup = -1;
					gVrCalibrationNotice[0] = '\0';
				}else if(gVrWeaponsSelection == VR_WEAPONS_BACK){
					gVrMenuPage = VR_MENU_PAGE_SETTINGS;
				}
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_MODEL_ASSETS &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			if(gVrModelAssetsSelection == VR_MODEL_ASSETS_PRESET){
				ModelSets::CycleRequested(direction);

#ifdef __ANDROID__
			}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_TEXTURES){
				ModelSets::ToggleAstcTextures();
#endif
			}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_NEO){
				gNeoEffects=!gNeoEffects;SaveVrInteger("XboxNeoEffects",gNeoEffects);
			}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_DROPLETS){
				gNeoDroplets=!gNeoDroplets;SaveVrInteger("XboxNeoDroplets",gNeoDroplets);
			}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_SKIN){
				QuestGameSettings::CycleSkin(direction);
			}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_UPSTATE && gVrUpstateAvailable){
				gVrUpstateSaveFailed = !QuestUpstate::Request(platform::gameDataRoot(), !gVrUpstateRequested);
				if(!gVrUpstateSaveFailed) gVrUpstateRequested = !gVrUpstateRequested;
#if defined(_WIN32) && (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
			}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_TRI_PACK && positivePulse){
				gVrMenuPage = VR_MENU_PAGE_TRI_PACK;
				gVrTriPackSelection = 0;
				gVrTriPackSaveFailed = false;
#endif
			}else if(gVrModelAssetsSelection == VR_MODEL_ASSETS_BACK &&
			         positivePulse)
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
		}else if(gVrMenuPage == VR_MENU_PAGE_TRI_PACK && (positivePulse || decreasePulse)){
			if(gVrTriPackSelection == 10 && positivePulse)
				gVrMenuPage = VR_MENU_PAGE_MODEL_ASSETS;
			else if(gVrTriPackSelection == 0 && ModelSets::IsTriPackAvailable() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::SetTriPackRequested(!ModelSets::IsTriPackRequested());
			else if(gVrTriPackSelection == 1 && ModelSets::IsTriPackPoliceAvailable() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::SetTriPackPoliceBetaRequested(!ModelSets::IsTriPackPoliceBetaRequested());
			else if(gVrTriPackSelection == 2 && ModelSets::IsTriPackHudAvailable() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::SetTriPackHudRequested(!ModelSets::IsTriPackHudRequested());
			else if(gVrTriPackSelection == 3 && ModelSets::IsTriPackWeaponsAvailable() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::SetTriPackWeaponsRequested(!ModelSets::IsTriPackWeaponsRequested());
			else if(gVrTriPackSelection >= 4 && gVrTriPackSelection <= 6 &&
			        ModelSets::IsTriPackVehicleOptionsAvailable() && ModelSets::IsTriPackRequested() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::CycleTriPackVehicleOption(
					static_cast<ModelSets::eTriPackVehicleOption>(gVrTriPackSelection - 4),
					positivePulse ? 1 : -1);
			else if(gVrTriPackSelection == 7 && ModelSets::IsTriPackFontsAvailable() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::SetTriPackFontsRequested(!ModelSets::IsTriPackFontsRequested());
			else if(gVrTriPackSelection == 8 && ModelSets::IsTriPackParticlesAvailable() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::SetTriPackParticlesRequested(!ModelSets::IsTriPackParticlesRequested());
			else if(gVrTriPackSelection == 9 && ModelSets::IsTriPackClaudeAvailable() && !WorldSession::IsViewer())
				gVrTriPackSaveFailed = !ModelSets::SetTriPackClaudeRequested(!ModelSets::IsTriPackClaudeRequested());
		}else if(gVrMenuPage == VR_MENU_PAGE_LIGHTING &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			const int step = direction*Max(1, repeatMagnitude);
			if(gVrLightingSelection == VR_LIGHTING_MODE){
				gDynamicLights = (gDynamicLights+3+direction)%3;
				SaveVrInteger("DynamicLights", gDynamicLights);
			}else if(gVrLightingSelection == VR_LIGHTING_INTENSITY){
				gDynamicLightIntensity = clamp(
					gDynamicLightIntensity+step*5, 25, 200);
				SaveVrInteger("DynamicLightIntensity",
					gDynamicLightIntensity);
			}else if(gVrLightingSelection == VR_LIGHTING_GLOW_INTENSITY){
				gDynamicLightGlowIntensity = clamp(
					gDynamicLightGlowIntensity+step*5, 25, 200);
				SaveVrInteger("DynamicLightGlowIntensity",
					gDynamicLightGlowIntensity);
			}else if(gVrLightingSelection == VR_LIGHTING_MAX_LIGHTS){
				gDynamicLightMax = clamp(gDynamicLightMax+direction*2,
					2, (int)rw::vulkan::MAX_POINT_LIGHTS);
				SaveVrInteger("DynamicLightMax", gDynamicLightMax);
			}else if(gVrLightingSelection == VR_LIGHTING_CAR_REFLECTIONS){
				gCarReflections = !gCarReflections;
				SaveVrInteger("CarReflections", gCarReflections);
			}else if(gVrLightingSelection ==
			         VR_LIGHTING_REFLECTION_INTENSITY){
				gCarReflectionIntensity = clamp(
					gCarReflectionIntensity+step*5, 10, 200);
				SaveVrInteger("CarReflectionIntensity",
					gCarReflectionIntensity);
			}else if(gVrLightingSelection == VR_LIGHTING_REFLECTION_SSR){
				gCarReflectionSsr = clamp(
					gCarReflectionSsr+step*5, 0, 150);
				SaveVrInteger("CarReflectionSsr", gCarReflectionSsr);
			}else if(gVrLightingSelection == VR_LIGHTING_SSR_DISTANCE){
				// 5..150 metres in fives, with 0 standing for no limit at
				// the top of the range.
				int linear = gCarReflectionSsrDistance == 0 ?
					155 : gCarReflectionSsrDistance;
				linear = clamp(linear+step*5, 5, 155);
				gCarReflectionSsrDistance = linear >= 155 ? 0 : linear;
				SaveVrInteger("CarReflectionSsrDistance",
					gCarReflectionSsrDistance);
			}else if(gVrLightingSelection == VR_LIGHTING_SSR_SCALE){
				static const int scales[] = { 1, 2, 4, 8 };
				int index = 0;
				for(int i = 0; i < (int)ARRAY_SIZE(scales); i++)
					if(scales[i] == gCarReflectionScale)
						index = i;
				index = (index+direction+(int)ARRAY_SIZE(scales))%
					(int)ARRAY_SIZE(scales);
				gCarReflectionScale = scales[index];
				SaveVrInteger("CarReflectionScale", gCarReflectionScale);
			}else if(gVrLightingSelection == VR_LIGHTING_MODERN_WATER){
				gVrMenuPage = VR_MENU_PAGE_WATER;
				gVrWaterSelection = 0;
			}else if(gVrLightingSelection == VR_LIGHTING_SUN_SHADOWS){
				gSunShadows = !gSunShadows;
				SaveVrInteger("SunShadows", gSunShadows);
			}else if(gVrLightingSelection == VR_LIGHTING_WET_ROADS){
				gWetRoadPuddles = !gWetRoadPuddles;
				SaveVrInteger("WetRoadPuddles", gWetRoadPuddles);
			}else if(gVrLightingSelection == VR_LIGHTING_HDR_BLOOM){
				gHdrBloom = !gHdrBloom;
				SaveVrInteger("HdrBloom", gHdrBloom);
			}else if(gVrLightingSelection == VR_LIGHTING_RCAS_SHARPENING){
				gRcasSharpening = clamp(gRcasSharpening+step*10, 0, 100);
				SaveVrInteger("RcasSharpening", gRcasSharpening);
			}else if(gVrLightingSelection == VR_LIGHTING_MAX_ANISOTROPY){
				static const int anisoLevels[] = { 1, 4, 8, 16 };
				int index = 0;
				for(int i = 0; i < (int)ARRAY_SIZE(anisoLevels); i++)
					if(anisoLevels[i] == gMaxAnisotropy)
						index = i;
				index = (index+direction+(int)ARRAY_SIZE(anisoLevels))%
					(int)ARRAY_SIZE(anisoLevels);
				gMaxAnisotropy = anisoLevels[index];
				SaveVrInteger("MaxAnisotropy", gMaxAnisotropy);
			}else if(gVrLightingSelection == VR_LIGHTING_BACK){
				gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_WATER &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			const int step = direction*Max(1, repeatMagnitude);
			if(gVrWaterSelection == VR_WATER_ENABLED){
				gModernWater = !gModernWater;
				SaveVrInteger("ModernWater", gModernWater);
			}else if(gVrWaterSelection == VR_WATER_WAVES){
				gWaterWaves = clamp(gWaterWaves+step*5, 0, 200);
				SaveVrInteger("WaterWaves", gWaterWaves);
			}else if(gVrWaterSelection == VR_WATER_SPEED){
				gWaterSpeed = clamp(gWaterSpeed+step*5, 0, 200);
				SaveVrInteger("WaterSpeed", gWaterSpeed);
			}else if(gVrWaterSelection == VR_WATER_DISTORTION){
				gWaterDistortion = clamp(
					gWaterDistortion+step*5, 0, 200);
				SaveVrInteger("WaterDistortion", gWaterDistortion);
			}else if(gVrWaterSelection == VR_WATER_REFLECTION){
				gWaterReflection = clamp(
					gWaterReflection+step*5, 0, 200);
				SaveVrInteger("WaterReflection", gWaterReflection);
			}else if(gVrWaterSelection == VR_WATER_SHEEN){
				gWaterSheen = clamp(gWaterSheen+step*5, 0, 200);
				SaveVrInteger("WaterSheen", gWaterSheen);
			}else if(gVrWaterSelection == VR_WATER_GLINT){
				gWaterGlint = clamp(gWaterGlint+step*5, 0, 200);
				SaveVrInteger("WaterGlint", gWaterGlint);
			}else if(gVrWaterSelection == VR_WATER_SPARKS){
				gWaterSparks = clamp(gWaterSparks+step*5, 0, 200);
				SaveVrInteger("WaterSparks", gWaterSparks);
			}else if(gVrWaterSelection == VR_WATER_SSR_SCALE){
				static const int scales[] = { 1, 2, 4, 8 };
				int index = 0;
				for(int i = 0; i < (int)ARRAY_SIZE(scales); i++)
					if(scales[i] == gCarReflectionScale)
						index = i;
				index = (index+direction+(int)ARRAY_SIZE(scales))%
					(int)ARRAY_SIZE(scales);
				gCarReflectionScale = scales[index];
				SaveVrInteger("CarReflectionScale", gCarReflectionScale);
			}else if(gVrWaterSelection == VR_WATER_BACK){
				gVrMenuPage = VR_MENU_PAGE_LIGHTING;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_TRAFFIC &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			switch(gVrTrafficSelection){
			case VR_TRAFFIC_PEDESTRIANS:
				gTrafficPedPercent = Min(Max(
					gTrafficPedPercent+direction*5, 0), 300);
				SaveVrInteger("PedTrafficPercent",
					gTrafficPedPercent);
				ApplyTrafficSettings();
				break;
			case VR_TRAFFIC_VEHICLES:
				gTrafficCarPercent = Min(Max(
					gTrafficCarPercent+direction*5, 0), 300);
				SaveVrInteger("CarTrafficPercent",
					gTrafficCarPercent);
				ApplyTrafficSettings();
				break;
			case VR_TRAFFIC_PHYSICS_DIRECTOR: {
				const int mode =
					(QuestPhysicsDirectorGetMode()+direction+
					 QUEST_PHYSICS_DIRECTOR_MODE_COUNT)%
					QUEST_PHYSICS_DIRECTOR_MODE_COUNT;
				QuestPhysicsDirectorSetMode(mode);
				SaveVrInteger("PhysicsDirectorMode", mode);
				break;
			}
			case VR_TRAFFIC_RAGDOLLS:
				OpenRagdollMenu();
				break;
			case VR_TRAFFIC_VEHICLE_DEFORMATION:
				OpenDeformationMenu();
				break;
			case VR_TRAFFIC_PHYSICS_PRESET: {
				const int preset =
					(QuestPhysicsDirectorGetPreset()+direction+
					 QUEST_PHYSICS_PRESET_COUNT)%
					QUEST_PHYSICS_PRESET_COUNT;
				QuestPhysicsDirectorSetPreset(preset);
				SaveVrInteger("PhysicsDirectorPreset", preset);
				break;
			}
			case VR_TRAFFIC_VISUAL_BUDGET: {
				const int mode =
					(QuestVehicleVisualBudgetGetMode()+direction+
					 QUEST_VEHICLE_VISUAL_MODE_COUNT)%
					QUEST_VEHICLE_VISUAL_MODE_COUNT;
				QuestVehicleVisualBudgetSetMode(mode);
				SaveVrInteger("VehicleVisualBudgetMode", mode);
				break;
			}
			case VR_TRAFFIC_DEFAULTS:
				gTrafficPedPercent = 100;
				gTrafficCarPercent = 100;
				QuestPhysicsDirectorSetMode(
					QUEST_PHYSICS_DIRECTOR_ADAPTIVE);
				QuestPhysicsDirectorSetPreset(
					QUEST_PHYSICS_PRESET_QUALITY);
				QuestVehicleVisualBudgetSetMode(
					QUEST_VEHICLE_VISUAL_STOCK);
				VehicleDeformation::SetVehicleDeformationEnabled(false);
				SaveVrInteger("VehicleDeformation", 0);
				SaveVrInteger("PedTrafficPercent",
					gTrafficPedPercent);
				SaveVrInteger("CarTrafficPercent",
					gTrafficCarPercent);
				SaveVrInteger("PhysicsDirectorMode",
					QUEST_PHYSICS_DIRECTOR_ADAPTIVE);
				SaveVrInteger("PhysicsDirectorPreset",
					QUEST_PHYSICS_PRESET_QUALITY);
				SaveVrInteger("VehicleVisualBudgetMode",
					QUEST_VEHICLE_VISUAL_STOCK);
				ApplyTrafficSettings();
				break;
			case VR_TRAFFIC_BACK:
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
				break;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_RAGDOLL &&
		         (positivePulse || decreasePulse)){
			AdjustRagdollMenuValue(decreasePulse ? -1 : 1);
		}else if(gVrMenuPage == VR_MENU_PAGE_DEFORMATION &&
		         (positivePulse || decreasePulse)){
			AdjustDeformationMenuValue(decreasePulse ? -1 : 1);
		}else if(gVrMenuPage == VR_MENU_PAGE_HUD &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			switch(gVrHudSelection){
			case VR_HUD_PRESET:
				// From anything custom the switch lands on immersive.
				ApplyHudPreset(
					CurrentHudPreset() == VR_HUD_PRESET_IMMERSIVE ?
						VR_HUD_PRESET_CLASSIC :
						VR_HUD_PRESET_IMMERSIVE);
				break;
			case VR_HUD_ENABLED:
				gGameplayHudEnabled = !gGameplayHudEnabled;
				SaveGameplayHud();
				break;
			case VR_HUD_HORIZONTAL_SCALE:
				gHudWidthPercent = Min(Max(
					gHudWidthPercent+direction*5, 50), 200);
				SaveVrInteger("HudWidthPercent", gHudWidthPercent);
				break;
			case VR_HUD_SCALE:
				gHudScalePercent = Min(Max(
					gHudScalePercent+direction*5, 50), 200);
				SaveVrInteger("HudScalePercent", gHudScalePercent);
				break;
			case VR_HUD_OFFSET_X:
				gHudOffsetXCm = Min(Max(
					gHudOffsetXCm+direction, -100), 100);
				SaveVrInteger("HudOffsetXCm", gHudOffsetXCm);
				break;
			case VR_HUD_OFFSET_Y:
				gHudOffsetYCm = Min(Max(
					gHudOffsetYCm+direction, -100), 100);
				SaveVrInteger("HudOffsetYCm", gHudOffsetYCm);
				break;
			case VR_HUD_PANEL:
				gVrWristPanelEdit = (gVrWristPanelEdit+
					WRIST_PANEL_COUNT+direction)%WRIST_PANEL_COUNT;
				break;
			case VR_HUD_PANEL_SHOW:
				gWristPanelOn[gVrWristPanelEdit] =
					!gWristPanelOn[gVrWristPanelEdit];
				SaveWristPanels();
				break;
			case VR_HUD_PANEL_HAND:
				gWristPanelHand[gVrWristPanelEdit] =
					gWristPanelHand[gVrWristPanelEdit] ? 0 : 1;
				SaveWristPanels();
				break;
			case VR_HUD_PANEL_SIDE:
				gWristPanelUnderside[gVrWristPanelEdit] =
					!gWristPanelUnderside[gVrWristPanelEdit];
				SaveWristPanels();
				break;
			case VR_HUD_PANEL_GAZE:
				gWristPanelGaze = !gWristPanelGaze;
				SaveWristPanels();
				break;
			case VR_HUD_PANEL_GAZE_RANGE:
				gWristPanelGazeRangeCm = clamp(
					gWristPanelGazeRangeCm+direction, 20, 200);
				SaveWristPanels();
				break;
			case VR_HUD_PANEL_CALIBRATE:
				gVrMenuPage = VR_MENU_PAGE_WRIST_RADAR;
				gVrWristRadarSelection = 0;
				break;
			case VR_HUD_WRIST_IN_VEHICLE:
				gWristPanelsInVehicle = !gWristPanelsInVehicle;
				SaveWristPanels();
				break;
			case VR_HUD_WEAPON_PANEL:
				gHudWeaponPanel = !gHudWeaponPanel;
				SaveVrInteger("HudWeaponPanel",
					gHudWeaponPanel ? 1 : 0);
				break;
			case VR_HUD_CLOCK:
				gHudClock = !gHudClock;
				SaveVrInteger("HudClock", gHudClock ? 1 : 0);
				break;
			case VR_HUD_SPEEDOMETER:
				gVrSpeedometerReturnPage = VR_MENU_PAGE_HUD;
				gVrMenuPage = VR_MENU_PAGE_SPEEDOMETER;
				break;
			case VR_HUD_NOTIFICATIONS:
				gVrMenuPage = VR_MENU_PAGE_HUD_NOTIFICATIONS;
				break;
			case VR_HUD_BACK:
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
				break;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_HUD_NOTIFICATIONS &&
		         (positivePulse || decreasePulse)){
			if(gVrHudNotificationSelection == kHudNotificationCount)
				gVrMenuPage = VR_MENU_PAGE_HUD;
			else{
				auto &notification = gHudNotifications[gVrHudNotificationSelection];
				notification.enabled = !notification.enabled;
				SaveVrInteger(notification.key, notification.enabled ? 1 : 0);
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_WRIST_RADAR &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			const int step = direction*repeatMagnitude;
			const int placementStep = direction*(gVrWristCalibrationTurbo ? 100 : 5);
			const int panel = gVrWristPanelEdit;
			const int side = gWristPanelUnderside[panel] ?
				WRIST_SIDE_INNER : WRIST_SIDE_OUTER;
			const int other = side == WRIST_SIDE_INNER ?
				WRIST_SIDE_OUTER : WRIST_SIDE_INNER;
			const int context = gVrWristContextEdit;
			const int slot = WRIST_SLOT(context, side);
			const int otherSlot = WRIST_SLOT(context, other);
			CVehicle *placementVehicle=FindPlayerVehicle();
			bool placementHandled=false;
			if(context!=WRIST_CONTEXT_DEFAULT && placementVehicle &&
			   context==ActiveWristContext() && (placementVehicle->IsCar() || placementVehicle->IsBoat())){
				const int model=placementVehicle->GetModelIndex();
				const int set=ModelSets::GetVehiclePlacementSet(model);
				const std::string prefix=VehiclePlacement::panelName(panel);
				const char *suffix=nil;float fallback=0,increment=placementStep*.1f;
				switch(gVrWristRadarSelection){
				case VR_WRIST_ACROSS:suffix="X";fallback=gWristAcross[panel][slot]*.1f;break;
				case VR_WRIST_ALONG:suffix="Y";fallback=gWristAlong[panel][slot]*.1f;break;
				case VR_WRIST_LIFT:suffix="Z";fallback=gWristLift[panel][slot]*.1f;break;
				case VR_WRIST_PITCH:suffix="Pitch";break;
				case VR_WRIST_YAW:suffix="Yaw";break;
				case VR_WRIST_ROLL:suffix="Roll";break;
				case VR_WRIST_SIZE:suffix="Size";fallback=gWristSize[panel][slot];increment=step;break;
				case VR_WRIST_RESET:{
					VehiclePlacement::Store &s=VehiclePlacement::runtime();VehiclePlacement::Pack next=s.personal;
					auto &entry=next.entries[VehiclePlacement::section(set,model)];
					const char *keys[]={"X","Y","Z","Pitch","Yaw","Roll","Size"};for(auto key:keys)entry.erase(prefix+key);
					std::string error;if(next.save(VehiclePlacement::personalPath(),error))s.personal=next;
					placementHandled=true;break;}
				}
				if(suffix){std::string key=prefix+suffix;float lo,hi;VehiclePlacement::limits(key,lo,hi);
					float value=VehiclePlacement::runtime().value(set,model,key,fallback);
					VehiclePlacement::savePersonal(set,model,key,std::max(lo,std::min(hi,value+increment)));placementHandled=true;}
			}
			// Any placement change claims the context being edited; the two
			// rows above it belong to the panel itself and do not.
			if(gVrWristRadarSelection > VR_WRIST_HAND &&
			   gVrWristRadarSelection < VR_WRIST_BACK)
				OwnWristContext(panel, context);
			if(!placementHandled) switch(gVrWristRadarSelection){
			case VR_WRIST_CONTEXT:
				gVrWristContextEdit =
					(gVrWristContextEdit+WRIST_CONTEXT_COUNT+
					 (step > 0 ? 1 : -1)) % WRIST_CONTEXT_COUNT;
				break;
			case VR_WRIST_SIDE:
				// The same setting the HUD page shows: switching it here both
				// moves the panel and picks the values being edited.
				gWristPanelUnderside[panel] = !gWristPanelUnderside[panel];
				SaveWristPanels();
				break;
			case VR_WRIST_HAND:
				gWristPanelHand[panel] = 1-gWristPanelHand[panel];
				SaveWristPanels();
				break;
			case VR_WRIST_ALONG:
				gWristAlong[panel][slot] = Min(Max(
					gWristAlong[panel][slot]+placementStep, -300), 300);
				SaveWristPanels();
				break;
			case VR_WRIST_ACROSS:
				gWristAcross[panel][slot] = Min(Max(
					gWristAcross[panel][slot]+placementStep, -300), 300);
				SaveWristPanels();
				break;
			case VR_WRIST_LIFT:
				gWristLift[panel][slot] = Min(Max(
					gWristLift[panel][slot]+placementStep, -300), 300);
				SaveWristPanels();
				break;
			case VR_WRIST_PITCH:
				gWristPitch[panel][slot] = WrapWristAngle(
					gWristPitch[panel][slot]+placementStep);
				SaveWristPanels();
				break;
			case VR_WRIST_YAW:
				gWristYaw[panel][slot] = WrapWristAngle(
					gWristYaw[panel][slot]+placementStep);
				SaveWristPanels();
				break;
			case VR_WRIST_ROLL:
				gWristRoll[panel][slot] = WrapWristAngle(
					gWristRoll[panel][slot]+placementStep);
				SaveWristPanels();
				break;
			case VR_WRIST_COLOUR_RED:
			case VR_WRIST_COLOUR_GREEN:
			case VR_WRIST_COLOUR_BLUE: {
				static const char *const key[3] = {
					"AmmoColourRed", "AmmoColourGreen",
					"AmmoColourBlue"
				};
				const int channel =
					gVrWristRadarSelection-VR_WRIST_COLOUR_RED;
				gAmmoColour[channel] = Min(Max(
					gAmmoColour[channel]+step*5, 0), 255);
				SaveVrInteger(key[channel], gAmmoColour[channel]);
				break;
			}
			case VR_WRIST_SIZE:
				gWristSize[panel][slot] = Min(Max(
					gWristSize[panel][slot]+step, 40), 250);
				SaveWristPanels();
				break;
			case VR_WRIST_COPY:
				// A starting point, not a result: the other side is
				// usually close enough to calibrate from.
				gWristAlong[panel][slot] = gWristAlong[panel][otherSlot];
				gWristAcross[panel][slot] = gWristAcross[panel][otherSlot];
				gWristLift[panel][slot] = gWristLift[panel][otherSlot];
				gWristPitch[panel][slot] = gWristPitch[panel][otherSlot];
				gWristYaw[panel][slot] = gWristYaw[panel][otherSlot];
				gWristRoll[panel][slot] = gWristRoll[panel][otherSlot];
				gWristSize[panel][slot] = gWristSize[panel][otherSlot];
				SaveWristPanels();
				break;
			case VR_WRIST_RESET:
				// A vehicle context resets by going back to inheriting the
				// on-foot placement, which is more useful than zeroes.
				if(context != WRIST_CONTEXT_DEFAULT){
					gWristContextOwned[panel][context] = false;
					SaveWristPanels();
					break;
				}
				gWristAlong[panel][slot] = 0;
				gWristAcross[panel][slot] = 0;
				gWristLift[panel][slot] = 0;
				gWristPitch[panel][slot] = 0;
				gWristYaw[panel][slot] = 0;
				gWristRoll[panel][slot] = 0;
				gWristSize[panel][slot] = 100;
				SaveWristPanels();
				break;
			case VR_WRIST_BACK:
				gVrMenuPage = VR_MENU_PAGE_HUD;
				break;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_MIRRORS && (positivePulse || decreasePulse)){
			if(*CurrentMenuSelection() == QuestVehicleMirrors::BackRow) ReturnFromCurrentMenuPage();
			else QuestVehicleMirrors::MenuAction(*CurrentMenuSelection(), (decreasePulse ? -1 : 1)*repeatMagnitude);
		}else if(gVrMenuPage == VR_MENU_PAGE_SPEEDOMETER && (positivePulse || decreasePulse)){
			if(*CurrentMenuSelection() == QuestSpeedometer::BackRow) ReturnFromCurrentMenuPage();
			else QuestSpeedometer::MenuAction(*CurrentMenuSelection(), (decreasePulse ? -1 : 1)*repeatMagnitude);
		}else if(gVrMenuPage == VR_MENU_PAGE_RADIO && (positivePulse || decreasePulse)){
            if(gVrRadioSelection == QuestRadio::BackRow) ReturnFromCurrentMenuPage();
            else QuestRadio::MenuAction(gVrRadioSelection, (decreasePulse ? -1 : 1)*repeatMagnitude);
		}else if(gVrMenuPage == VR_MENU_PAGE_PDA && (positivePulse || decreasePulse)){
			if(gVrPdaSelection == QuestPda::BackRow) ReturnFromCurrentMenuPage();
			else QuestPda::MenuAction(gVrPdaSelection, (decreasePulse ? -1 : 1)*repeatMagnitude);
		}else if(gVrMenuPage == VR_MENU_PAGE_VEHICLE &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			// Forward button fire also applies to the third-person fallback.
			const bool cockpitLocked =
				OculusVR::IsQuestVehicleThirdPerson() &&
				gVrVehicleSelection != VR_VEHICLE_KIND &&
				gVrVehicleSelection != VR_VEHICLE_PAGE &&
				gVrVehicleSelection != VR_VEHICLE_THIRD_PERSON &&
				gVrVehicleSelection != VR_VEHICLE_SITTING_BODY_IK &&
				gVrVehicleSelection != VR_VEHICLE_FORWARD_FIRE &&
				gVrVehicleSelection != VR_VEHICLE_BACK;
			if(!cockpitLocked)
			switch(gVrVehicleSelection){
			case VR_VEHICLE_THIRD_PERSON:
				OculusVR::ToggleQuestVehicleThirdPerson();
				break;
			case VR_VEHICLE_KIND:
				OculusVR::CycleQuestVehicleKind(direction);
				break;
			case VR_VEHICLE_DRIVING_TYPE:
				OculusVR::CycleQuestVehicleKindDrivingType(direction);
				break;
			case VR_VEHICLE_SITTING_BODY_IK:
				LoadPersistentBodyIKSettings();
				gVehicleBodyIKEnabled = !gVehicleBodyIKEnabled;
				SavePersistentBodyIKSettings();
				VrBodyIK::Reset();
				break;
			case VR_VEHICLE_FORWARD_FIRE:
				OculusVR::SetQuestVehicleForwardFireEnabled(
					!OculusVR::IsQuestVehicleForwardFireEnabled());
				break;
			case VR_VEHICLE_DEFAULT_SEAT_HEIGHT:
				OculusVR::AdjustQuestDefaultVehicleSeatHeightCm(
					direction*repeatMagnitude);
				break;
			case VR_VEHICLE_DEFAULT_SEAT_FORWARD:
				OculusVR::AdjustQuestDefaultVehicleSeatDistanceCm(
					direction*repeatMagnitude);
				break;
			case VR_VEHICLE_GLOBAL_SEAT_HEIGHT:
				if(!OculusVR::HasQuestDefaultVehicleViewOffsetTarget())
					OculusVR::AdjustQuestVehicleGlobalSeatHeightCm(
						direction*repeatMagnitude);
				break;
			case VR_VEHICLE_GLOBAL_SEAT_FORWARD:
				if(!OculusVR::HasQuestDefaultVehicleViewOffsetTarget())
					OculusVR::AdjustQuestVehicleGlobalSeatDistanceCm(
						direction*repeatMagnitude);
				break;
			case VR_VEHICLE_MODEL_SEAT_HEIGHT:
				OculusVR::AdjustQuestVehicleModelSeatHeightCm(
					direction*repeatMagnitude);
				break;
			case VR_VEHICLE_MODEL_SEAT_FORWARD:
				OculusVR::AdjustQuestVehicleModelSeatDistanceCm(
					direction*repeatMagnitude);
				break;
			case VR_VEHICLE_WINDOWS_VISIBLE:
				OculusVR::ToggleQuestCarWindowsVisible();
				break;
			case VR_VEHICLE_DAMAGED_HOOD:
				OculusVR::CycleQuestDamagedHoodMode(direction);
				break;
			case VR_VEHICLE_PAGE:
				gVrVehicleSubpage = 1-gVrVehicleSubpage;
				break;
			case VR_VEHICLE_MOTION_HAND:
				OculusVR::ToggleQuestMotionSteeringHand();
				break;
			case VR_VEHICLE_WHEEL_VISIBLE:
				OculusVR::ToggleQuestImmersiveCarWheelVisible();
				break;
			case VR_VEHICLE_MODEL_WHEEL_VISIBLE:
				OculusVR::ToggleQuestVehicleModelWheelVisibility();
				break;
			case VR_VEHICLE_WHEEL_HAND_PULL_BACK:
				OculusVR::AdjustQuestWheelHandPullBackMm(direction);
				break;
			case VR_VEHICLE_HANDLE_HIGHLIGHTS:
				OculusVR::ToggleQuestVehicleHandleHighlights();
				break;
			case VR_VEHICLE_CABIN_CONTROLS:
				OculusVR::ToggleQuestPhysicalCabinControls();
				break;
			case VR_VEHICLE_BIKE_LOCK_HORIZON:
				OculusVR::ToggleQuestBikeHorizonLock();
				break;
			case VR_VEHICLE_BIKE_THROTTLE:
				OculusVR::ToggleQuestBikeManualThrottle();
				break;
			case VR_VEHICLE_BIKE_VISUAL_LEAN:
				OculusVR::AdjustQuestBikeVisualLeanPercent(direction);
				break;
			case VR_VEHICLE_BIKE_VIEW_TILT:
				OculusVR::ToggleQuestBikeViewFollowsTilt();
				break;
			case VR_VEHICLE_BIKE_THROW_RIDER:
				OculusVR::ToggleQuestBikeRiderCanBeThrown();
				break;
			case VR_VEHICLE_SPEEDOMETER:
				gVrSpeedometerReturnPage = VR_MENU_PAGE_VEHICLE;
				gVrMenuPage = VR_MENU_PAGE_SPEEDOMETER;
				break;
			case VR_VEHICLE_MIRRORS:
				gVrMenuPage = VR_MENU_PAGE_MIRRORS;
				*CurrentMenuSelection() = 0;
				break;
			case VR_VEHICLE_CALIBRATION:
				if(OculusVR::IsQuestVehicleCalibrationAvailable()){
					gVrMenuPage =
						VR_MENU_PAGE_VEHICLE_CALIBRATION;
					gVrVehicleCalibrationSelection = 0;
					gVrVehicleCalibrationHand = 0;
					OculusVR::SetQuestVehicleCalibrationPreview(
						true);
				}
				break;
			case VR_VEHICLE_BACK:
				ReturnFromCurrentMenuPage();
				break;
			}
		}else if(gVrMenuPage ==
		         VR_MENU_PAGE_VEHICLE_CALIBRATION &&
		         (positivePulse || decreasePulse)){
			const int valueCount =
				OculusVR::GetQuestVehicleCalibrationItemCount();
			const int direction = decreasePulse ? -1 : 1;
			const int item = OculusVR::GetQuestVehicleCalibrationItemForRow(
				gVrVehicleCalibrationSelection);
			if(item == OculusVR::QUEST_VEHICLE_CAL_HAND)
				gVrVehicleCalibrationHand =
					1-gVrVehicleCalibrationHand;
			else if(gVrVehicleCalibrationSelection < valueCount)
				OculusVR::AdjustQuestVehicleCalibrationValue(
					gVrVehicleCalibrationHand,
					item,
					direction*repeatMagnitude);
			else{
				OculusVR::SetQuestVehicleCalibrationPreview(
					false);
				gVrMenuPage = VR_MENU_PAGE_VEHICLE;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_LOCOMOTION &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			switch(gVrLocomotionSelection){
			case VR_LOCOMOTION_COMFORT_PRESET: {
				const int next = (gVrComfortPreset + VrComfortPresets::COMFORT_PRESET_COUNT + direction) %
					VrComfortPresets::COMFORT_PRESET_COUNT;
				ApplyVrComfortPreset(next);
				break;
			}
			case VR_LOCOMOTION_COMFORT_VIGNETTE:
				gComfortVignette = gComfortVignette ? 0 : 1;
				SaveVrInteger("ComfortVignette", gComfortVignette);
				break;
			case VR_LOCOMOTION_VIGNETTE_STRENGTH:
				gComfortVignetteStrength = VrComfortVignette::ClampStrengthPercent(
					gComfortVignetteStrength + direction * 5);
				SaveVrInteger("ComfortVignetteStrength", gComfortVignetteStrength);
				break;
			case VR_LOCOMOTION_SEATED_MODE:
				gSeatedMode = gSeatedMode ? 0 : 1;
				SaveVrInteger("SeatedMode", gSeatedMode);
				break;
			case VR_LOCOMOTION_SEATED_HEIGHT:
				gSeatedHeightOffsetCm = clamp(
					gSeatedHeightOffsetCm + direction * 2, -40, 60);
				SaveVrInteger("SeatedHeightOffsetCm", gSeatedHeightOffsetCm);
				break;
			case VR_LOCOMOTION_PHYSICAL_CROUCH:
				gPhysicalCrouch = gPhysicalCrouch ? 0 : 1;
				SaveVrInteger("PhysicalCrouch", gPhysicalCrouch);
				break;
			case VR_LOCOMOTION_MOVEMENT_ORIENTATION:
				// BODY ignores physical rotation: a standing player who turns
				// around and pushes forward walks the way they used to face.
				// It stays on the page for anyone who wants it, but a brushed
				// stick or trigger steps over it -- only a deliberate press
				// selects it. Leaving BODY works either way.
				if(selectPulse)
					gQuestMovementOrientation =
						(gQuestMovementOrientation+1) %
						QUEST_MOVEMENT_ORIENTATION_COUNT;
				else{
					int next = gQuestMovementOrientation;
					do
						next = (next+
							QUEST_MOVEMENT_ORIENTATION_COUNT+
							direction) %
							QUEST_MOVEMENT_ORIENTATION_COUNT;
					while(next == QUEST_MOVEMENT_ORIENTATION_BODY);
					gQuestMovementOrientation = next;
				}
				SaveVrInteger("MovementOrientation",
					gQuestMovementOrientation);
				break;
			case VR_LOCOMOTION_TURN_MODE:
				gQuestTurnMode =
					(gQuestTurnMode+QUEST_TURN_MODE_COUNT+
					 direction) % QUEST_TURN_MODE_COUNT;
				SaveVrInteger("TurnMode", gQuestTurnMode);
				break;
			case VR_LOCOMOTION_TURN_SENSITIVITY:
				if(gQuestMovementOrientation ==
				   QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL){
					gQuestHeadSteeringSensitivityPercent = Min(Max(
						gQuestHeadSteeringSensitivityPercent+
						 direction*5, 25), 300);
					SaveVrInteger("HeadSteeringSensitivityPercent",
						gQuestHeadSteeringSensitivityPercent);
				}else{
					gQuestTurnSensitivityPercent = Min(Max(
						gQuestTurnSensitivityPercent+
						 direction*5, 25), 300);
					SaveVrInteger("TurnSensitivityPercent",
						gQuestTurnSensitivityPercent);
				}
				break;
			case VR_LOCOMOTION_CUTSCENES:
				// Load first in case game-data storage became ready after startup.
				LoadPersistentCutsceneModeSettings();
				gCutsceneMode = (gCutsceneMode+2+
					(decreasePulse ? -1 : 1))%2;
				SavePersistentCutsceneModeSettings();
				// Keep the legacy INI value updated for older builds too.
				SaveVrInteger("CutsceneMode", gCutsceneMode);
				break;
			case VR_LOCOMOTION_HEAD_BOBBING:
				gQuestHeadBobbing = !gQuestHeadBobbing;
				SaveVrInteger("HeadBobbing", gQuestHeadBobbing);
				break;
			case VR_LOCOMOTION_BORDERS:
				QuestGameSettings::ToggleCinemaBorders();
				break;
			case VR_LOCOMOTION_KNOCKDOWN_TILT:
				if(ModelSets::IsModernActive()){
					LoadXboxHeadFit();
					gXboxHeadFit.Adjust(QuestHeadCalibration::BONE_VIEW,1);
					SaveXboxHeadFit();
				}else androidgame::VrToggleKnockdownTilt();
				break;
			case VR_LOCOMOTION_FALL_VIEW:
				androidgame::VrToggleImmersiveFallView();
				break;
			case VR_LOCOMOTION_BODY_IK:
				LoadPersistentBodyIKSettings();
				gBodyIKEnabled = !gBodyIKEnabled;
				SavePersistentBodyIKSettings();
				// Never reuse body/arm caches across an ownership switch.
				VrBodyIK::Reset();
				break;
			case VR_LOCOMOTION_HEAD_CALIBRATION:
				LoadXboxHeadFit();
				gVrHeadCalibrationSelection=0;
				gXboxHeadFitNotice[0]='\0';
				gVrMenuPage=VR_MENU_PAGE_HEAD_CALIBRATION;
				break;
			case VR_LOCOMOTION_REFRESH_RATE: {
				int rates[16];
				int count = androidgame::GetSupportedRefreshRates(rates, 16);
				if(count <= 0){
					static const int fallbackRates[] = { 72, 80, 90, 120 };
					count = (int)(sizeof(fallbackRates)/sizeof(fallbackRates[0]));
					for(int i = 0; i < count; i++)
						rates[i] = fallbackRates[i];
				}
				int index = 0;
				for(int i = 0; i < count; i++)
					if(rates[i] == gQuestRefreshRateHz)
						index = i;
				index = (index + direction + count) % count;
				gQuestRefreshRateHz = rates[index];
				SaveVrInteger("RefreshRate", gQuestRefreshRateHz);
				androidgame::SetPreferredRefreshRate(
					gQuestRefreshRateHz);
				break;
			}
			case VR_LOCOMOTION_SNAP_ANGLE:
				gQuestSnapTurnAngleDegrees += direction*15;
				if(gQuestSnapTurnAngleDegrees < 15)
					gQuestSnapTurnAngleDegrees = 90;
				if(gQuestSnapTurnAngleDegrees > 90)
					gQuestSnapTurnAngleDegrees = 15;
				SaveVrInteger("SnapTurnAngleDegrees",
					gQuestSnapTurnAngleDegrees);
				break;
			case VR_LOCOMOTION_RECENTER:
				// Same operation as the both-grips chord: drop the anchor and
				// let VrUpdateFirstPersonAnchor latch the pose being held now.
				// A player who sat down to start and then stood up is riding an
				// eye height taken while seated until this runs.
				androidgame::VrRecenterView();
				gVrMenuVisible = false;
				break;
			case VR_LOCOMOTION_BACK:
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
				break;
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_HEAD_CALIBRATION &&
		         (positivePulse || decreasePulse)){
			using namespace QuestHeadCalibration;
			LoadXboxHeadFit();
			const int row=gVrHeadCalibrationSelection;
			gXboxHeadFitNotice[0]='\0';
			if(row<VALUE_COUNT){
				gXboxHeadFit.Adjust(row,decreasePulse ? -1 : 1);
				SaveXboxHeadFit();
			}else if(positivePulse){
				if(row==SAVE){
					gXboxHeadFit.Save(); SaveXboxHeadFit(true);
					strcpy(gXboxHeadFitNotice,"PERSONAL DEFAULT SAVED - VALUES ALSO SURVIVE RESTART");
				}else if(row==RESTORE){
					gXboxHeadFit.Restore(); SaveXboxHeadFit();
					strcpy(gXboxHeadFitNotice,"PERSONAL DEFAULT RESTORED");
				}else if(row==FACTORY){
					gXboxHeadFit.Reset(); SaveXboxHeadFit();
					strcpy(gXboxHeadFitNotice,"FACTORY FIT RESTORED - PERSONAL DEFAULT KEPT");
				}else if(row==RECENTER){
					androidgame::VrRecenterView(); gVrMenuVisible=false;
				}else if(row==BACK) ReturnFromCurrentMenuPage();
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_CONTROLS &&
		         (positivePulse || decreasePulse)){
			const int direction = decreasePulse ? -1 : 1;
			std::vector<VrControlsRow> rows;
			BuildVrControlsRows(rows);
			if(gVrControlsSelection >= 0 &&
			   gVrControlsSelection < static_cast<int>(rows.size())){
				const VrControlsRow row = rows[gVrControlsSelection];
				const auto ctrl = gVrProfileStore.EffectiveController();
				const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
				if(row.kind != VR_CTRL_ROW_DELETE_PROFILE)
					gVrControlsDeleteArmed = false;

				switch(row.kind){
				case VR_CTRL_ROW_CONTROLLER: {
					const int cur = static_cast<int>(gVrProfileStore.SelectionMode());
					const int next = (cur + VrControllerProfiles::CONTROLLER_SELECT_COUNT + direction) %
					                 VrControllerProfiles::CONTROLLER_SELECT_COUNT;
					gVrProfileStore.SetSelectionMode(
						static_cast<VrControllerProfiles::ControllerSelectionMode>(next));
					gVrProfileStore.Save(VrProfilesIniPath());
					break;
				}
				case VR_CTRL_ROW_PROFILE:
					if(gVrProfileStore.CycleActiveProfile(ctrl, direction))
						gVrProfileStore.Save(VrProfilesIniPath());
					break;
				case VR_CTRL_ROW_DIAGRAM:
					if(selectPulse || increasePulse){
						gVrMenuPage = VR_MENU_PAGE_CONTROLLER_DIAGRAM;
						gVrDiagramSelection = 0;
					}
					break;
				case VR_CTRL_ROW_NEW_PROFILE:
					if(selectPulse || increasePulse){
						if(gVrProfileStore.CreateProfileFromDefault(ctrl) > 0)
							gVrProfileStore.Save(VrProfilesIniPath());
					}
					break;
				case VR_CTRL_ROW_DELETE_PROFILE:
					if(!decreasePulse && gVrProfileStore.CanDeleteActiveProfile(ctrl)){
						if(!gVrControlsDeleteArmed){
							gVrControlsDeleteArmed = true;
						}else if(gVrProfileStore.DeleteActiveProfile(ctrl)){
							gVrProfileStore.Save(VrProfilesIniPath());
							gVrControlsDeleteArmed = false;
						}
					}else{
						gVrControlsDeleteArmed = false;
					}
					break;
				case VR_CTRL_ROW_BINDING:
					if(gVrProfileStore.CanEditActiveProfile(ctrl) && row.source >= 0){
						int target = profile.bindings[row.source] + direction;
						if(target < VrControllerProfiles::ACTION_NONE)
							target = VrControllerProfiles::ACTION_TARGET_COUNT - 1;
						if(target >= VrControllerProfiles::ACTION_TARGET_COUNT)
							target = VrControllerProfiles::ACTION_NONE;
						if(gVrProfileStore.SetBinding(ctrl, row.source, target))
							gVrProfileStore.Save(VrProfilesIniPath());
					}
					break;
				case VR_CTRL_ROW_LOOK_BEHIND:
					if(gVrProfileStore.SetStickLookBehind(ctrl, !profile.stickLookBehind))
						gVrProfileStore.Save(VrProfilesIniPath());
					break;
				case VR_CTRL_ROW_CROUCH:
					if(gVrProfileStore.SetStickCrouch(ctrl, !profile.stickCrouch))
						gVrProfileStore.Save(VrProfilesIniPath());
					break;
				case VR_CTRL_ROW_GRIP_FORCE_GATE:
					if(gVrProfileStore.SetGripForceGate(ctrl, !profile.gripForceGate))
						gVrProfileStore.Save(VrProfilesIniPath());
					break;
				case VR_CTRL_ROW_GRIP_THRESHOLD:
					if(profile.gripForceGate){
						if(gVrProfileStore.SetGripThresholdPercent(ctrl,
							profile.gripThresholdPercent + direction * 5))
							gVrProfileStore.Save(VrProfilesIniPath());
					}
					break;
				case VR_CTRL_ROW_SOUTHPAW:
					gSouthpawMode = gSouthpawMode ? 0 : 1;
					SaveVrInteger("SouthpawMode", gSouthpawMode);
					break;
				case VR_CTRL_ROW_STICK_DEADZONE:
					gStickDeadzonePercent = clamp(
						gStickDeadzonePercent + direction,
						VrStickResponse::kMinDeadzonePercent,
						VrStickResponse::kMaxDeadzonePercent);
					SaveVrInteger("StickDeadzonePercent", gStickDeadzonePercent);
					break;
				case VR_CTRL_ROW_STICK_CURVE:
					gStickResponseCurvePercent = clamp(
						gStickResponseCurvePercent + direction * 10,
						VrStickResponse::kMinCurvePercent,
						VrStickResponse::kMaxCurvePercent);
					SaveVrInteger("StickResponseCurvePercent",
						gStickResponseCurvePercent);
					break;
				case VR_CTRL_ROW_HAPTIC_STRENGTH:
					gHapticStrengthPercent = clamp(
						gHapticStrengthPercent + direction * 10, 0, 200);
					SaveVrInteger("HapticStrengthPercent", gHapticStrengthPercent);
					androidgame::TriggerHapticPulse(0, 0.45f, 45, 0.5f);
					androidgame::TriggerHapticPulse(1, 0.45f, 45, 0.5f);
					break;
				case VR_CTRL_ROW_DRIVING_GRIP_TOGGLE:
					gDrivingGripToggle = gDrivingGripToggle ? 0 : 1;
					SaveVrInteger("DrivingGripToggle", gDrivingGripToggle);
					break;
				case VR_CTRL_ROW_FOREGRIP_TOGGLE:
					gForegripToggle = gForegripToggle ? 0 : 1;
					SaveVrInteger("ForegripToggle", gForegripToggle);
					break;
				case VR_CTRL_ROW_VEHICLE_REMAPPING:
					gVehicleRemapping = gVehicleRemapping ? 0 : 1;
					SaveVrInteger("VehicleRemapping", gVehicleRemapping);
					break;
				case VR_CTRL_ROW_BACK:
					gVrMenuPage = VR_MENU_PAGE_SETTINGS;
					break;
				}
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_CONTROLLER_DIAGRAM &&
		         (positivePulse || decreasePulse)){
			if(selectPulse)
				androidgame::VrDiagramToggleLegendMode();
			else if(increasePulse)
				androidgame::VrDiagramCycleController(1);
			else if(decreasePulse)
				androidgame::VrDiagramCycleController(-1);
		}else if(gVrMenuPage == VR_MENU_PAGE_CALIBRATION && (positivePulse || decreasePulse)){
			using namespace VrWeaponCalibrationMenu;
			const int row = gVrCalibrationSelection;
			const int weaponType = OculusVR::GetQuestCalibrationWeaponType(gVrCalibrationHand);
			const int item = ValueItem(gVrCalibrationGroup, row);
			gVrCalibrationNotice[0] = '\0';
			if(row == HAND)
				gVrCalibrationHand = 1-gVrCalibrationHand;
			else if(row == STEP)
				gVrCalibrationTurbo = !gVrCalibrationTurbo;
			else if(item >= 0)
				OculusVR::AdjustQuestCalibrationValue(gVrCalibrationHand, weaponType,
					item, (decreasePulse ? -1 : 1)*StepSize(gVrCalibrationTurbo));
			else if(gVrCalibrationGroup >= 0){
				if(row == GROUP_BACK) ReturnFromCurrentMenuPage();
			}else if(row >= AIM_OFFSET && row <= SUPPORT_ROTATION){
				gVrCalibrationGroup = row-AIM_OFFSET;
				gVrCalibrationSelection = 2;
			}else if(row == STYLE)
				OculusVR::AdjustQuestCalibrationValue(gVrCalibrationHand, weaponType, 18,
					decreasePulse ? -1 : 1);
			else if(row == LASER)
				OculusVR::CycleQuestWeaponLaserOverride(weaponType, decreasePulse ? -1 : 1);
			else if(row == DUAL_WIELD)
				OculusVR::ToggleQuestDualWield(weaponType);
			else if(positivePulse){
				if(row == SAVE_DEFAULT){
					OculusVR::SaveQuestCalibrationDefault(gVrCalibrationHand, weaponType);
					strcpy(gVrCalibrationNotice, "DEFAULT SAVED FOR THIS WEAPON AND HAND");
				}else if(row == RESTORE_DEFAULT){
					OculusVR::RestoreQuestCalibrationDefault(gVrCalibrationHand, weaponType);
					strcpy(gVrCalibrationNotice, "DEFAULT RESTORED FOR THIS WEAPON AND HAND");
				}else if(row == COPY_HAND){
					OculusVR::CopyQuestCalibrationToOtherHand(gVrCalibrationHand, weaponType);
					snprintf(gVrCalibrationNotice, sizeof(gVrCalibrationNotice),
						"VALUES COPIED TO %s HAND", gVrCalibrationHand == 0 ? "RIGHT" : "LEFT");
				}else if(row == FACTORY_DEFAULT){
					OculusVR::RestoreQuestCalibrationDefault(gVrCalibrationHand, weaponType, true);
					strcpy(gVrCalibrationNotice, "FACTORY VALUES RESTORED - SAVED DEFAULT KEPT");
				}else if(row == BACK)
					ReturnFromCurrentMenuPage();
			}
		}else if(gVrMenuPage == VR_MENU_PAGE_HOLSTERS){
			const int points = OculusVR::GetQuestHolsterPointCount();
			if(gVrHolsterSelection < points &&
			   (positivePulse || decreasePulse))
				OculusVR::CycleQuestHolsterPointSlot(
					gVrHolsterSelection,
					decreasePulse ? -1 : 1);
			else if(gVrHolsterSelection == points && (positivePulse || decreasePulse))
				OculusVR::CycleQuestHolsterGrabDistance(decreasePulse ? -1 : 1);
			else if(gVrHolsterSelection == points+1 && (positivePulse || decreasePulse))
				OculusVR::ToggleQuestHolsteredWeaponsVisible();
			else if(gVrHolsterSelection == points+2 && positivePulse)
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
		}else if(gVrMenuPage == VR_MENU_PAGE_CHEATS){
			if((increasePulse || decreasePulse) && !selectPulse)
				CycleQuestCheatMenuSelection(decreasePulse ? -1 : 1);
			else if(selectPulse)
				ActivateQuestCheatMenuSelection();
		}else if(gVrMenuPage == VR_MENU_PAGE_MISSIONS && selectPulse){
			if(gVrMissionCategory < 0){
				gVrMissionCategory = gVrMissionCategorySelection;
				gVrMissionSelection = 0;
			}else if(ActivateVrMission(gVrMissionCategory,
			          gVrMissionSelection)){
				gVrMenuVisible = false;
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
			}else{
				snprintf(gVrCheatStatus, sizeof(gVrCheatStatus),
					"MISSION NOT SAFE RIGHT NOW");
				gVrCheatStatusFrames = 120;
			}
		}

		const bool back = !pdaWorldMode && (in.b || (!pdaLocked && in.leftStickClick));
		const bool backPulse = back && !gVrMenuBackDown;
		if(backPulse) {
			if(pdaLocked && pdaActive) {
				if(!VrPdaNavigateBack()) {
					QuestPda::OpenApp(QuestPdaLayout::AppHome);
				}
			} else {
				ReturnFromCurrentMenuPage();
			}
		}
		if(actionSelection != previousSelection)
			gVrControlsDeleteArmed = false;
		PlaySharedSettingsFeedback(previousPage, actionSelection, itemCount,
			positivePulse || decreasePulse, backPulse, actionSelection != previousSelection);
		gVrMenuBackDown = back;
		if(gVrCheatStatusFrames > 0)
			gVrCheatStatusFrames--;
	}else{
		gVrMenuIncreaseDown = false;
		gVrMenuDecreaseDown = false;
		gVrCheatCycleDown = false;
	}

	if(gDebugPreviousFrameMs > 0.0){
		const float frameMs = (float)(now-gDebugPreviousFrameMs);
		gDebugSmoothedFrameMs = gDebugSmoothedFrameMs > 0.0f ?
			gDebugSmoothedFrameMs*0.9f+frameMs*0.1f : frameMs;
		gDebugFps = gDebugSmoothedFrameMs > 0.0f ?
			(int)(1000.0f/gDebugSmoothedFrameMs+0.5f) : 0;
	}
	gDebugPreviousFrameMs = now;
}



void EnsureXboxHeadFitLoaded(void) { LoadXboxHeadFit(); }

void VrGetXboxHeadOffset(float *forward,float *height,float *side)
{
	LoadXboxHeadFit();
	if(forward) *forward=gXboxHeadFit.value[QuestHeadCalibration::FORWARD]*0.01f;
	if(height) *height=gXboxHeadFit.value[QuestHeadCalibration::HEIGHT]*0.01f;
	if(side) *side=gXboxHeadFit.value[QuestHeadCalibration::SIDE]*0.01f;
}
float VrXboxBodyYawDegrees(){LoadXboxHeadFit();return float(gXboxHeadFit.value[QuestHeadCalibration::BODY_YAW]);}
bool VrXboxKnockdownLockEnabled(){LoadXboxHeadFit();return gXboxHeadFit.value[QuestHeadCalibration::LOCK]!=0;}
bool VrXboxKnockdownBoneViewEnabled(){LoadXboxHeadFit();return gXboxHeadFit.value[QuestHeadCalibration::BONE_VIEW]!=0;}
bool VrUsesFixedButtonCrouch(){return ModelSets::IsModernActive();}

} // namespace androidgame
