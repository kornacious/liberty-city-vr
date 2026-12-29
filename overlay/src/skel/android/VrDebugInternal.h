#pragma once
#ifndef LIBERTYVR_VR_DEBUG_INTERNAL_H
#define LIBERTYVR_VR_DEBUG_INTERNAL_H

// Minimal internal bridge shared across the vrdebug translation units.
// Each .cpp includes only the additional engine/Vulkan/XR headers it uses.
#include "common.h"

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include "android.h"
#include "platform_android.h"
#include "QuestHeadCalibration.h"
#include "QuestSettingsMenu.h"
#include "VrControllerProfiles.h"
#include "VrDebugCanvas.h"
#include "VrMenuEnums.h"

template<typename T>
static inline T clamp(T val, T low, T high) {
	return val < low ? low : (val > high ? high : val);
}

extern int GetVrCheatCount(void);
extern const char *GetVrCheatName(int index);
extern bool ActivateVrCheat(int index);
extern int GetVrSpawnVehicleCount(void);
extern int GetVrSpawnVehicleModel(int index);
extern const char *GetVrVehicleModelName(int model);
extern bool SpawnVrVehicle(int model, bool inside);
extern bool CycleVrCheatSelection(int index, int direction);
extern bool GetVrCheatToggleState(int index, bool *enabled);
extern int GetVrMissionCategoryCount(void);
extern const char *GetVrMissionCategoryName(int category);
extern int GetVrMissionCount(int category);
extern const char *GetVrMissionName(int category, int item);
extern bool ActivateVrMission(int category, int item);
extern int GetVrWeaponTypeForSlot(int slot);
extern const char *GetVrWeaponName(int weaponType);

inline std::string
VrProfilesIniPath(void)
{
	const char *root = platform::configurationRoot();
	return (root && root[0]) ?
		(std::string(root) + "/vr_input_profiles.ini") :
		std::string("./vr_input_profiles.ini");
}

inline std::string
VrLegacySettingsIniPath(void)
{
	const char *root = platform::configurationRoot();
	return (root && root[0]) ?
		(std::string(root) + "/vr_settings.ini") :
		std::string("./vr_settings.ini");
}

namespace androidgame {

// Shared VR debug/settings state defined in vrdebug.cpp
extern bool gDebugVisible;
extern int gDebugFps;
extern int gProfilerDisplayMode; // 0: off, 1: full, 2: minimal, 3: rendering details
extern double gDebugPreviousFrameMs;
extern float gDebugSmoothedFrameMs;
extern bool gTouchRecenterShortcutDown;
extern VrControllerProfiles::ProfileStore gVrProfileStore;
extern bool gVrControlsDeleteArmed;
extern int gVrDiagramLegendMode;
extern int gVrDiagramSelection;
extern bool gVrLeftTrackpadWasDown;
extern bool gVrRightTrackpadWasDown;
extern bool gVrMenuVisible;
extern bool gSettingsFromFrontend;
extern bool gSettingsReleaseGate;
extern bool gMultiplayerReleaseGate;
extern bool gVrMenuShortcutDown;
extern bool gVrCheatShortcutDown;
extern bool gVrReplayShortcutDown;
extern bool gVrMenuSelectDown;
extern bool gVrMenuBackDown;
extern int gVrMenuNavigateDirection;
extern double gVrMenuNavigateRepeatAt;
extern bool gVrMenuIncreaseDown;
extern bool gVrMenuDecreaseDown;
extern bool gVrCheatCycleDown;
extern double gVrMenuIncreaseRepeatAt;
extern double gVrMenuDecreaseRepeatAt;
extern double gVrMenuIncreaseHoldStart;
extern double gVrMenuDecreaseHoldStart;
extern bool gVrSettingsLoaded;
extern bool gViceCityColorEnabled;
extern int gSpatialAaMode;
extern int gGenerateMipmaps;
extern int gPs2AlphaTest;
extern int gWorldLodMode;
extern int gLodFadeTransitions;
extern int gFxaaIntegerStencil;
extern int gOpaqueWorldAlphaFastPath;
extern int gOpaqueOrderExperiment;
extern int gOpaqueMeshBatch;
extern int gStaticInstances;
extern int gStaticSubmissionCache;
extern int gStaticMeshCull;
extern int gStaticArrayBatch;
extern int gCrossArrayBatch;
extern int gWorldBackface;
extern int gWorldOcclusion;
extern int gMaskedAlphaPassSkip;
extern int gClassicFoliageCutout;
extern int gFoveationLevel;
extern int gSpaceWarp;
extern int gEyeTrackedFoveation;
extern int gCompositorSharpening;
extern int gCurvedTheater;
extern int gVisibilityMask;
extern int gDepthLayerSubmit;
extern int gLateLatch;
extern int gDynamicResolution;
extern int gPdaCompositorLayer;
extern int gGtao;
extern int gDynamicLights;
extern int gDynamicLightIntensity;
extern int gDynamicLightGlowIntensity;
extern int gDynamicLightMax;
extern int gSunShadows;
extern int gBuildingShadows;
extern int gWetRoadPuddles;
extern int gMaxAnisotropy;
extern int gHdrBloom;
extern int gRcasSharpening;
extern int gCarReflections;
extern int gNeoEffects;
extern int gNeoDroplets;
extern int gCarReflectionIntensity;
extern int gCarReflectionSsr;
extern int gCarReflectionSsrDistance;
extern int gModernWater;
extern int gWaterWaves;
extern int gWaterSpeed;
extern int gWaterDistortion;
extern int gWaterReflection;
extern int gWaterSheen;
extern int gWaterGlint;
extern int gWaterSparks;
extern int gCarReflectionScale;
extern int gRenderDiagnostics;
extern int gFoliageSoftness;
extern int gCutsceneCamera;
extern char gCutsceneCameraScene[32];
extern bool gCutsceneCycleDown;
extern bool gCutsceneStoreDown;
extern bool gCutsceneAnchorCalibrationChordDown;
extern bool gCutsceneAnchorSaveDown;
extern bool gCutsceneAnchorCancelDown;
extern bool gCutsceneAnchorConsumeUntilRelease;
extern double gCutsceneAnchorLastAdjustMs;
extern char gCutsceneAnchorNotice[64];
extern double gCutsceneAnchorNoticeUntilMs;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
extern bool gQuestQuickTestStart;
#endif
extern int gQuestRenderScalePercent;
extern int gQuestSgsrMode;
extern int gQuestMsaaSamples;
extern int gOcclusionCullingMode;
extern bool gGameplayHudEnabled;
extern bool gDistanceFog;
extern int gAmmoColour[3];
extern bool gWristPanelOn[WRIST_PANEL_COUNT];
extern bool gWristPanelUnderside[WRIST_PANEL_COUNT];
extern int gWristPanelHand[WRIST_PANEL_COUNT];
extern bool gWristPanelGaze;
extern int gWristPanelGazeRangeCm;
extern bool gWristPanelsInVehicle;
extern int gWristAlong[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
extern int gWristAcross[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
extern int gWristLift[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
extern int gWristPitch[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
extern int gWristYaw[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
extern int gWristRoll[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
extern int gWristSize[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
extern bool gWristContextOwned[WRIST_PANEL_COUNT][WRIST_CONTEXT_COUNT];
extern int gVrWristContextEdit;
extern bool gHudWeaponPanel;
extern bool gHudClock;
struct HudNotificationSetting {
	const char *label;
	const char *key;
	bool enabled;
};
extern HudNotificationSetting gHudNotifications[6];
extern int gHudWidthPercent;
extern int gHudScalePercent;
extern int gHudOffsetXCm;
extern int gHudOffsetYCm;
extern int gQuestMovementOrientation;
extern int gQuestHeadBobbing;
extern int gQuestRefreshRateHz;
extern int gQuestTurnMode;
extern int gQuestTurnSensitivityPercent;
extern int gQuestHeadSteeringSensitivityPercent;
extern int gQuestSnapTurnAngleDegrees;
extern int gVrComfortPreset;
extern int gComfortVignette;
extern int gComfortVignetteStrength;
extern int gSeatedMode;
extern int gSeatedHeightOffsetCm;
extern int gPhysicalCrouch;
extern int gTeleportLocomotion;
extern int gVrOnboardingDone;
extern bool gVrOnboardingStartRequested;
extern int gVirtualStock;
extern int gAimSmoothing;
extern int gStickDeadzonePercent;
extern int gStickResponseCurvePercent;
extern int gSouthpawMode;
extern int gHapticStrengthPercent;
extern int gDrivingGripToggle;
extern int gForegripToggle;
extern int gVehicleRemapping;
extern int gVrMenuPage;
extern int gVrMenuSelection;
extern int gVrPdaSelection;
extern bool gPdaPendingAction;
extern int gPdaPendingMode;
extern int gVrGraphicsSelection;
extern int gVrPerformanceSelection;
extern int gVrDiagnosticsSelection;
extern int gVrVisualizationSelection;
extern int gVrOptimizationSelection;
extern int gVrLightingSelection;
extern int gVrWaterSelection;
extern int gVrWeaponsSelection;
extern int gVrHudSelection;
extern int gVrHudNotificationSelection;
extern int gVrWristRadarSelection;
extern bool gVrWristCalibrationTurbo;
extern bool gVrWristCalibrationTurboDown;
extern int gVrWristPanelEdit;
extern int gVrTrafficSelection;
extern int gVrRagdollSelection;
extern int gVrDeformationSelection;
extern int gVrModelAssetsSelection;
extern int gVrTriPackSelection;
extern bool gVrTriPackSaveFailed;
extern bool gVrUpstateAvailable, gVrUpstateRequested, gVrUpstateSaveFailed;
extern int gVrCheatSelection;
extern int gVrSpawnVehiclePage;
extern int gVrPlayerModelPage;
extern bool gVrSpawnInsideVehicle;
extern int gVrCheatCategory;
extern int gVrCheatCategorySelection;
extern int gVrVehicleSelection;
extern int gVrVehicleSubpage;
extern int gVrRadioSelection;
extern int gVrVehicleCalibrationSelection;
extern int gVrVehicleCalibrationHand;
extern int gVrLocomotionSelection;
extern int gVrHeadCalibrationSelection;
extern QuestHeadCalibration::Settings gXboxHeadFit;
extern bool gXboxHeadFitLoaded;
extern char gXboxHeadFitNotice[96];
extern int gVrControlsSelection;
extern int gVrCalibrationSelection;
extern int gVrCalibrationHand;
extern int gVrCalibrationGroup;
extern bool gVrCalibrationTurbo;
extern bool gVrCalibrationTurboDown;
extern char gVrCalibrationNotice[96];
extern int gVrHolsterSelection;
extern bool gVrWelcomePending;
extern bool gVrWelcomeFirstRun;
extern bool gVrAboutDismissArmed;
extern bool gVrAboutReleaseGate;
extern bool gVrWelcomeBaselineValid;
extern CVector gVrWelcomeBaseline;
extern int gVrCheatStatusFrames;
extern char gVrCheatStatus[48];
extern int gVrMissionCategory;
extern int gVrMissionCategorySelection;
extern int gVrMissionSelection;
extern int gTrafficPedPercent;
extern int gTrafficCarPercent;
extern int gRagdolls;
extern int gQuestCpuPerformanceMode;
extern int gQuestCpuPerformanceSavedMode;
extern int gQuestGpuPerformanceMode;
extern int gVrSpeedometerReturnPage;


inline void
BuildVrControlsRows(std::vector<VrControlsRow> &rows)
{
	rows.clear();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &desc = VrControllerProfiles::GetControllerDescriptor(ctrl);
	rows.push_back({ VR_CTRL_ROW_CONTROLLER, -1 });
	rows.push_back({ VR_CTRL_ROW_PROFILE, -1 });
	rows.push_back({ VR_CTRL_ROW_DIAGRAM, -1 });
	rows.push_back({ VR_CTRL_ROW_NEW_PROFILE, -1 });
	rows.push_back({ VR_CTRL_ROW_DELETE_PROFILE, -1 });
	for(int src = 0; src < VrControllerProfiles::INPUT_SOURCE_COUNT; ++src){
		if(VrControllerProfiles::IsInputRemappable(ctrl, src))
			rows.push_back({ VR_CTRL_ROW_BINDING, src });
	}
	rows.push_back({ VR_CTRL_ROW_LOOK_BEHIND, -1 });
	rows.push_back({ VR_CTRL_ROW_CROUCH, -1 });
	if(desc.supportsGripForce){
		rows.push_back({ VR_CTRL_ROW_GRIP_FORCE_GATE, -1 });
		rows.push_back({ VR_CTRL_ROW_GRIP_THRESHOLD, -1 });
	}
	rows.push_back({ VR_CTRL_ROW_SOUTHPAW, -1 });
	rows.push_back({ VR_CTRL_ROW_STICK_DEADZONE, -1 });
	rows.push_back({ VR_CTRL_ROW_STICK_CURVE, -1 });
	rows.push_back({ VR_CTRL_ROW_HAPTIC_STRENGTH, -1 });
	rows.push_back({ VR_CTRL_ROW_DRIVING_GRIP_TOGGLE, -1 });
	rows.push_back({ VR_CTRL_ROW_FOREGRIP_TOGGLE, -1 });
	rows.push_back({ VR_CTRL_ROW_VEHICLE_REMAPPING, -1 });
	rows.push_back({ VR_CTRL_ROW_BACK, -1 });
}


struct VrMenuActionContext {
	bool selectPulse;
	bool increasePulse;
	bool decreasePulse;
	bool positivePulse;
	int repeatMagnitude;
	double now;
};

// Settings persistence (VrSettingsPersistence.cpp)
const char *WristContextKey(int panel, int context);
int ActiveWristContext(void);
int ResolvedWristContext(int panel);
void OwnWristContext(int panel, int context);
void ApplyTrafficSettings(void);
void LoadRagdollSettings(void);
void LoadVehicleDeformationSettings(void);
void LoadVrSettings(void);
void SaveViceCityColor(void);
void SaveFxaa(void);
void SaveGameplayHud(void);
void LoadCutsceneCameraForScene(const char *scene);
void SaveCutsceneCameraForScene(const char *scene);
void SaveWristPanels(void);
int CurrentHudPreset(void);
void ApplyHudPreset(int preset);
void SaveVrInteger(const char *key, int value);

// Menu core, visibility & navigation helpers (vrdebug.cpp)
void LoadXboxHeadFit(void);
void SaveXboxHeadFit(bool saveDefault = false);
void EnsureXboxHeadFitLoaded(void);
const char *VrPadTargetName(int target);
void FormatControllerSelectorLabel(char *out, size_t cap);
void CopyMenuText(char *destination, int capacity, const char *source);
double MonotonicMilliseconds(void);
void OpenRagdollMenu(void);
void AdjustRagdollMenuValue(int direction);
void OpenDeformationMenu(void);
void AdjustDeformationMenuValue(int direction);
int QuestWeaponSettingForWeaponItem(int item);
void OpenCheatMenu(void);
void ReturnFromCurrentMenuPage(void);
int SpawnVehiclePageCount(void);
int SpawnVehiclePageSize(void);
int PlayerModelPageCount(void);
int PlayerModelPageSize(void);
bool CycleQuestCheatMenuSelection(int direction);
void ActivateQuestCheatMenuSelection(void);
int *CurrentMenuSelection(void);
int CurrentMenuItemCount(void);
bool IsSimulationReplayAvailable(void);
bool IsFrontendMenuItemVisible(int page, int item);
bool IsMenuItemVisible(int page, int item);
void NormalizeMenuSelection(void);

// Domain menu action dispatchers (VrMenuActions*.cpp)
bool HandleVrMenuActionsGraphics(const VrMenuActionContext &ctx);
bool HandleVrMenuActionsHudVehicle(const VrMenuActionContext &ctx);
bool HandleVrMenuActionsControls(const VrMenuActionContext &ctx);

// Domain menu page renderers (VrMenuPages*.cpp)
void DrawQuestSettingsPage(void);
void DrawQuestGameSettingsPage(bool audio);
void DrawQuestSimulationPage(void);
void DrawQuestPerformancePage(void);
void DrawQuestOptimizationsPage(void);
void DrawQuestDiagnosticsPage(void);
void DrawQuestVisualizationPage(void);
void DrawQuestGraphicsPage(void);
void DrawQuestWeaponsPage(void);
void DrawQuestLightingPage(void);
void DrawQuestWaterPage(void);
void DrawQuestTrafficPage(void);
void DrawQuestRagdollPage(void);
void DrawQuestDeformationPage(void);
void DrawQuestModelAssetsPage(void);
void DrawQuestTriPackPage(void);

void DrawQuestHudPage(void);
void DrawQuestHudNotificationsPage(void);
void DrawQuestWristRadarPage(void);
void DrawQuestVehiclePage(void);
void DrawQuestMirrorsPage(void);
void DrawQuestSpeedometerPage(void);
void DrawQuestRadioPage(void);
void DrawQuestPdaPage(void);
void DrawQuestVehicleCalibrationPage(void);

const char *SpawnDenyReasonName(int reason);
void DrawCutsceneCameraAnchorCalibrationPage(void);
void DrawCutsceneCameraAnchorNotice(void);
void DrawSharedSettingsPage(void);

} // namespace androidgame

#endif // LIBERTYVR_VR_DEBUG_INTERNAL_H
