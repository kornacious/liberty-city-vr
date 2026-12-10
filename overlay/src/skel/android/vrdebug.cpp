// Port of the desktop VR debug overlay (src/vr/OpenXRVR.cpp): the software
// glyph font, DrawDebugText, the FPS line and the grips+A toggle chord are
// carried over verbatim. Only the delivery differs -- the pixels reach the
// compositor through the Android session's quad layer instead of a D3D12/GL
// swapchain upload.

#include "common.h"

#include <string.h>
#include <stdio.h>
#include <time.h>

#include "android.h"
#include "VrDebugCanvas.h"
#include "VrPersistentModes.h"
#include "platform_android.h"
#include "OculusVR.h"
#include "QuestRadio.h"
#include "QuestPda.h"
#include "QuestPdaLayout.h"
#include "QuestGameSettings.h"
#include "QuestHudNotifications.h"
#include "QuestNativeSettings.h"
#include "QuestSettingsMenu.h"
#include "QuestAudio.h"
#include "QuestHrtf.h"
#include "VrComfortPresets.h"
#include "VrComfortVignette.h"
#include "VrStickResponse.h"
#include "VrControllerProfiles.h"
#include "StandaloneDeviceProfile.h"
#include "VrControllerDiagram.h"
#include "QuestSpeedometer.h"
#include "QuestVehicleMirrors.h"
#include "QuestMusic.h"
#include "QuestProfiler.h"
#include "ReleaseUpdateCheck.h"
#include "SimulationReplay.h"
#include "PhysicsDirector.h"
#include "VehicleVisualDirector.h"
#include "VehicleDeformation.h"
#include "xr_vulkan_session.h"
#include "WeaponType.h"
#include "IniFile.h"
#include "Population.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "QuestNeoEffects.h"
#include "VehiclePlacement.h"
#include "CarCtrl.h"
#include "QuestTrafficVisibility.h"
#include "vulkan/rwvk.h"
#include "vulkan/DebugVisualization.h"
#include "Pools.h"
#include "Game.h"
#include "Frontend.h"
#include "DMAudio.h"
#include "Renderer.h"
#include "RwHelper.h"
#include "Shadows.h"
#include "PointLights.h"
#include "Timecycle.h"
#include "VrRagdoll.h"
#include "VrBodyIK.h"
#include "QuestHeadCalibration.h"
#include "VrCheatMenu.h"
#include "VrCheatWeapons.h"
#include "VrWeaponCalibrationMenu.h"
#include "VrCullViz.h"
#include "VrWorldLod.h"
#include "ParticleObject.h"
#include "CutsceneMgr.h"
#include "Camera.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "Timer.h"
#include "crossplatform.h"
#include "RuntimeLog.h"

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


static bool gDebugVisible;
static int gDebugFps;
// Keep legacy ShowProfiler=1 as the full diagnostic view.
static int gProfilerDisplayMode; // 0: off, 1: full, 2: minimal, 3: rendering details
static double gDebugPreviousFrameMs;
static float gDebugSmoothedFrameMs;
static bool gTouchRecenterShortcutDown;
// A pad looks behind on R3 and crouches on L3. Both are off in VR: the view
// is the player's own head, so looking behind turns the world around him, and
// a crouch fires from the same click that recenters. CONTROLS hands back
// either one for anyone who wants it.
static VrControllerProfiles::ProfileStore gVrProfileStore;
static bool gVrControlsDeleteArmed;
static int gVrDiagramLegendMode = VrControllerDiagram::LEGEND_ON_FOOT;
static int gVrDiagramSelection;
static bool gVrLeftTrackpadWasDown;
static bool gVrRightTrackpadWasDown;

static std::string
VrProfilesIniPath(void)
{
	const char *root = platform::configurationRoot();
	return (root && root[0]) ?
		(std::string(root) + "/vr_input_profiles.ini") :
		std::string("./vr_input_profiles.ini");
}

static std::string
VrLegacySettingsIniPath(void)
{
	const char *root = platform::configurationRoot();
	return (root && root[0]) ?
		(std::string(root) + "/vr_settings.ini") :
		std::string("./vr_settings.ini");
}

namespace androidgame { static void LoadVrSettings(void); }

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

// Rebuild the reference space around the pose being held now. Physical wheel
// grabs belong to the basis being dropped, so they are released with it.
extern void ResetQuestPhysicalCrouchBaseline(void);

void
androidgame::VrRecenterView(void)
{
	rw::vulkan::setFirstPersonAnchor(nil, 0.0f, 0, 0);
	OculusVR::ResetQuestDrivingInteraction();
	ResetQuestPhysicalCrouchBaseline();
}
static bool gVrMenuVisible;
static bool gSettingsFromFrontend;
static bool gSettingsReleaseGate;
static bool gVrMenuShortcutDown;
static bool gVrCheatShortcutDown;
static bool gVrReplayShortcutDown;
static bool gVrMenuSelectDown;
static bool gVrMenuBackDown;
static int gVrMenuNavigateDirection;
static double gVrMenuNavigateRepeatAt;
static bool gVrMenuIncreaseDown;
static bool gVrMenuDecreaseDown;
static bool gVrCheatCycleDown;
static double gVrMenuIncreaseRepeatAt;
static double gVrMenuDecreaseRepeatAt;
static double gVrMenuIncreaseHoldStart;
static double gVrMenuDecreaseHoldStart;
static bool gVrSettingsLoaded;
// Body IK persistence cannot depend on the process working directory:
// LoadVrSettings() may be queried before android.cpp chdir()s into gamedata.
static bool gViceCityColorEnabled = true;
// Stable single-frame FXAA. The stronger 3x3 experiment produced no visible
// headset improvement over this path, so do not expose duplicate choices.
static int gSpatialAaMode = 1;
// GTA III ships single-level world textures, so distant fences and
// signs are minified straight off the full-size image and crawl. The
// chain is built on a worker thread, so the only cost the player pays
// is about a third more texture memory.
static int gGenerateMipmaps = 1;
// The PS2 two-pass alpha rule the desktop backends have always run: the
// solid half of a blended mesh writes depth, the faint half only blends.
// Without it the invisible border around a railing cuts its own outline
// out of the wall behind it.
// Off by default all the same: every masked mesh goes twice, and a
// street of railings, fences and foliage is most of what a GTA III
// block is made of. The fringe it removes is faint and daylight-only;
// the draws are paid everywhere. On for anyone who would rather have
// it the other way round.
static int gPs2AlphaTest = 0;
static int gWorldLodMode = WorldLodPolicy::On;
static int gLodFadeTransitions = 0;
static int gFxaaIntegerStencil = 0;
static int gOpaqueWorldAlphaFastPath = 1;
static int gOpaqueOrderExperiment = 0;
static int gOpaqueMeshBatch = 1;
static int gStaticInstances = 1;
static int gStaticSubmissionCache = 1;
static int gStaticMeshCull = 1;
static int gStaticArrayBatch = 1;
static int gCrossArrayBatch = 1;
static int gWorldBackface = 1;
static int gWorldOcclusion = 1;
static int gMaskedAlphaPassSkip = 1;
static int gClassicFoliageCutout = 0;
static int gFoveationLevel =
#ifdef __ANDROID__
	xrvk::FOVEATION_LEVEL_MEDIUM;
#else
	xrvk::FOVEATION_LEVEL_OFF;
#endif
static int gSpaceWarp = 0;
static int gEyeTrackedFoveation = 1;
static int gCompositorSharpening = xrvk::COMPOSITOR_SHARPENING_NORMAL;
static int gCurvedTheater = 1;
static int gVisibilityMask = 1;
static int gDepthLayerSubmit = 0;
// The game's point lights -- headlights, explosions, street lamps --
// evaluated per pixel against the world instead of being folded into the
// per-entity directionals the fixed function used. 0 off, 1 on, 2 adds the
// air glow that makes a source visible in the air and not only as its pool.
// Off until the player turns it on: it is new, it costs GPU on a block
// with a lamp every few metres, and off it costs nothing at all -- the
// shaders skip the block when the frame carries no lights.
static int gDynamicLights = 0;
// Percent scales for the light sum and the glow: neon-dense blocks like
// Ocean Drive stack several lamps over one stretch of pavement and the sum
// can read as overexposure, so the player picks the level, not the code.
static int gDynamicLightIntensity = 100;
static int gDynamicLightGlowIntensity = 100;
// How many of the nearest lights the backend is handed. Fewer is the perf
// lever for lamp-dense streets; visually four is already hard to tell from
// eight, which is why four is the default.
static int gDynamicLightMax = 4;
// Optional directional sun shadow map, wet-road puddle reflections,
// HDR+bloom (restart-time target format), RCAS sharpening, and anisotropy.
static int gSunShadows = 0;
#ifdef __ANDROID__
static int gWetRoadPuddles = 0;
static int gMaxAnisotropy = 4;
#else
static int gWetRoadPuddles = 1;
static int gMaxAnisotropy = 16;
#endif
static int gHdrBloom = 0;
static int gRcasSharpening = 0;
// Reflections on vehicle env-map materials: the previous frame
// reprojected onto the bodywork, over the DFF's own streak art as a
// panorama where that lookup has no answer. The original drew these
// as a second textured pass the Vulkan backend never picked up.
static int gCarReflections = 0;
static int gNeoEffects = 1;
static int gNeoDroplets = 0;
// Player-tuned reflection strengths. Intensity scales the whole layer --
// at 100 some paints read glassy, lowering it is the cure. The SSR percent
// scales only the live previous-frame part, 0 leaves every car on the
// panorama; and the SSR distance draws the live part only within that many
// metres of the eye, 0 meaning no limit.
static int gCarReflectionIntensity = 100;
static int gCarReflectionSsr = 100;
static int gCarReflectionSsrDistance = 0;
// Modern water: world-anchored ripples, Fresnel, the same previous-frame
// city reflection the cars use, and the sun's path across the ripple field.
// Off by default: measured against the frame it costs about what the
// vehicle reflection does, and everything at that price ships off.
// One integer test per water pixel until someone turns it on.
static int gModernWater = 0;
// The WATER page sliders, percent of the shader's base recipe. WAVES is the
// ripple steepness, DISTORTION how far the ripples smear the mirrored
// picture, REFLECTION the mirror itself, SHEEN the flat-sky fallback where
// the mirror has no answer, GLINT and SPARKS the sun and dynamic-light
// speculars.
static int gWaterWaves = 100;
static int gWaterSpeed = 80;
static int gWaterDistortion = 55;
static int gWaterReflection = 80;
static int gWaterSheen = 100;
static int gWaterGlint = 100;
static int gWaterSparks = 100;
// How far the finished frame is reduced before the reflection samples
// it, with 1 reading the frame itself. It changes how soft the mirrored
// street looks and how much memory the copy takes; it does not change
// the frame time, which is what it was added to test. Read by the
// backend at startup, hence the restart.
static int gCarReflectionScale = 1;
// Renderer counters in logcat. A shipped build has no business
// writing to a player log every ten seconds, so this stays off
// unless it is asked for.
static int gRenderDiagnostics;
// How far down the mip chain masked geometry is sampled, in half
// levels. A leaf mask is finer than a pixel at any distance worth
// looking at, so it sparkles; nothing spatial can resolve it, and
// softening it is what a temporal filter buys on desktop.
static int gFoliageSoftness;
// A cutscene runs its own director camera. CINEMA puts that camera on
// the flat theater screen, which is where it has always gone; the other
// modes let the headset render it in stereo instead, so the scene has
// depth and the player can look around inside the shot.
// Full-body IK is enabled by default on foot.
// Vehicle IK is independent: OFF keeps floating vehicle hands; ON preserves
// the native seated body and solves only its arms to the vehicle hand poses.
// Which camera this cutscene is being watched from: 0 is the director's
// own, 1 and up are the staged actors in the order the scene put them
// there. Picking the right one automatically never worked -- what the
// shot is about changes from scene to scene -- so the player cycles it
// and keeps the one they liked, per scene, for next time.
static int gCutsceneCamera;
static char gCutsceneCameraScene[32];
static bool gCutsceneCycleDown;
static bool gCutsceneStoreDown;
static bool gCutsceneAnchorCalibrationChordDown;
static bool gCutsceneAnchorSaveDown;
static bool gCutsceneAnchorCancelDown;
static bool gCutsceneAnchorConsumeUntilRelease;
static double gCutsceneAnchorLastAdjustMs;
static char gCutsceneAnchorNotice[64];
static double gCutsceneAnchorNoticeUntilMs;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
static bool gQuestQuickTestStart;
#endif
static int gQuestRenderScalePercent = 100;
static int gQuestSgsrMode = rw::vulkan::SGSR_OFF;
static int gQuestMsaaSamples = 1;
static int gOcclusionCullingMode = VR_OCCLUSION_CULLING_AUTHORED;
static bool gGameplayHudEnabled = true;
// Wrist panels: pieces of the interface ride a controller like a watch
// instead of sitting on the head-locked plane. The map is one, the money /
// health / armour / wanted readout is the other.
enum {
	WRIST_PANEL_MAP = 0,
	WRIST_PANEL_STATUS,
	WRIST_PANEL_CLOCK,
	// The round count, worn on the hand that holds the weapon.
	WRIST_PANEL_AMMO,
	WRIST_PANEL_COUNT
};
// Where a panel actually sits. A controller grip pose says nothing about the
// wrist behind it, and the outside and the inside of a wrist are not the same
// place, so the two sides are calibrated separately. Only the left hand is
// ever adjusted: the right one is the mirror image of it and is derived.
// Distances are tenths of a centimetre, angles tenths of a degree.
enum {
	WRIST_SIDE_OUTER = 0,
	WRIST_SIDE_INNER,
	WRIST_SIDE_COUNT
};
// A panel worn for walking is in the wrong place for a wheel or a set of
// handlebars: the arms are held differently and the panel has to follow. Each
// context carries a full placement of its own. A vehicle one starts out
// inheriting whatever the default is and only becomes its own once the player
// edits it, so nobody has to calibrate three times to change one thing.
enum {
	WRIST_CONTEXT_DEFAULT = 0,
	WRIST_CONTEXT_CAR,
	WRIST_CONTEXT_BIKE,
	WRIST_CONTEXT_COUNT
};
enum { WRIST_SLOT_COUNT = WRIST_CONTEXT_COUNT*WRIST_SIDE_COUNT };
#define WRIST_SLOT(context, side) ((context)*WRIST_SIDE_COUNT+(side))
static const char *const kWristContextKey[WRIST_CONTEXT_COUNT] = {
	"", "Car", "Bike"
};
static const char *const kWristContextName[WRIST_CONTEXT_COUNT] = {
	"ON FOOT", "IN A CAR", "ON A BIKE"
};
// Defaults are a placement worn and tuned in the headset rather than zeroes,
// so the calibration page is there to suit a different arm, not to make the
// panels usable at all.
struct WristPlacement {
	int along, across, lift, pitch, yaw, roll, size;
};
// The ammo counter is the odd one out: the hand it is worn on is holding a
// weapon, and the visual hand matrix follows that grip, so the panel rides
// the gun without any special anchoring.
static const WristPlacement kWristDefault[WRIST_PANEL_COUNT][WRIST_SIDE_COUNT] = {
	{	// minimap, outer then inner
		{ -61, -28, -25,  95, -955,  1200,  55 },
		{ -55, -33, -52,  95, -955,  -539,  55 }
	},
	{	// status readout
		{ -62, -26, -16,  30, -867, -1521, 100 },
		{ -62, -32, -16,  30, -803,  -132, 100 }
	},
	{	// watch, worn on the outside of the wrist
		{ -63, -28, -62, -100, -968, -1632, 100 },
		{ -55, -33, -52,  95, -955,  -539, 100 }
	},
	{	// ammo, sitting behind the weapon along the barrel
		{ -30, -20, -30,   0, -900,     0,  70 },
		{ -30, -20, -30,   0, -900,     0,  70 }
	}
};
// Driving places the panels on the vehicle instead of the arms, so the two
// vehicle contexts ship their own dashboard layout rather than inheriting a
// placement authored for a wrist. Only along/across/lift and size are read
// there: a dashboard does not carry the wrist rotations.
static const WristPlacement kVehicleHudDefault[2][WRIST_PANEL_COUNT] = {
	{	// in a car, arranged around the wheel without covering its centre
		{ -74, -96,  23, 0, 0, 0,  55 },
		{ -74,  76,  33, 0, 0, 0, 100 },
		{ -74,  97,  -9, 0, 0, 0, 100 },
		{ -74, -96, -20, 0, 0, 0,  70 }
	},
	{	// on a bike, a vertical stack centred between the two grips
		{ -22, -118, 50, 0, 0, 0,  85 },
		{   0,   -1, 80, 0, 0, 0, 100 },
		{   0,    0,105, 0, 0, 0, 100 },
		{   0,    0, 55, 0, 0, 0,  70 }
	}
};
// Raised when the shipped vehicle layout changes, so a calibration authored
// against the old wrist-follows-hand anchor is replaced instead of leaving
// the panels behind or below the driver.
enum { VEHICLE_HUD_ANCHOR_VERSION = 1 };
// Distance fog, as the desktop game draws it. Off shows the bare far clip,
// which is what the port looked like before the backend was given the
// planes; it is here to compare the two.
static bool gDistanceFog = true;
// Ammo readout colour. Green by default: it has to be legible against a
// street at night and against a wall in daylight, and it must not be
// mistaken for the health or the wanted stars.
static int gAmmoColour[3] = { 90, 235, 120 };
static bool gWristPanelOn[WRIST_PANEL_COUNT] = { false, false, false, false };
// The watch is the odd one out: both wrists already have a panel underneath,
// so it is worn where a watch is worn, on the outside of the right one.
static bool gWristPanelUnderside[WRIST_PANEL_COUNT] = { true, true, false, false };
// The map on the left, the readout and the watch on the right.
static int gWristPanelHand[WRIST_PANEL_COUNT] = { 0, 1, 1, 1 };
// One switch for all four: they are one interface worn in pieces, and
// half of it fading is not a HUD. It comes with IMMERSIVE, which is the
// preset that puts the readouts on the arms in the first place -- an arm
// at rest carrying a lit map is the thing that preset is trying to avoid.
static bool gWristPanelGaze = true;
// The reach of that glance: nearer than this and a panel is worth
// showing, beyond it the arm is not being read.
static int gWristPanelGazeRangeCm = 60;
// Driving normally hands the interface back to the head-locked plane. Immersive
// driving keeps the arms on the wheel, so the panels can stay on them there.
static bool gWristPanelsInVehicle;
static int gWristAlong[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
static int gWristAcross[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
static int gWristLift[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
static int gWristPitch[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
static int gWristYaw[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
static int gWristRoll[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
static int gWristSize[WRIST_PANEL_COUNT][WRIST_SLOT_COUNT];
// False while a vehicle context is still inheriting the default one.
static bool gWristContextOwned[WRIST_PANEL_COUNT][WRIST_CONTEXT_COUNT];
// Which context the calibration page is editing.
static int gVrWristContextEdit;
// Settings key prefixes. The map keeps the names it shipped with so an
// existing calibration is read back unchanged.
static const char *
WristPanelName(int panel)
{
	switch(panel){
	case WRIST_PANEL_STATUS: return "STATUS READOUT";
	case WRIST_PANEL_CLOCK: return "CLOCK";
	case WRIST_PANEL_AMMO: return "AMMO COUNTER";
	}
	return "MINIMAP";
}
static const char *const kWristPanelKey[WRIST_PANEL_COUNT] = {
	"", "Status", "Clock", "Ammo"
};
// Weapon icon, ammo counter and clock. Part of the classic interface, which is
// what a new player gets: the immersive layout is what switches them off.
static bool gHudWeaponPanel = true;
static bool gHudClock = true;
static struct HudNotificationSetting {
	const char *label;
	const char *key;
	bool enabled;
} gHudNotifications[] = {
	{ "AREA NAME", "HudAreaName", true },
	{ "VEHICLE NAME", "HudVehicleName", true },
	{ "MISSION START TITLE", "HudMissionTitle", true },
	{ "MISSION PASSED", "HudMissionPassed", true },
	{ "GAMEPLAY TIPS", "HudTips", true },
	{ "RADIO STATION NAME", "HudRadioStation", true },
};
static constexpr int kHudNotificationCount = static_cast<int>(androidgame::HudNotification::Count);
static_assert(ARRAY_SIZE(gHudNotifications) == kHudNotificationCount,
	"Every HUD notification needs a setting");

static int gHudWidthPercent = 100;
static int gHudScalePercent = 130;
static int gHudOffsetXCm;
static int gHudOffsetYCm;
static int gQuestMovementOrientation = 1;
// 0.4.1 PC parity: walking head bob is off by default; the anchor holds a
// stable eye height while the legs animate.
static int gQuestHeadBobbing = 0;
// 72 is the safe default; the Quest 3 display also offers 80/90/120 and the
// game holds 90 with headroom after the traffic director work.
static int gQuestRefreshRateHz = 72;
static int gQuestTurnMode;
static int gQuestTurnSensitivityPercent = 100;
static int gQuestHeadSteeringSensitivityPercent = 50;
static int gQuestSnapTurnAngleDegrees = 30;
static int gVrComfortPreset = VrComfortPresets::COMFORT_PRESET_STANDARD;
static int gComfortVignette = 0;
static int gComfortVignetteStrength = VrComfortVignette::kDefaultStrengthPercent;
static int gSeatedMode = 0;
static int gSeatedHeightOffsetCm = 0;
static int gPhysicalCrouch = 1;
static int gVirtualStock = 0;
static int gAimSmoothing = 0;
static int gStickDeadzonePercent = VrStickResponse::kDefaultDeadzonePercent;
static int gStickResponseCurvePercent = VrStickResponse::kDefaultCurvePercent;
static int gSouthpawMode = 0;
static int gHapticStrengthPercent = 100;
static int gDrivingGripToggle = 0;
static int gForegripToggle = 0;
static int gVehicleRemapping = 0;
// Controls page rows are built dynamically for the active controller family.
enum eVrControlsRowKind {
	VR_CTRL_ROW_CONTROLLER = 0,
	VR_CTRL_ROW_PROFILE,
	VR_CTRL_ROW_DIAGRAM,
	VR_CTRL_ROW_NEW_PROFILE,
	VR_CTRL_ROW_DELETE_PROFILE,
	VR_CTRL_ROW_BINDING,
	VR_CTRL_ROW_LOOK_BEHIND,
	VR_CTRL_ROW_CROUCH,
	VR_CTRL_ROW_GRIP_FORCE_GATE,
	VR_CTRL_ROW_GRIP_THRESHOLD,
	VR_CTRL_ROW_SOUTHPAW,
	VR_CTRL_ROW_STICK_DEADZONE,
	VR_CTRL_ROW_STICK_CURVE,
	VR_CTRL_ROW_HAPTIC_STRENGTH,
	VR_CTRL_ROW_DRIVING_GRIP_TOGGLE,
	VR_CTRL_ROW_FOREGRIP_TOGGLE,
	VR_CTRL_ROW_VEHICLE_REMAPPING,
	VR_CTRL_ROW_BACK
};

struct VrControlsRow {
	int kind;
	int source;
};

static void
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
static int gVrMenuPage;
static int gVrMenuSelection;
static int gVrPdaSelection;
static bool gPdaPendingAction;
static int gPdaPendingMode;
static int gVrGraphicsSelection;
static int gVrVisualizationSelection;
static int gVrOptimizationSelection;
static int gVrLightingSelection;
static int gVrWaterSelection;
static int gVrWeaponsSelection;
static int gVrHudSelection;
static int gVrHudNotificationSelection;
static int gVrWristRadarSelection;
static bool gVrWristCalibrationTurbo;
static bool gVrWristCalibrationTurboDown;

static int
WrapWristAngle(int angle)
{
	// Stored in tenths of a degree; retain either endpoint until crossed.
	while(angle > 1800) angle -= 3600;
	while(angle < -1800) angle += 3600;
	return angle;
}

// Which panel the calibration page is editing: the row that opened it decides.
static int gVrWristPanelEdit;
static int gVrTrafficSelection;
static int gVrRagdollSelection;
static int gVrDeformationSelection;
static int gVrModelAssetsSelection;
static int gVrTriPackSelection;
static bool gVrTriPackSaveFailed;
static bool gVrUpstateAvailable, gVrUpstateRequested, gVrUpstateSaveFailed;
static int gVrCheatSelection;
static int gVrSpawnVehiclePage;
static bool gVrSpawnInsideVehicle;
static int gVrCheatCategory = -1;
static int gVrCheatCategorySelection;
static int gVrVehicleSelection;
static int gVrVehicleSubpage;
static int gVrRadioSelection;
static int gVrVehicleCalibrationSelection;
static int gVrVehicleCalibrationHand;
static int gVrLocomotionSelection;
static int gVrHeadCalibrationSelection;
static QuestHeadCalibration::Settings gXboxHeadFit;
static bool gXboxHeadFitLoaded;
static char gXboxHeadFitNotice[96];
static int gVrControlsSelection;
static int gVrCalibrationSelection;
static int gVrCalibrationHand = 1;
static int gVrCalibrationGroup = -1;
static bool gVrCalibrationTurbo;
static bool gVrCalibrationTurboDown;
static char gVrCalibrationNotice[96];
static int gVrHolsterSelection;
static bool gVrWelcomePending;
static bool gVrWelcomeFirstRun;
static bool gVrAboutDismissArmed;
static bool gVrAboutReleaseGate;
static bool gVrWelcomeBaselineValid;
static CVector gVrWelcomeBaseline;
static int gVrCheatStatusFrames;
static char gVrCheatStatus[48];
static int gVrMissionCategory = -1;
static int gVrMissionCategorySelection;
static int gVrMissionSelection;
static int gTrafficPedPercent = 100;
static int gTrafficCarPercent = 100;
// Verlet ragdolls for dying ambient peds; the canned death animations
// play when this is off.
static int gRagdolls;
static int gQuestCpuPerformanceMode;
static int gQuestCpuPerformanceSavedMode;
static int gQuestGpuPerformanceMode = 1; // SUSTAINED; enum is declared below.



static int gVrSpeedometerReturnPage = VR_MENU_PAGE_VEHICLE;

enum eVrLightingMenuItem {
	VR_LIGHTING_MODE = 0,
	VR_LIGHTING_INTENSITY,
	VR_LIGHTING_GLOW_INTENSITY,
	VR_LIGHTING_MAX_LIGHTS,
	VR_LIGHTING_CAR_REFLECTIONS,
	VR_LIGHTING_REFLECTION_INTENSITY,
	VR_LIGHTING_REFLECTION_SSR,
	VR_LIGHTING_SSR_DISTANCE,
	VR_LIGHTING_SSR_SCALE,
	VR_LIGHTING_MODERN_WATER,
	VR_LIGHTING_SUN_SHADOWS,
	VR_LIGHTING_WET_ROADS,
	VR_LIGHTING_HDR_BLOOM,
	VR_LIGHTING_RCAS_SHARPENING,
	VR_LIGHTING_MAX_ANISOTROPY,
	VR_LIGHTING_BACK,
	VR_LIGHTING_ITEM_COUNT
};

enum eVrWaterMenuItem {
	VR_WATER_ENABLED = 0,
	VR_WATER_WAVES,
	VR_WATER_SPEED,
	VR_WATER_DISTORTION,
	VR_WATER_REFLECTION,
	VR_WATER_SHEEN,
	VR_WATER_GLINT,
	VR_WATER_SPARKS,
	// The same reduced copy the cars sample; this row edits the same
	// setting as the EFFECTS page so neither hides the other.
	VR_WATER_SSR_SCALE,
	VR_WATER_BACK,
	VR_WATER_ITEM_COUNT
};

enum eVrTrafficMenuItem {
	VR_TRAFFIC_PEDESTRIANS = 0,
	VR_TRAFFIC_VEHICLES,
	VR_TRAFFIC_PHYSICS_DIRECTOR,
	VR_TRAFFIC_PHYSICS_PRESET,
	VR_TRAFFIC_VISUAL_BUDGET,
	VR_TRAFFIC_VEHICLE_DEFORMATION,
	VR_TRAFFIC_RAGDOLLS,
	VR_TRAFFIC_DEFAULTS,
	VR_TRAFFIC_BACK,
	VR_TRAFFIC_ITEM_COUNT
};

enum eVrRagdollMenuItem {
	VR_RAGDOLL_ENABLED = 0,
	VR_RAGDOLL_BRAKING,
	VR_RAGDOLL_WEIGHT,
	VR_RAGDOLL_GRIP,
	VR_RAGDOLL_SHOTS,
	VR_RAGDOLL_DEFAULTS,
	VR_RAGDOLL_BACK,
	VR_RAGDOLL_ITEM_COUNT
};

enum eVrDeformationMenuItem {
	VR_DEFORMATION_ENABLED = 0,
	VR_DEFORMATION_STRENGTH,
	VR_DEFORMATION_RADIUS,
	VR_DEFORMATION_MAX_DENT,
	VR_DEFORMATION_THRESHOLD,
	VR_DEFORMATION_DEFAULTS,
	VR_DEFORMATION_BACK,
	VR_DEFORMATION_ITEM_COUNT
};

enum eVrHudMenuItem {
	VR_HUD_PRESET = 0,
	VR_HUD_ENABLED,
	VR_HUD_HORIZONTAL_SCALE,
	VR_HUD_SCALE,
	VR_HUD_OFFSET_X,
	VR_HUD_OFFSET_Y,
	// The four panels are the same object with different contents, so they
	// share one set of controls and a row that says which one is being
	// worked on. Three copies of an identical interface filled the page.
	VR_HUD_PANEL,
	VR_HUD_PANEL_SHOW,
	VR_HUD_PANEL_HAND,
	VR_HUD_PANEL_SIDE,
	VR_HUD_PANEL_CALIBRATE,
	// The reveal belongs to the worn set rather than to the panel being
	// edited above, so it sits below the selector's own rows.
	VR_HUD_PANEL_GAZE,
	VR_HUD_PANEL_GAZE_RANGE,
	VR_HUD_WRIST_IN_VEHICLE,
	VR_HUD_WEAPON_PANEL,
	VR_HUD_CLOCK,
	VR_HUD_SPEEDOMETER,
	VR_HUD_NOTIFICATIONS,
	VR_HUD_BACK,
	VR_HUD_ITEM_COUNT
};

// Placement of the wrist minimap. Outside and inside of a wrist are separate
// sets: they are different places on the arm and do not share numbers.
enum eVrWristRadarMenuItem {
	VR_WRIST_CONTEXT = 0,
	VR_WRIST_SIDE,
	VR_WRIST_HAND,
	VR_WRIST_ALONG,
	VR_WRIST_ACROSS,
	VR_WRIST_LIFT,
	VR_WRIST_PITCH,
	VR_WRIST_YAW,
	VR_WRIST_ROLL,
	VR_WRIST_SIZE,
	// Only the ammo counter is text the port draws itself, so only it has a
	// colour to choose. The rows are hidden for the other three.
	VR_WRIST_COLOUR_RED,
	VR_WRIST_COLOUR_GREEN,
	VR_WRIST_COLOUR_BLUE,
	VR_WRIST_COPY,
	VR_WRIST_RESET,
	VR_WRIST_BACK,
	VR_WRIST_ITEM_COUNT
};

// Native Quest exposes only settings backed by its Vulkan/OpenXR runtime.
// Desktop-only D3D12 features are deliberately omitted so every visible row
// is actionable on the headset.


enum eVrOptimizationMenuItem {
	VR_OPT_FOVEATION=0,
	VR_OPT_EYE_TRACKED_FOVEATION,
	VR_OPT_SPACE_WARP,
	VR_OPT_COMPOSITOR_SHARPENING,
	VR_OPT_CURVED_THEATER,
	VR_OPT_VISIBILITY_MASK,
	VR_OPT_DEPTH_LAYER,
	VR_OPT_WORLD_LOD,
	VR_OPT_LOD_FADE,
	VR_OPT_FXAA_INTEGER,
	VR_OPT_OPAQUE_WORLD,
	VR_OPT_MASKED_ALPHA_SKIP,
	VR_OPT_CLASSIC_FOLIAGE_CUTOUT,
	VR_OPT_OPAQUE_MESH_BATCH,
	VR_OPT_STATIC_INSTANCES,
	VR_OPT_STATIC_SUBMISSION_CACHE,
	VR_OPT_STATIC_MESH_CULL,
	VR_OPT_STATIC_ARRAY_BATCH,
	VR_OPT_CROSS_ARRAY_BATCH,
	VR_OPT_WORLD_BACKFACE,
	VR_OPT_WORLD_OCCLUSION,
	VR_OPT_OPAQUE_ORDER,
	VR_OPT_SIMULATION,
	VR_OPT_BACK,
	VR_OPT_ITEM_COUNT
};

enum eVrVisualizationMenuItem {
    VR_VIZ_MESH, VR_VIZ_SHADING, VR_VIZ_BOUNDS, VR_VIZ_COLLISION, VR_VIZ_VELOCITY,
    VR_VIZ_RANGE, VR_VIZ_FIRST_LAYER, VR_VIZ_RESET=VR_VIZ_FIRST_LAYER+rw::vulkan::DebugVisualization::LayerCount,
    VR_VIZ_BACK, VR_VIZ_ITEM_COUNT
};

enum eVrGraphicsMenuItem {
	VR_GRAPHICS_RENDER_SCALE = 0,
	VR_GRAPHICS_MSAA,
	VR_GRAPHICS_FXAA,
	VR_GRAPHICS_MIPMAPS,
	VR_GRAPHICS_PS2_ALPHA,
	VR_GRAPHICS_OPTIMIZATIONS,
	VR_GRAPHICS_VISUALIZATION,
	VR_GRAPHICS_FOLIAGE,
	VR_GRAPHICS_DIAGNOSTICS,
	VR_GRAPHICS_COLOR,
	VR_GRAPHICS_PROFILER,
	VR_GRAPHICS_CPU_PERFORMANCE,
	VR_GRAPHICS_GPU_PERFORMANCE,
	VR_GRAPHICS_SHADOWS,
	VR_GRAPHICS_DYNAMIC_LIGHTS,
	VR_GRAPHICS_OCCLUSION,
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	VR_GRAPHICS_CULL_VIZ,
#endif
	VR_GRAPHICS_ACTIVE_PROFILING,
	VR_GRAPHICS_FOG,
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	VR_GRAPHICS_QUICK_START,
#endif
	VR_GRAPHICS_DRAW_DISTANCE,
	VR_GRAPHICS_BACK,
	VR_GRAPHICS_ITEM_COUNT
};

enum eVrWeaponsMenuItem {
	VR_WEAPONS_HANDS = 0,
	VR_WEAPONS_LASER,
	VR_WEAPONS_HOLSTER_HIGHLIGHTS,
	VR_WEAPONS_MANUAL_RELOAD,
	VR_WEAPONS_PISTOL_FIRE,
	VR_WEAPONS_SCOPE_AIM,
	VR_WEAPONS_GRIP_LOCK,
	VR_WEAPONS_DUAL_WIELD,
	VR_WEAPONS_VIRTUAL_STOCK,
	VR_WEAPONS_AIM_SMOOTHING,
	VR_WEAPONS_CALIBRATION,
	VR_WEAPONS_BACK,
	VR_WEAPONS_ITEM_COUNT
};

enum eVrModelAssetsMenuItem {
	VR_MODEL_ASSETS_PRESET = 0,
#ifdef __ANDROID__
	VR_MODEL_ASSETS_TEXTURES,
#endif
	VR_MODEL_ASSETS_NEO,
	VR_MODEL_ASSETS_DROPLETS,
	VR_MODEL_ASSETS_SKIN,
	VR_MODEL_ASSETS_UPSTATE,
#if defined(_WIN32) && (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
	VR_MODEL_ASSETS_TRI_PACK,
#endif
	VR_MODEL_ASSETS_BACK,
	VR_MODEL_ASSETS_ITEM_COUNT
};

enum eQuestCpuPerformanceMode {
	QUEST_CPU_PERFORMANCE_AUTO = 0,
	QUEST_CPU_PERFORMANCE_SUSTAINED,
	QUEST_CPU_PERFORMANCE_BOOST,
	QUEST_CPU_PERFORMANCE_COUNT
};

enum eVrVehicleMenuItem {
	// The page works on one kind of vehicle at a time. Everything under the
	// selector belongs to the kind it names; nothing else is drawn.
	VR_VEHICLE_KIND = 0,
	VR_VEHICLE_DRIVING_TYPE,
	VR_VEHICLE_SITTING_BODY_IK,
	VR_VEHICLE_THIRD_PERSON,
	VR_VEHICLE_FORWARD_FIRE,
	VR_VEHICLE_DEFAULT_SEAT_HEIGHT,
	VR_VEHICLE_DEFAULT_SEAT_FORWARD,
	VR_VEHICLE_GLOBAL_SEAT_HEIGHT,
	VR_VEHICLE_GLOBAL_SEAT_FORWARD,
	VR_VEHICLE_MODEL_SEAT_HEIGHT,
	VR_VEHICLE_MODEL_SEAT_FORWARD,
	VR_VEHICLE_WINDOWS_VISIBLE,
	VR_VEHICLE_DAMAGED_HOOD,
	VR_VEHICLE_MOTION_HAND,
	VR_VEHICLE_WHEEL_VISIBLE,
	VR_VEHICLE_MODEL_WHEEL_VISIBLE,
	VR_VEHICLE_WHEEL_HAND_PULL_BACK,
	VR_VEHICLE_HANDLE_HIGHLIGHTS,
	VR_VEHICLE_BIKE_LOCK_HORIZON,
	VR_VEHICLE_BIKE_THROTTLE,
	VR_VEHICLE_BIKE_VISUAL_LEAN,
	VR_VEHICLE_BIKE_VIEW_TILT,
	VR_VEHICLE_BIKE_THROW_RIDER,
	VR_VEHICLE_SPEEDOMETER,
	VR_VEHICLE_MIRRORS,
	VR_VEHICLE_CALIBRATION,
	VR_VEHICLE_PAGE,
	VR_VEHICLE_BACK,
	VR_VEHICLE_ITEM_COUNT
};

enum eVrLocomotionMenuItem {
	VR_LOCOMOTION_COMFORT_PRESET = 0,
	VR_LOCOMOTION_COMFORT_VIGNETTE,
	VR_LOCOMOTION_VIGNETTE_STRENGTH,
	VR_LOCOMOTION_SEATED_MODE,
	VR_LOCOMOTION_SEATED_HEIGHT,
	VR_LOCOMOTION_PHYSICAL_CROUCH,
	VR_LOCOMOTION_MOVEMENT_ORIENTATION,
	VR_LOCOMOTION_TURN_MODE,
	VR_LOCOMOTION_TURN_SENSITIVITY,
	VR_LOCOMOTION_SNAP_ANGLE,
	VR_LOCOMOTION_HEAD_BOBBING,
	VR_LOCOMOTION_KNOCKDOWN_TILT,
	VR_LOCOMOTION_FALL_VIEW,
	VR_LOCOMOTION_CUTSCENES,
	VR_LOCOMOTION_BODY_IK,
	VR_LOCOMOTION_HEAD_CALIBRATION,
	VR_LOCOMOTION_REFRESH_RATE,
	VR_LOCOMOTION_RECENTER,
	VR_LOCOMOTION_BORDERS,
	VR_LOCOMOTION_BACK,
	VR_LOCOMOTION_ITEM_COUNT
};

// Controls page row kinds and layouts are handled by BuildVrControlsRows.

enum eQuestMovementOrientation {
	QUEST_MOVEMENT_ORIENTATION_BODY = 0,
	QUEST_MOVEMENT_ORIENTATION_HEAD,
	QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL,
	QUEST_MOVEMENT_ORIENTATION_COUNT
};

enum eQuestTurnMode {
	QUEST_TURN_SMOOTH = 0,
	QUEST_TURN_SNAP,
	QUEST_TURN_MODE_COUNT
};

static const char *
QuestCpuPerformanceModeName(int mode)
{
	static const char *const names[QUEST_CPU_PERFORMANCE_COUNT] = {
		"AUTO", "SUSTAINED", "BOOST (TEST)"
	};
	return mode >= 0 && mode < QUEST_CPU_PERFORMANCE_COUNT ?
		names[mode] : "UNKNOWN";
}


namespace androidgame {

static void SaveVrInteger(const char *key, int value);
static void SaveWristPanels(void);

// Marks a vehicle context as carrying its own values rather than the on-foot
// ones. Kept out of the placement keys so an older settings file still reads
// back as plain inheritance.
static const char *
WristContextKey(int panel, int context)
{
	static char key[64];
	snprintf(key, sizeof(key), "Wrist%s%sCustom",
		kWristPanelKey[panel], kWristContextKey[context]);
	return key;
}

// Where the player is right now, which decides the placement in use.
static int
ActiveWristContext(void)
{
	CVehicle *vehicle = FindPlayerVehicle();
	if(vehicle == nil || OculusVR::IsQuestTrainInterior())
		return WRIST_CONTEXT_DEFAULT;
	return vehicle->IsBike() ? WRIST_CONTEXT_BIKE : WRIST_CONTEXT_CAR;
}

// ...and the one whose values apply. Every context carries a usable
// placement of its own, so the active one is always the one that counts.
static int
ResolvedWristContext(int panel)
{
	(void)panel;
	return ActiveWristContext();
}

// The vehicle slots already hold the shipped dashboard layout, so claiming one
// only records that the player has started editing it.
static void
OwnWristContext(int panel, int context)
{
	if(context == WRIST_CONTEXT_DEFAULT)
		return;
	gWristContextOwned[panel][context] = true;
}

static void
ApplyTrafficSettings(void)
{
	CIniFile::PedNumberMultiplier =
		QuestTrafficVisibility::PedMultiplierFromPercent(gTrafficPedPercent);
	CIniFile::CarNumberMultiplier =
		QuestTrafficVisibility::CarMultiplierFromPercent(gTrafficCarPercent);
	CPopulation::MaxNumberOfPedsInUse =
		QuestTrafficVisibility::MaxPedsFromPercent(gTrafficPedPercent);
	CCarCtrl::MaxNumberOfCarsInUse =
		QuestTrafficVisibility::MaxCarsFromPercent(gTrafficCarPercent);
}

static void
LoadRagdollSettings(void)
{
	gRagdolls = GetPrivateProfileIntA("VR", "Ragdolls", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	VrRagdoll::SetEnabled(gRagdolls);
	VrRagdoll::SetBrakePercent(GetPrivateProfileIntA("VR",
		"RagdollBrakePercent", 200, ".\\vr_settings.ini"));
	VrRagdoll::SetGripPercent(GetPrivateProfileIntA("VR",
		"RagdollGripPercent", 150, ".\\vr_settings.ini"));
	VrRagdoll::SetShotPercent(GetPrivateProfileIntA("VR",
		"RagdollShotPercent", 100, ".\\vr_settings.ini"));
	VrRagdoll::SetWeightPercent(GetPrivateProfileIntA("VR",
		"RagdollWeightPercent", 200, ".\\vr_settings.ini"));
}

static void
LoadVehicleDeformationSettings(void)
{
	VehicleDeformation::SetStrengthPercent(GetPrivateProfileIntA("VR",
		"VehicleDeformationStrengthPercent", 100, ".\\vr_settings.ini"));
	VehicleDeformation::SetRadiusPercent(GetPrivateProfileIntA("VR",
		"VehicleDeformationRadiusPercent", 100, ".\\vr_settings.ini"));
	VehicleDeformation::SetMaxDentCentimeters(GetPrivateProfileIntA("VR",
		"VehicleDeformationMaxDentCm", 32, ".\\vr_settings.ini"));
	VehicleDeformation::SetThresholdPercent(GetPrivateProfileIntA("VR",
		"VehicleDeformationThresholdPercent", 100, ".\\vr_settings.ini"));
	VehicleDeformation::SetVehicleDeformationEnabled(GetPrivateProfileIntA("VR",
		"VehicleDeformation", 0, ".\\vr_settings.ini") != 0);
}

static void
LoadVrSettings(void)
{
	if(gVrSettingsLoaded){
		// Unlike the legacy INI read, this absolute-path read remains retryable
		// if the game-data root was not ready during the first settings query.
		LoadPersistentCutsceneModeSettings();
		return;
	}
	gViceCityColorEnabled =
		GetPrivateProfileIntA("VR", "ColorFilter",
			GetPrivateProfileIntA("VR", "ViceCityColor", 1,
				".\\vr_settings.ini"),
			".\\vr_settings.ini") != 0;
	const bool xr2Gen1Default =
		StandaloneDeviceProfile::IsCurrentAndroidPico4OrQuest2();
	gGenerateMipmaps = GetPrivateProfileIntA("VR", "GenerateMipmaps",
		xr2Gen1Default ? 0 : 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gPs2AlphaTest = GetPrivateProfileIntA("VR", "Ps2AlphaTest", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gLodFadeTransitions = GetPrivateProfileIntA("VR", "LodFadeTransitions", 0, ".\\vr_settings.ini") != 0;
	gFxaaIntegerStencil = GetPrivateProfileIntA("VR", "FxaaIntegerStencil",
		xr2Gen1Default ? 1 : 0, ".\\vr_settings.ini") != 0;
	gWorldLodMode = WorldLodPolicy::ClampMode(GetPrivateProfileIntA("VR", "WorldLodMode",
		xr2Gen1Default ? WorldLodPolicy::Aggressive : WorldLodPolicy::On,
		".\\vr_settings.ini"));
	gOpaqueOrderExperiment = GetPrivateProfileIntA("VR", "OpaqueOrderExperiment",
		xr2Gen1Default ? 1 : 0, ".\\vr_settings.ini") != 0;
	gWorldOcclusion = GetPrivateProfileIntA("VR", "WorldOcclusion", 1, ".\\vr_settings.ini") != 0;
	gWorldBackface = GetPrivateProfileIntA("VR", "WorldBackface", 1, ".\\vr_settings.ini") != 0;
	gStaticInstances = GetPrivateProfileIntA("VR", "StaticInstances", 1, ".\\vr_settings.ini") != 0;
	gStaticSubmissionCache = GetPrivateProfileIntA("VR", "StaticSubmissionCache", 1, ".\\vr_settings.ini") != 0;
	gStaticMeshCull = GetPrivateProfileIntA("VR", "StaticMeshCull", 1, ".\\vr_settings.ini") != 0;
	gStaticArrayBatch = GetPrivateProfileIntA("VR", "StaticArrayBatch", 1, ".\\vr_settings.ini") != 0;
	gCrossArrayBatch = GetPrivateProfileIntA("VR", "CrossArrayBatch", 1, ".\\vr_settings.ini") != 0;
	gOpaqueMeshBatch = GetPrivateProfileIntA("VR", "OpaqueMeshBatch", 1, ".\\vr_settings.ini") != 0;
	gMaskedAlphaPassSkip = GetPrivateProfileIntA("VR", "MaskedAlphaPassSkip", 1, ".\\vr_settings.ini") != 0;
	gClassicFoliageCutout = GetPrivateProfileIntA("VR", "ClassicFoliageCutout",
		xr2Gen1Default ? 1 : 0, ".\\vr_settings.ini") != 0;
	gFoveationLevel = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"FoveationLevel",
#ifdef __ANDROID__
		xrvk::FOVEATION_LEVEL_MEDIUM,
#else
		xrvk::FOVEATION_LEVEL_OFF,
#endif
		".\\vr_settings.ini"), 0, xrvk::FOVEATION_LEVEL_COUNT - 1);
	xrvk::setFoveationLevel(gFoveationLevel);
	gSpaceWarp = GetPrivateProfileIntA("VR", "SpaceWarp", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setSpaceWarpEnabled(gSpaceWarp != 0);
	gEyeTrackedFoveation = GetPrivateProfileIntA("VR", "EyeTrackedFoveation", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setEyeTrackedFoveationEnabled(gEyeTrackedFoveation != 0);
	gCompositorSharpening = clamp((int)(int32)GetPrivateProfileIntA("VR", "CompositorSharpening",
		xrvk::COMPOSITOR_SHARPENING_NORMAL, ".\\vr_settings.ini"), 0, xrvk::COMPOSITOR_SHARPENING_COUNT - 1);
	xrvk::setCompositorSharpeningMode(gCompositorSharpening);
	gCurvedTheater = GetPrivateProfileIntA("VR", "CurvedTheater", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setCurvedTheaterEnabled(gCurvedTheater != 0);
	gVisibilityMask = GetPrivateProfileIntA("VR", "VisibilityMask", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setVisibilityMaskEnabled(gVisibilityMask != 0);
	gDepthLayerSubmit = GetPrivateProfileIntA("VR", "DepthLayerSubmit", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	xrvk::setDepthLayerEnabled(gDepthLayerSubmit != 0);
	gOpaqueWorldAlphaFastPath = GetPrivateProfileIntA("VR",
		"OpaqueWorldAlphaFastPath", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gDynamicLights = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLights", 0, ".\\vr_settings.ini"), 0, 2);
	gDynamicLightIntensity = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLightIntensity", 100, ".\\vr_settings.ini"), 25, 200);
	gDynamicLightGlowIntensity = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLightGlowIntensity", 100, ".\\vr_settings.ini"), 25, 200);
	gDynamicLightMax = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"DynamicLightMax", 4, ".\\vr_settings.ini"), 2,
		(int)rw::vulkan::MAX_POINT_LIGHTS) & ~1;
	gSunShadows = GetPrivateProfileIntA("VR", "SunShadows", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
#ifdef __ANDROID__
	gWetRoadPuddles = GetPrivateProfileIntA("VR", "WetRoadPuddles", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gMaxAnisotropy = GetPrivateProfileIntA("VR", "MaxAnisotropy", 4,
		".\\vr_settings.ini");
#else
	gWetRoadPuddles = GetPrivateProfileIntA("VR", "WetRoadPuddles", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gMaxAnisotropy = GetPrivateProfileIntA("VR", "MaxAnisotropy", 16,
		".\\vr_settings.ini");
#endif
	if(gMaxAnisotropy != 1 && gMaxAnisotropy != 4 &&
	   gMaxAnisotropy != 8 && gMaxAnisotropy != 16)
		gMaxAnisotropy = gMaxAnisotropy >= 12 ? 16 :
			gMaxAnisotropy >= 6 ? 8 :
			gMaxAnisotropy >= 2 ? 4 : 1;
	gHdrBloom = GetPrivateProfileIntA("VR", "HdrBloom", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gRcasSharpening = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"RcasSharpening", 0, ".\\vr_settings.ini"), 0, 100);
	gNeoEffects=GetPrivateProfileIntA("VR","XboxNeoEffects",1,".\\vr_settings.ini")!=0;
	gNeoDroplets=GetPrivateProfileIntA("VR","XboxNeoDroplets",0,".\\vr_settings.ini")!=0;
	gCarReflections = GetPrivateProfileIntA("VR", "CarReflections", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gCarReflectionIntensity = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CarReflectionIntensity", 100, ".\\vr_settings.ini"), 10, 200);
	gCarReflectionSsr = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CarReflectionSsr", 100, ".\\vr_settings.ini"), 0, 150);
	gCarReflectionScale = GetPrivateProfileIntA("VR",
		"CarReflectionScale", 1, ".\\vr_settings.ini");
	if(gCarReflectionScale != 1 && gCarReflectionScale != 2 &&
	   gCarReflectionScale != 4 && gCarReflectionScale != 8)
		gCarReflectionScale = 4;
	gCarReflectionSsrDistance = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CarReflectionSsrDistance", 0, ".\\vr_settings.ini"), 0, 150);
	if(gCarReflectionSsrDistance != 0 && gCarReflectionSsrDistance < 5)
		gCarReflectionSsrDistance = 5;
	gModernWater = GetPrivateProfileIntA("VR", "ModernWater", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gWaterWaves = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterWaves", 100, ".\\vr_settings.ini"), 0, 200);
	gWaterSpeed = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterSpeed", 80, ".\\vr_settings.ini"), 0, 200);
	gWaterDistortion = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterDistortion", 55, ".\\vr_settings.ini"), 0, 200);
	gWaterReflection = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterReflection", 80, ".\\vr_settings.ini"), 0, 200);
	gWaterSheen = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterSheen", 100, ".\\vr_settings.ini"), 0, 200);
	gWaterGlint = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterGlint", 100, ".\\vr_settings.ini"), 0, 200);
	gWaterSparks = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WaterSparks", 100, ".\\vr_settings.ini"), 0, 200);
	gRenderDiagnostics = GetPrivateProfileIntA("VR",
		"RenderDiagnostics", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gFoliageSoftness = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"FoliageSoftness", 0, ".\\vr_settings.ini"), 0, 3);
	gCutsceneMode = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"CutsceneMode", 1, ".\\vr_settings.ini"), 0, 1);
	// These Android-specific settings live in gameDataRoot-backed files,
	// rather than relying on a possibly relative process working directory.
	LoadPersistentCutsceneModeSettings();
	LoadPersistentBodyIKSettings();
	// Remembered across launches so a build handed over for testing can
	// come up already showing it. Off for everyone else.
	gProfilerDisplayMode = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"ShowProfiler", 0, ".\\vr_settings.ini"), 0, 3);
	QuestProfilerSetDisplayMode(gProfilerDisplayMode);
	QuestProfilerSetEnabled(GetPrivateProfileIntA("VR", "ActivePerformanceProfiling", 0, ".\\vr_settings.ini") != 0);
	gSpatialAaMode = GetPrivateProfileIntA("VR", "AntiAliasing",
		xr2Gen1Default ? 0 : 1, ".\\vr_settings.ini") != 0;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	gQuestQuickTestStart =
		GetPrivateProfileIntA("VR", "QuickTestStart", 0,
			".\\vr_settings.ini") != 0;
#endif
	{
		const auto &scales = xrvk::kRenderScalePresets;
		const int savedScale = GetPrivateProfileIntA("VR", "RenderScalePercent",
			100, ".\\vr_settings.ini");
		int best = 0;
		for(int i = 1; i < (int)ARRAY_SIZE(scales); i++)
			if(Abs(scales[i]-savedScale) < Abs(scales[best]-savedScale))
				best = i;
	gQuestRenderScalePercent = scales[best];
	}
	// Temporal AA is intentionally unavailable until its stereo instability is
	// solved. Preserve an exact native fallback instead of letting an old INI
	// silently reactivate an eye-straining mode.
	gQuestSgsrMode = rw::vulkan::SGSR_OFF;
	SaveVrInteger("Sgsr2Mode", gQuestSgsrMode);
	gQuestMsaaSamples = GetPrivateProfileIntA("VR", "MsaaSamples", 1,
		".\\vr_settings.ini");
	// Off, 2x or 4x and nothing else: the swapchain is built from
	// this and an ini carrying anything else has to land somewhere.
	gQuestMsaaSamples = gQuestMsaaSamples >= 4 ? 4 :
		gQuestMsaaSamples >= 2 ? 2 : 1;
	{
		// Migrate the old boolean without rewriting it. OFF remains the exact
		// original full-360 render path; AUTHORED is the recommended default.
		const int legacyOcclusion = GetPrivateProfileIntA("VR",
			"OcclusionCulling", 1, ".\\vr_settings.ini") != 0 ?
			VR_OCCLUSION_CULLING_AUTHORED : VR_OCCLUSION_CULLING_OFF;
		// V2 adds a correctness-first STEREO SAFE mode before the two authored
		// experimental modes. Do not reinterpret the old value 2 (AGGRESSIVE) as
		// a new experimental mode after an update; migrate everyone to SAFE/OFF.
		const int defaultOcclusion =
			xr2Gen1Default && legacyOcclusion != VR_OCCLUSION_CULLING_OFF ?
			(int)VR_OCCLUSION_CULLING_AGGRESSIVE : legacyOcclusion;
		gOcclusionCullingMode = Min(Max(GetPrivateProfileIntA("VR",
			"OcclusionCullingModeV2", defaultOcclusion, ".\\vr_settings.ini"),
			(int)VR_OCCLUSION_CULLING_OFF),
			(int)VR_OCCLUSION_CULLING_MODE_COUNT-1);
		CRenderer::SetVrOcclusionCullingMode(gOcclusionCullingMode);
	}
	CShadows::SetRenderEnabled(GetPrivateProfileIntA("VR", "ShadowsEnabled",
		1, ".\\vr_settings.ini") != 0);
	gWristPanelOn[WRIST_PANEL_MAP] = GetPrivateProfileIntA("VR",
		"WristRadar", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_MAP] = GetPrivateProfileIntA("VR",
		"WristRadarUnderside", 1, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_MAP] = GetPrivateProfileIntA("VR",
		"WristRadarHand", 0, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelOn[WRIST_PANEL_STATUS] = GetPrivateProfileIntA("VR",
		"WristStatus", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_STATUS] = GetPrivateProfileIntA("VR",
		"WristStatusUnderside", 1, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_STATUS] = GetPrivateProfileIntA("VR",
		"WristStatusHand", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelOn[WRIST_PANEL_AMMO] = GetPrivateProfileIntA("VR",
		"WristAmmo", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_AMMO] = GetPrivateProfileIntA("VR",
		"WristAmmoUnderside", 0, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_AMMO] = GetPrivateProfileIntA("VR",
		"WristAmmoHand", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelOn[WRIST_PANEL_CLOCK] = GetPrivateProfileIntA("VR",
		"WristClock", 1, ".\\vr_settings.ini") != 0;
	gWristPanelUnderside[WRIST_PANEL_CLOCK] = GetPrivateProfileIntA("VR",
		"WristClockUnderside", 0, ".\\vr_settings.ini") != 0;
	gWristPanelHand[WRIST_PANEL_CLOCK] = GetPrivateProfileIntA("VR",
		"WristClockHand", 1, ".\\vr_settings.ini") != 0 ? 1 : 0;
	gWristPanelGaze = GetPrivateProfileIntA("VR",
		"WristPanelGazeReveal", 1, ".\\vr_settings.ini") != 0;
	gWristPanelGazeRangeCm = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"WristPanelGazeRangeCm", 60, ".\\vr_settings.ini"), 20, 200);
	gWristPanelsInVehicle = GetPrivateProfileIntA("VR",
		"WristPanelsInVehicle", 1, ".\\vr_settings.ini") != 0;
	static const char *const fieldNames[7] = {
		"Along", "Across", "Lift", "Pitch", "Yaw", "Roll", "Size"
	};
	static const int fieldLimit[7][2] = {
		{ -300, 300 }, { -300, 300 }, { -300, 300 },
		{ -1800, 1800 }, { -1800, 1800 }, { -1800, 1800 }, { 40, 250 }
	};
	for(int panel = 0; panel < WRIST_PANEL_COUNT; panel++)
		for(int context = 0; context < WRIST_CONTEXT_COUNT; context++){
			gWristContextOwned[panel][context] =
				context == WRIST_CONTEXT_DEFAULT ||
				GetPrivateProfileIntA("VR",
					WristContextKey(panel, context),
					0, ".\\vr_settings.ini") != 0;
			for(int side = 0; side < WRIST_SIDE_COUNT; side++){
				const WristPlacement &shipped = kWristDefault[panel][side];
				const int slot = WRIST_SLOT(context, side);
				// A vehicle context that has never been edited reads back the
				// on-foot values, so switching to it shows what is on screen.
				const WristPlacement &dashboard =
					kVehicleHudDefault[context == WRIST_CONTEXT_BIKE ?
						1 : 0][panel];
				int *field[7] = {
					&gWristAlong[panel][slot], &gWristAcross[panel][slot],
					&gWristLift[panel][slot], &gWristPitch[panel][slot],
					&gWristYaw[panel][slot], &gWristRoll[panel][slot],
					&gWristSize[panel][slot]
				};
				const int shippedValue[7] = {
					shipped.along, shipped.across, shipped.lift,
					shipped.pitch, shipped.yaw, shipped.roll, shipped.size
				};
				const int dashboardValue[7] = {
					dashboard.along, dashboard.across, dashboard.lift,
					dashboard.pitch, dashboard.yaw, dashboard.roll,
					dashboard.size
				};
				for(int item = 0; item < 7; item++){
					char key[64];
					snprintf(key, sizeof(key), "Wrist%s%s%s%s",
						kWristPanelKey[panel],
						kWristContextKey[context],
						side == WRIST_SIDE_INNER ? "Inner" : "Outer",
						fieldNames[item]);
					const int fallback =
						context == WRIST_CONTEXT_DEFAULT ?
							shippedValue[item] : dashboardValue[item];
					// A vehicle context nobody has edited takes the
					// shipped dashboard layout, ignoring whatever an
					// older build left in the file for it.
					const int loaded =
						context != WRIST_CONTEXT_DEFAULT &&
						!gWristContextOwned[panel][context] ?
							fallback : (int)(int32)
							GetPrivateProfileIntA("VR", key,
								fallback, ".\\vr_settings.ini");
					*field[item] = Min(Max(loaded,
						fieldLimit[item][0]), fieldLimit[item][1]);
				}
			}
		}
	if(GetPrivateProfileIntA("VR", "VehicleHudAnchorVersion", 0,
	     ".\\vr_settings.ini") < VEHICLE_HUD_ANCHOR_VERSION){
		// Those values were authored around a panel that rode the hand and
		// can leave the dashboard one behind or below the driver. Only the
		// vehicle contexts are touched; on-foot calibration is kept.
		for(int panel = 0; panel < WRIST_PANEL_COUNT; panel++)
			for(int context = WRIST_CONTEXT_CAR;
			    context < WRIST_CONTEXT_COUNT; context++){
				const WristPlacement &dashboard =
					kVehicleHudDefault[
						context == WRIST_CONTEXT_BIKE ? 1 : 0][panel];
				gWristContextOwned[panel][context] = false;
				for(int side = 0; side < WRIST_SIDE_COUNT; side++){
					const int slot = WRIST_SLOT(context, side);
					gWristAlong[panel][slot] = dashboard.along;
					gWristAcross[panel][slot] = dashboard.across;
					gWristLift[panel][slot] = dashboard.lift;
					gWristPitch[panel][slot] = 0;
					gWristYaw[panel][slot] = 0;
					gWristRoll[panel][slot] = 0;
					gWristSize[panel][slot] = dashboard.size;
				}
			}
		SaveWristPanels();
		SaveVrInteger("VehicleHudAnchorVersion",
			VEHICLE_HUD_ANCHOR_VERSION);
	}
	// The arms carry the interface out of the box. Both corner panels belong
	// to the CLASSIC preset, which is one row away on the HUD page.
	gDistanceFog = GetPrivateProfileIntA("VR", "DistanceFog", 1,
		".\\vr_settings.ini") != 0;
	static const char *const ammoColourKey[3] = {
		"AmmoColourRed", "AmmoColourGreen", "AmmoColourBlue"
	};
	static const int ammoColourDefault[3] = { 90, 235, 120 };
	for(int channel = 0; channel < 3; channel++)
		gAmmoColour[channel] = Min(Max(GetPrivateProfileIntA("VR",
			ammoColourKey[channel], ammoColourDefault[channel],
			".\\vr_settings.ini"), 0), 255);
	gHudWeaponPanel = GetPrivateProfileIntA("VR", "HudWeaponPanel", 0,
		".\\vr_settings.ini") != 0;
	gHudClock = GetPrivateProfileIntA("VR", "HudClock", 0,
		".\\vr_settings.ini") != 0;
	for(auto &notification : gHudNotifications)
		notification.enabled = GetPrivateProfileIntA("VR", notification.key, 1,
			".\\vr_settings.ini") != 0;
	gGameplayHudEnabled =
		GetPrivateProfileIntA("VR", "GameplayHud", 1,
			".\\vr_settings.ini") != 0;
	gHudWidthPercent = Min(Max(GetPrivateProfileIntA("VR",
		"HudWidthPercent", 100, ".\\vr_settings.ini"), 50), 200);
	gHudScalePercent = Min(Max(GetPrivateProfileIntA("VR",
		"HudScalePercent", 130, ".\\vr_settings.ini"), 50), 200);
	// Win32-style profile reads return an unsigned value. Cast back to signed
	// before clamping so a saved negative offset cannot become +100.
	gHudOffsetXCm = Min(Max((int)(int32)GetPrivateProfileIntA("VR",
		"HudOffsetXCm", 0, ".\\vr_settings.ini"), -100), 100);
	gHudOffsetYCm = Min(Max((int)(int32)GetPrivateProfileIntA("VR",
		"HudOffsetYCm", 0, ".\\vr_settings.ini"), -100), 100);
	gQuestMovementOrientation = Min(Max(GetPrivateProfileIntA("VR",
		"MovementOrientation", QUEST_MOVEMENT_ORIENTATION_HEAD,
		".\\vr_settings.ini"),
		(int)QUEST_MOVEMENT_ORIENTATION_BODY),
		(int)QUEST_MOVEMENT_ORIENTATION_COUNT-1);
	gQuestHeadBobbing = GetPrivateProfileIntA("VR", "HeadBobbing", 0,
		".\\vr_settings.ini") != 0;
	const int defaultRefreshRateHz =
		StandaloneDeviceProfile::CurrentAndroidDefaultRefreshRateHz();
	gQuestRefreshRateHz = Min(Max(GetPrivateProfileIntA("VR",
		"RefreshRate", defaultRefreshRateHz, ".\\vr_settings.ini"), 60), 144);
	androidgame::SetPreferredRefreshRate(gQuestRefreshRateHz);
	const int persistedCpuPerformanceMode = GetPrivateProfileIntA("VR",
		"CpuPerformanceMode", QUEST_CPU_PERFORMANCE_SUSTAINED,
		".\\vr_settings.ini");
	// Boost is deliberately session-only. Old test builds may have persisted
	// value 2; treat that as Auto rather than re-entering Boost on startup.
	gQuestCpuPerformanceSavedMode =
		persistedCpuPerformanceMode >= QUEST_CPU_PERFORMANCE_AUTO &&
		persistedCpuPerformanceMode <= QUEST_CPU_PERFORMANCE_SUSTAINED ?
		persistedCpuPerformanceMode : QUEST_CPU_PERFORMANCE_SUSTAINED;
	gQuestCpuPerformanceMode = gQuestCpuPerformanceSavedMode;
	xrvk::setPerformanceMode(gQuestCpuPerformanceMode);
	gQuestGpuPerformanceMode = Min(Max(GetPrivateProfileIntA("VR",
		"GpuPerformanceMode", QUEST_CPU_PERFORMANCE_SUSTAINED,
		".\\vr_settings.ini"), (int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_BOOST);
	xrvk::setGpuPerformanceMode(gQuestGpuPerformanceMode);
	gQuestTurnMode = Min(Max(GetPrivateProfileIntA("VR", "TurnMode",
		QUEST_TURN_SMOOTH, ".\\vr_settings.ini"),
		(int)QUEST_TURN_SMOOTH), (int)QUEST_TURN_MODE_COUNT-1);
	gQuestTurnSensitivityPercent = Min(Max(GetPrivateProfileIntA("VR",
		"TurnSensitivityPercent", 100, ".\\vr_settings.ini"), 25), 300);
	gQuestHeadSteeringSensitivityPercent = Min(Max(
		GetPrivateProfileIntA("VR", "HeadSteeringSensitivityPercent",
			50, ".\\vr_settings.ini"), 25), 300);
	gQuestSnapTurnAngleDegrees = Min(Max(GetPrivateProfileIntA("VR",
		"SnapTurnAngleDegrees", 30, ".\\vr_settings.ini"), 15), 90);
	gVrComfortPreset = int(VrComfortPresets::ClampPreset(GetPrivateProfileIntA("VR",
		"ComfortPreset", int(VrComfortPresets::COMFORT_PRESET_STANDARD),
		".\\vr_settings.ini")));
	gComfortVignette = GetPrivateProfileIntA("VR", "ComfortVignette", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gComfortVignetteStrength = VrComfortVignette::ClampStrengthPercent(
		(int)(int32)GetPrivateProfileIntA("VR", "ComfortVignetteStrength",
			VrComfortVignette::kDefaultStrengthPercent, ".\\vr_settings.ini"));
	gSeatedMode = GetPrivateProfileIntA("VR", "SeatedMode", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gSeatedHeightOffsetCm = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"SeatedHeightOffsetCm", 0, ".\\vr_settings.ini"), -40, 60);
	gPhysicalCrouch = GetPrivateProfileIntA("VR", "PhysicalCrouch", 1,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gVirtualStock = GetPrivateProfileIntA("VR", "VirtualStock", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gAimSmoothing = GetPrivateProfileIntA("VR", "AimSmoothing", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gStickDeadzonePercent = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"StickDeadzonePercent", VrStickResponse::kDefaultDeadzonePercent,
		".\\vr_settings.ini"),
		VrStickResponse::kMinDeadzonePercent,
		VrStickResponse::kMaxDeadzonePercent);
	gStickResponseCurvePercent = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"StickResponseCurvePercent", VrStickResponse::kDefaultCurvePercent,
		".\\vr_settings.ini"),
		VrStickResponse::kMinCurvePercent,
		VrStickResponse::kMaxCurvePercent);
	gSouthpawMode = GetPrivateProfileIntA("VR", "SouthpawMode", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gHapticStrengthPercent = clamp((int)(int32)GetPrivateProfileIntA("VR",
		"HapticStrengthPercent", 100, ".\\vr_settings.ini"), 0, 200);
	gDrivingGripToggle = GetPrivateProfileIntA("VR", "DrivingGripToggle", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gForegripToggle = GetPrivateProfileIntA("VR", "ForegripToggle", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	gVehicleRemapping = GetPrivateProfileIntA("VR", "VehicleRemapping", 0,
		".\\vr_settings.ini") != 0 ? 1 : 0;
	{
		const int hrtfProf = GetPrivateProfileIntA("VR", "HrtfHeadProfile",
			int(QuestHrtfProfiles::HRTF_PROFILE_KEMAR), ".\\vr_settings.ini");
		const auto clampedHrtf = QuestHrtfProfiles::ClampProfile(hrtfProf);
		if(clampedHrtf == QuestHrtfProfiles::HRTF_PROFILE_CUSTOM){
			const char *storage = platform::storageRoot();
			if(storage && storage[0]){
				const std::string hrirPath = std::string(storage) + "/custom_hrtf.hrir";
				QuestHrtf::LoadCustomTable(hrirPath.c_str());
			}
		}
		QuestHrtf::SetHeadProfile(clampedHrtf);
		const bool dash3d = GetPrivateProfileIntA("VR", "DashboardRadio3D", 0, ".\\vr_settings.ini") != 0;
		QuestAudio::SetDashboardRadio3DEnabled(dash3d);
	}
	const int defaultPedPercent = 100;
	const int defaultCarPercent = 100;
	gTrafficPedPercent = Min(Max(GetPrivateProfileIntA("VR",
		"PedTrafficPercent", defaultPedPercent,
		".\\vr_settings.ini"), 0), 300);
	gTrafficCarPercent = Min(Max(GetPrivateProfileIntA("VR",
		"CarTrafficPercent", defaultCarPercent,
		".\\vr_settings.ini"), 0), 300);
	LoadRagdollSettings();
	LoadVehicleDeformationSettings();
	QuestPhysicsDirectorSetMode(Min(Max(GetPrivateProfileIntA("VR",
		"PhysicsDirectorMode", QUEST_PHYSICS_DIRECTOR_ADAPTIVE,
		".\\vr_settings.ini"),
		(int)QUEST_PHYSICS_DIRECTOR_OFF),
		(int)QUEST_PHYSICS_DIRECTOR_MODE_COUNT-1));
	QuestPhysicsDirectorSetPreset(Min(Max(GetPrivateProfileIntA("VR",
		"PhysicsDirectorPreset", QUEST_PHYSICS_PRESET_QUALITY,
		".\\vr_settings.ini"),
		(int)QUEST_PHYSICS_PRESET_QUALITY),
		(int)QUEST_PHYSICS_PRESET_COUNT-1));
	QuestVehicleVisualBudgetSetMode(Min(Max(GetPrivateProfileIntA("VR",
		"VehicleVisualBudgetMode", QUEST_VEHICLE_VISUAL_STOCK,
		".\\vr_settings.ini"),
		(int)QUEST_VEHICLE_VISUAL_STOCK),
		(int)QUEST_VEHICLE_VISUAL_MODE_COUNT-1));
	gVrWelcomePending = GetPrivateProfileIntA("VR", "WelcomeShown", 0,
		".\\vr_settings.ini") == 0;
	gVrWelcomeFirstRun = gVrWelcomePending;
	gVrProfileStore.Load(VrProfilesIniPath(), VrLegacySettingsIniPath());
	ApplyTrafficSettings();
	const int pendingDrawDistance = GetPrivateProfileIntA(
		"VR", "PendingDrawDistanceBaseline", 0, ".\\vr_settings.ini");
	if(pendingDrawDistance >= 80 && pendingDrawDistance <= 180){
		const float lod = clamp((float)pendingDrawDistance / 100.0f, 0.8f, 1.8f);
		FrontEndMenuManager.m_PrefsLOD = lod;
		CRenderer::ms_lodDistScale = lod;
		FrontEndMenuManager.SaveSettings();
		SaveVrInteger("PendingDrawDistanceBaseline", 0);
	}
	gVrSettingsLoaded = true;
	ReleaseUpdateCheck::StartAsync(LIBERTYVR_VERSION_TEXT);
}

static void
SaveViceCityColor(void)
{
	WritePrivateProfileStringA("VR", "ColorFilter",
		gViceCityColorEnabled ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "ViceCityColor",
		gViceCityColorEnabled ? "1" : "0", ".\\vr_settings.ini");
}

static void
SaveFxaa(void)
{
	char value[8];
	snprintf(value, sizeof(value), "%d", gSpatialAaMode);
	WritePrivateProfileStringA("VR", "AntiAliasing", value,
	                         ".\\vr_settings.ini");
}

static void
SaveGameplayHud(void)
{
	WritePrivateProfileStringA("VR", "GameplayHud",
		gGameplayHudEnabled ? "1" : "0", ".\\vr_settings.ini");
}

// One key per cutscene name under its own section, so the list grows with
// whatever the player actually watches instead of shipping a table.
static void
LoadCutsceneCameraForScene(const char *scene)
{
	gCutsceneCamera = GetPrivateProfileIntA("VRCutsceneCamera",
		scene, 0, ".\\vr_settings.ini");
	if(gCutsceneCamera < 0)
		gCutsceneCamera = 0;
}

static void
SaveCutsceneCameraForScene(const char *scene)
{
	char value[16];
	snprintf(value, sizeof(value), "%d", gCutsceneCamera);
	WritePrivateProfileStringA("VRCutsceneCamera", scene, value,
		".\\vr_settings.ini");
}

static void
SaveWristPanels(void)
{
	WritePrivateProfileStringA("VR", "WristRadar",
		gWristPanelOn[WRIST_PANEL_MAP] ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristRadarUnderside",
		gWristPanelUnderside[WRIST_PANEL_MAP] ? "1" : "0",
		".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristRadarHand",
		gWristPanelHand[WRIST_PANEL_MAP] ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristStatus",
		gWristPanelOn[WRIST_PANEL_STATUS] ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristStatusUnderside",
		gWristPanelUnderside[WRIST_PANEL_STATUS] ? "1" : "0",
		".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristStatusHand",
		gWristPanelHand[WRIST_PANEL_STATUS] ? "1" : "0",
		".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristClock",
		gWristPanelOn[WRIST_PANEL_CLOCK] ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristClockUnderside",
		gWristPanelUnderside[WRIST_PANEL_CLOCK] ? "1" : "0",
		".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristClockHand",
		gWristPanelHand[WRIST_PANEL_CLOCK] ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristAmmo",
		gWristPanelOn[WRIST_PANEL_AMMO] ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristAmmoUnderside",
		gWristPanelUnderside[WRIST_PANEL_AMMO] ? "1" : "0",
		".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristAmmoHand",
		gWristPanelHand[WRIST_PANEL_AMMO] ? "1" : "0", ".\\vr_settings.ini");
	WritePrivateProfileStringA("VR", "WristPanelGazeReveal",
		gWristPanelGaze ? "1" : "0", ".\\vr_settings.ini");
	SaveVrInteger("WristPanelGazeRangeCm", gWristPanelGazeRangeCm);
	WritePrivateProfileStringA("VR", "WristPanelsInVehicle",
		gWristPanelsInVehicle ? "1" : "0", ".\\vr_settings.ini");
	static const char *const names[7] = {
		"Along", "Across", "Lift", "Pitch", "Yaw", "Roll", "Size"
	};
	for(int panel = 0; panel < WRIST_PANEL_COUNT; panel++)
		for(int context = 0; context < WRIST_CONTEXT_COUNT; context++){
			if(context != WRIST_CONTEXT_DEFAULT)
				WritePrivateProfileStringA("VR",
					WristContextKey(panel, context),
					gWristContextOwned[panel][context] ? "1" : "0",
					".\\vr_settings.ini");
			for(int side = 0; side < WRIST_SIDE_COUNT; side++){
				const int slot = WRIST_SLOT(context, side);
				const int values[7] = {
					gWristAlong[panel][slot], gWristAcross[panel][slot],
					gWristLift[panel][slot], gWristPitch[panel][slot],
					gWristYaw[panel][slot], gWristRoll[panel][slot],
					gWristSize[panel][slot]
				};
				for(int item = 0; item < 7; item++){
					char key[64], value[32];
					snprintf(key, sizeof(key), "Wrist%s%s%s%s",
						kWristPanelKey[panel],
						kWristContextKey[context],
						side == WRIST_SIDE_INNER ? "Inner" : "Outer",
						names[item]);
					snprintf(value, sizeof(value), "%d", values[item]);
					WritePrivateProfileStringA("VR", key, value,
						".\\vr_settings.ini");
				}
			}
		}
}

// IMMERSIVE puts what has to be read on the arms and drops the corner
// clutter; CLASSIC is the desktop game's interface, all of it, in front of
// the face. Classic is what a new player gets.
enum {
	VR_HUD_PRESET_IMMERSIVE = 0,
	VR_HUD_PRESET_CLASSIC,
	VR_HUD_PRESET_CUSTOM
};

static int
CurrentHudPreset(void)
{
	if(gWristPanelOn[WRIST_PANEL_MAP] && gWristPanelOn[WRIST_PANEL_STATUS] &&
	   gWristPanelOn[WRIST_PANEL_CLOCK] && gWristPanelsInVehicle &&
	   !gHudWeaponPanel && !gHudClock)
		return VR_HUD_PRESET_IMMERSIVE;
	if(!gWristPanelOn[WRIST_PANEL_MAP] && !gWristPanelOn[WRIST_PANEL_STATUS] &&
	   !gWristPanelOn[WRIST_PANEL_CLOCK] && !gWristPanelsInVehicle &&
	   gHudWeaponPanel && gHudClock)
		return VR_HUD_PRESET_CLASSIC;
	return VR_HUD_PRESET_CUSTOM;
}

static void
ApplyHudPreset(int preset)
{
	const bool immersive = preset == VR_HUD_PRESET_IMMERSIVE;
	gWristPanelOn[WRIST_PANEL_MAP] = immersive;
	gWristPanelOn[WRIST_PANEL_STATUS] = immersive;
	gWristPanelOn[WRIST_PANEL_CLOCK] = immersive;
	gWristPanelsInVehicle = immersive;
	gWristPanelGaze = immersive;
	gHudWeaponPanel = !immersive;
	gHudClock = !immersive;
	SaveWristPanels();
	SaveVrInteger("HudWeaponPanel", gHudWeaponPanel ? 1 : 0);
	SaveVrInteger("HudClock", gHudClock ? 1 : 0);
}

static void
SaveVrInteger(const char *key, int value)
{
	char text[16];
	snprintf(text, sizeof(text), "%d", value);
	WritePrivateProfileStringA("VR", key, text, ".\\vr_settings.ini");
}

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

static const char *
VrPadTargetName(int target)
{
	return VrControllerProfiles::ActionTargetName(target);
}

static void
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

static void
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

static double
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

static int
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

static void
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

static int
SpawnVehiclePageCount(void)
{
	return Max(1, (GetVrSpawnVehicleCount()+VR_SPAWN_VEHICLES_PER_PAGE-1)/VR_SPAWN_VEHICLES_PER_PAGE);
}

static int
SpawnVehiclePageSize(void)
{
	return Max(0, Min((int)VR_SPAWN_VEHICLES_PER_PAGE, GetVrSpawnVehicleCount()-gVrSpawnVehiclePage*VR_SPAWN_VEHICLES_PER_PAGE));
}

static bool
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

static int *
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

static int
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
static bool
IsSimulationReplayAvailable(void)
{
	// Replay records and profiles the live world; frontend settings pause it.
	return gGameState == GS_PLAYING_GAME && !FrontEndMenuManager.m_bGameNotLoaded &&
		!FrontEndMenuManager.m_bMenuActive;
}

static bool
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

static bool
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

static void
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

static void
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


static void
DrawQuestSettingsPage(void)
{
	gQuestCpuPerformanceMode = Min(Max(xrvk::getPerformanceMode(),
		(int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_COUNT-1);
	BeginFullVrMenuPage("SETTINGS");
	for(int item = 0; item < VR_MAIN_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_SETTINGS, item)) continue;
#endif
		DrawFullVrMenuRow(QuestSettingsCategories[item].label, 152+item*36, 2,
			item == gVrMenuSelection, true);
	}

	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B CLOSE",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestGameSettingsPage(bool audio)
{
	BeginFullVrMenuPage(audio ? "AUDIO AND RADIO" : "LANGUAGE AND SUBTITLES");
	const int count = audio ? QuestGameSettings::AudioCount : QuestGameSettings::LanguageCount;
	for(int row = 0; row < count; ++row) {
		if(!IsMenuItemVisible(gVrMenuPage, row)) continue;
		char text[112];
		if(audio) QuestGameSettings::AudioText(row, text, sizeof(text));
		else QuestGameSettings::LanguageText(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 172+row*48, 2, row == *CurrentMenuSelection(), true);
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(gNativeSettingsPage && audio && (row == QuestGameSettings::Music || row == QuestGameSettings::Effects))
			gNativeSettingsPage->rows.back().sliderProgress = (row == QuestGameSettings::Music ?
				FrontEndMenuManager.m_PrefsMusicVolume : FrontEndMenuManager.m_PrefsSfxVolume)/127.0f;
#endif
	}
	if(!audio) {
		DrawVrMenuText("ONLY INSTALLED GAME LANGUAGES ARE SELECTABLE", VR_MENU_WIDTH/2, 610, 2, 245, 205, 90);
		DrawVrMenuText("VR SETTINGS LABELS USE ENGLISH", VR_MENU_WIDTH/2, 650, 2, 245, 205, 90);
	}
	DrawVrMenuText("LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK", VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestSimulationPage(void)
{
	BeginFullVrMenuPage("SIMULATION REPLAY", "AUTOMOBILE INPUT REPLAY - LIVE WORLD");
	if(gNativeSettingsPage) gNativeSettingsPage->showStatusNotes = true;
	char row[160];
	for(int i=0;i<SimulationReplayMenuRows;++i){
		SimulationReplayMenuRow(i,row,sizeof(row));
		DrawFullVrMenuRow(row,170+i*24,2,i==*CurrentMenuSelection(),true);
	}
	DrawVrMenuText(SimulationReplayStatus(), VR_MENU_WIDTH/2, 580, 2, 255, 222, 145);
	SimulationReplayMinimumText(row,sizeof(row));
	DrawVrMenuText(row, VR_MENU_WIDTH/2, 622, 2, 210, 190, 145);
	DrawVrMenuText("EACH PLAYBACK RESETS THE CAR AND SAVES A SEPARATE PROFILE.", VR_MENU_WIDTH/2, 654, 2, 210, 190, 145);
	DrawVrMenuText("LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B CLOSE", VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestOptimizationsPage(void)
{
	BeginFullVrMenuPage("OPTIMIZATIONS", "WORLD DETAIL AND RENDERER EXPERIMENTS");
	char rows[VR_OPT_ITEM_COUNT][112];
	const char *fovNames[xrvk::FOVEATION_LEVEL_COUNT] = {
		"OFF", "LOW", "MEDIUM", "HIGH", "DYNAMIC"
	};
	const int fovIdx = clamp(gFoveationLevel, 0, xrvk::FOVEATION_LEVEL_COUNT - 1);
	snprintf(rows[VR_OPT_FOVEATION],sizeof(rows[0]),"FOVEATED RENDERING  < %s >",
		xrvk::isFoveationSupported() ? fovNames[fovIdx] : "UNAVAILABLE");
	snprintf(rows[VR_OPT_EYE_TRACKED_FOVEATION],sizeof(rows[0]),"EYE-TRACKED FOVEATION  < %s >",
		xrvk::isEyeTrackedFoveationSupported() ? (gEyeTrackedFoveation ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_OPT_SPACE_WARP],sizeof(rows[0]),"OPENXR SPACEWARP  < %s >",
		xrvk::isSpaceWarpSupported() ? (gSpaceWarp ? "ON" : "OFF") : "UNAVAILABLE");
	const char *sharpNames[xrvk::COMPOSITOR_SHARPENING_COUNT] = { "OFF", "NORMAL", "QUALITY" };
	const int sharpIdx = clamp(gCompositorSharpening, 0, xrvk::COMPOSITOR_SHARPENING_COUNT - 1);
	snprintf(rows[VR_OPT_COMPOSITOR_SHARPENING],sizeof(rows[0]),"COMPOSITOR SHARPENING  < %s >",
		xrvk::isCompositorSharpeningSupported() ? sharpNames[sharpIdx] : "UNAVAILABLE");
	snprintf(rows[VR_OPT_CURVED_THEATER],sizeof(rows[0]),"THEATER SCREEN SHAPE  < %s >",
		xrvk::isCurvedTheaterSupported() ? (gCurvedTheater ? "CURVED" : "FLAT") : "FLAT");
	snprintf(rows[VR_OPT_VISIBILITY_MASK],sizeof(rows[0]),"HIDDEN-AREA LENS MASK  < %s >",
		xrvk::isVisibilityMaskSupported() ? (gVisibilityMask ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_OPT_DEPTH_LAYER],sizeof(rows[0]),"POSITIONAL DEPTH LAYER  < %s - RESTART >",
		gDepthLayerSubmit ? "ON" : "OFF");
	const char *mode=gWorldLodMode==WorldLodPolicy::Off?"OFF - HIGH DETAIL":
		gWorldLodMode==WorldLodPolicy::Aggressive?"AGGRESSIVE - EARLY / HIDE":gWorldLodMode==WorldLodPolicy::Performance?"PERFORMANCE - 1X SWITCH":"ON - CURRENT 2.2X MIN";
	snprintf(rows[VR_OPT_WORLD_LOD],sizeof(rows[0]),"WORLD MODEL LOD  < %s >",mode);
	snprintf(rows[VR_OPT_OPAQUE_WORLD],sizeof(rows[0]),"OPAQUE WORLD FAST PATH  < %s >",gOpaqueWorldAlphaFastPath?"ON":"OFF");
	snprintf(rows[VR_OPT_MASKED_ALPHA_SKIP],sizeof(rows[0]),"MASKED ALPHA PASS SKIP  < %s >",gMaskedAlphaPassSkip?"ON":"OFF");
	snprintf(rows[VR_OPT_CLASSIC_FOLIAGE_CUTOUT],sizeof(rows[0]),"CLASSIC FOLIAGE CUTOUT  < %s >",gClassicFoliageCutout?"ON":"OFF");
	snprintf(rows[VR_OPT_OPAQUE_MESH_BATCH],sizeof(rows[0]),"OPAQUE MESH BATCH  < %s >",gOpaqueMeshBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_INSTANCES],sizeof(rows[0]),"STATIC INSTANCING  < %s >",gStaticInstances?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_SUBMISSION_CACHE],sizeof(rows[0]),"STATIC SUBMISSION CACHE  < %s >",gStaticSubmissionCache?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_MESH_CULL],sizeof(rows[0]),"STATIC MESH FRUSTUM CULL  < %s >",gStaticMeshCull?"ON":"OFF");
	snprintf(rows[VR_OPT_STATIC_ARRAY_BATCH],sizeof(rows[0]),"STATIC TEXTURE ARRAY BATCHING  < %s >",gStaticArrayBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_CROSS_ARRAY_BATCH],sizeof(rows[0]),"CROSS-OBJECT ARRAY BATCHING  < %s >",gCrossArrayBatch?"ON":"OFF");
	snprintf(rows[VR_OPT_OPAQUE_ORDER],sizeof(rows[0]),"OPAQUE ORDER EXPERIMENT  < %s >",gOpaqueOrderExperiment?"ON":"OFF");
	snprintf(rows[VR_OPT_WORLD_BACKFACE],sizeof(rows[0]),"WORLD BACKFACE CULL  < %s >",gWorldBackface?"ON":"OFF");
	snprintf(rows[VR_OPT_WORLD_OCCLUSION],sizeof(rows[0]),"WORLD OCCLUSION  < %s >",gWorldOcclusion?"ON":"OFF");
	snprintf(rows[VR_OPT_LOD_FADE],sizeof(rows[0]),"LOD FADE TRANSITION  < %s >",gLodFadeTransitions?"ON":"OFF");
	snprintf(rows[VR_OPT_FXAA_INTEGER],sizeof(rows[0]),"FXAA INTEGER SAMPLING  < %s >",gFxaaIntegerStencil?"ON":"OFF");
	strcpy(rows[VR_OPT_SIMULATION],"SIMULATION REPLAY  < OPEN >");
	strcpy(rows[VR_OPT_BACK],"BACK TO GRAPHICS");
	int visibleRow = 0;
	for(int item=0;item<VR_OPT_ITEM_COUNT;++item){
		if(item == VR_OPT_SIMULATION && !IsSimulationReplayAvailable()) continue;
		DrawFullVrMenuRow(rows[item],144+visibleRow++*20,2,item==gVrOptimizationSelection,true,false,
			item!=VR_OPT_BACK && item!=VR_OPT_SIMULATION, item==VR_OPT_SIMULATION);
	}
	DrawVrMenuText(gVrOptimizationSelection==VR_OPT_FOVEATION?"HARDWARE FOVEATION (FDM ON QUEST / VRS ON PCVR) - LIVE":
        gVrOptimizationSelection==VR_OPT_EYE_TRACKED_FOVEATION?"GAZE-STEERED FOVEATION ON EYE-TRACKED HEADSETS":
        gVrOptimizationSelection==VR_OPT_SPACE_WARP?"OPENXR MOTION-VECTOR FRAME SYNTHESIS - EXPERIMENTAL":
        gVrOptimizationSelection==VR_OPT_COMPOSITOR_SHARPENING?"OPENXR COMPOSITOR SUPERSAMPLING AND SHARPENING":
        gVrOptimizationSelection==VR_OPT_CURVED_THEATER?"CYLINDER CINEMA CURVE FOR MENUS AND CUTSCENES":
        gVrOptimizationSelection==VR_OPT_VISIBILITY_MASK?"EARLY-Z REJECTION FOR INVISIBLE LENS CORNERS":
        gVrOptimizationSelection==VR_OPT_DEPTH_LAYER?"SUBMIT STEREO DEPTH FOR POSITIONAL TIMEWARP (NO APPSW)":
        gVrOptimizationSelection==VR_OPT_FXAA_INTEGER?"NATIVE 1:1 ONLY; OFF FILTERED / ON INTEGER STENCIL":
        gVrOptimizationSelection==VR_OPT_LOD_FADE?"LOD DISTANCE FADES; ASSET-LOADING FADES ARE SEPARATE":
        gVrOptimizationSelection==VR_OPT_CLASSIC_FOLIAGE_CUTOUT?"SELECTED CLASSIC FOLIAGE; SHARPER ALPHA EDGES":
        gVrOptimizationSelection==VR_OPT_WORLD_OCCLUSION?"GPU HI-Z OCCLUSION - BOTH EYES, CULLS ALL ENTITIES":
        gVrOptimizationSelection==VR_OPT_WORLD_BACKFACE?"CLOSED OPAQUE MESHES; COMPATIBLE WITH GPU HI-Z":
        gVrOptimizationSelection==VR_OPT_STATIC_SUBMISSION_CACHE?"REQUIRES STATIC INSTANCING":
        gVrOptimizationSelection==VR_OPT_STATIC_MESH_CULL?"KEEP MESHES VISIBLE IN EITHER EYE":
        gVrOptimizationSelection==VR_OPT_STATIC_ARRAY_BATCH?"MERGE ADJACENT OPAQUE WORLD MATERIALS":
        gVrOptimizationSelection==VR_OPT_CROSS_ARRAY_BATCH?"REQUIRES STATIC INSTANCING AND TEXTURE ARRAY BATCHING":
        gWorldLodMode==WorldLodPolicy::Off?"OFF HIDES SCENERY THAT HAS NO HIGH-DETAIL MODEL":
		gWorldLodMode==WorldLodPolicy::Aggressive?"EARLIER SWITCHING; UNPAIRED DETAIL HIDDEN":
		gWorldLodMode==WorldLodPolicy::Performance?"EARLIER WORLD LOD SWITCHING; DISTANT COVERAGE KEPT":
		"ON PRESERVES THE CURRENT WORLD LOD DISTANCES",VR_MENU_WIDTH/2,618,2,240,178,48);
}

static void
DrawQuestVisualizationPage(void)
{
    using namespace rw::vulkan::DebugVisualization;
    const auto &s=Get();
    const char *meshNames[]={"MESHES ONLY","WIREFRAME ONLY (XRAY)","MESHES + WIREFRAME","WIREFRAME - HIDDEN EDGES REMOVED"};
    const char *shadingNames[]={"NORMAL LIT","UNLIT ALBEDO","SOLID GREY","FACE NORMALS (VIEW SPACE)",
        "VERTEX COLOR","UV CHECKER","VERTEX LIGHTING","LINEAR DEPTH","MESH OVERDRAW (XRAY)","OVERDRAW - DEPTH TESTED"};
    const char *layerNames[]={"SKY / CLOUDS","BUILDINGS","ROADS / TERRAIN","PEDESTRIANS","VEHICLES",
        "OBJECTS / PROPS","WATER","PARTICLES / EFFECTS","SHADOWS"};
    BeginFullVrMenuPage("VISUALIZATION DEBUG","LIVE VIEWS - SESSION ONLY - SIMULATION CONTINUES");
    char rows[VR_VIZ_ITEM_COUNT][112];
    snprintf(rows[VR_VIZ_MESH],sizeof(rows[0]),"GEOMETRY < %s >",meshNames[s.mesh]);
    snprintf(rows[VR_VIZ_SHADING],sizeof(rows[0]),"SHADING < %s >",shadingNames[s.shading]);
    snprintf(rows[VR_VIZ_BOUNDS],sizeof(rows[0]),"COLLISION BOUNDS (CYAN) < %s >",s.bounds?"ON":"OFF");
    snprintf(rows[VR_VIZ_COLLISION],sizeof(rows[0]),"PHYSICS COLLISION SHAPES < %s >",s.collision?"ON":"OFF");
    snprintf(rows[VR_VIZ_VELOCITY],sizeof(rows[0]),"VELOCITY - ONE SECOND (YELLOW) < %s >",s.velocity?"ON":"OFF");
    snprintf(rows[VR_VIZ_RANGE],sizeof(rows[0]),"OVERLAY / DEPTH RANGE < %d M >",s.range);
    for(int i=0;i<LayerCount;++i) snprintf(rows[VR_VIZ_FIRST_LAYER+i],sizeof(rows[0]),"SHOW %s < %s >",layerNames[i],s.visible[i]?"ON":"OFF");
    strcpy(rows[VR_VIZ_RESET],"RESET ALL VISUALIZATION DEBUG");
    strcpy(rows[VR_VIZ_BACK],"BACK TO GRAPHICS");
    for(int i=0;i<VR_VIZ_ITEM_COUNT;++i)
        DrawFullVrMenuRow(rows[i],170+i*25,2,i==gVrVisualizationSelection);
    DrawVrMenuText(IsOverdraw()?"OVERDRAW: DARK TO ORANGE/WHITE = MORE SUBMITTED MESH LAYERS":
        "OVERLAYS: VISIBLE ENTITIES WITHIN RANGE - LIMIT 256",VR_MENU_WIDTH/2,625,2,240,178,48);
    DrawVrMenuText(s.shading==DepthOverdraw?"DEPTH TEST ON; DRAW-ORDER PASSES; WIREFRAME OVERRIDDEN":
        s.shading==Overdraw?"DEPTH TEST OFF; CPU CULLING KEPT; WIREFRAME OVERRIDDEN":
        "TERRAIN EMBEDDED IN BUILDING MESHES FOLLOWS BUILDINGS",VR_MENU_WIDTH/2,650,2,240,178,48);
}

static void
DrawQuestGraphicsPage(void)
{
	BeginFullVrMenuPage("GRAPHICS", "QUEST RENDERING AND PERFORMANCE");
	xrvk::RenderScaleStatus scaleStatus = {};
	const bool scaleStatusValid = xrvk::getRenderScaleStatus(&scaleStatus);
	char rows[VR_GRAPHICS_ITEM_COUNT][112];
	if(scaleStatusValid)
		snprintf(rows[VR_GRAPHICS_RENDER_SCALE], sizeof(rows[0]),
			"OUTPUT REQUEST < %d%% >  ACTIVE %.0f%% - RESTART",
			gQuestRenderScalePercent, scaleStatus.effectivePercent);
	else
		snprintf(rows[VR_GRAPHICS_RENDER_SCALE], sizeof(rows[0]),
			"OUTPUT REQUEST  < %d%% - RESTART >",
			gQuestRenderScalePercent);
	snprintf(rows[VR_GRAPHICS_MSAA], sizeof(rows[0]),
		"* STEREO MSAA  < %s - RESTART >",
		gQuestMsaaSamples >= 4 ? "4X" :
		gQuestMsaaSamples >= 2 ? "2X" : "OFF");
	snprintf(rows[VR_GRAPHICS_FXAA], sizeof(rows[0]),
		"SPATIAL AA  < %s >", gSpatialAaMode ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_PS2_ALPHA], sizeof(rows[0]),
		"* PS2 ALPHA (FENCE FIX)  < %s >",
		gPs2AlphaTest ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_MIPMAPS], sizeof(rows[0]),
		"* GENERATE MIPMAPS  < %s >",
		gGenerateMipmaps ? "ON (RESTART)" : "OFF");
	snprintf(rows[VR_GRAPHICS_FOLIAGE], sizeof(rows[0]),
		"* FOLIAGE SOFTNESS  < %s >",
		gFoliageSoftness == 3 ? "1.5 LEVELS" :
		gFoliageSoftness == 2 ? "1.0 LEVEL" :
		gFoliageSoftness == 1 ? "0.5 LEVEL" : "OFF");
	snprintf(rows[VR_GRAPHICS_DIAGNOSTICS], sizeof(rows[0]),
		"* RENDERER LOG  < %s >",
		gRenderDiagnostics ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_COLOR], sizeof(rows[0]),
		"COLOR FILTER  < %s >", gViceCityColorEnabled ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_PROFILER], sizeof(rows[0]),
		"SHOW FPS AND RENDERING STATS  < %s >",
		gProfilerDisplayMode == 3 ? "DETAILED" :
		gProfilerDisplayMode == 2 ? "MINIMAL" :
		gProfilerDisplayMode == 1 ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_CPU_PERFORMANCE], sizeof(rows[0]),
		"CPU PERFORMANCE < %s > ACTIVE %s",
		QuestCpuPerformanceModeName(gQuestCpuPerformanceMode),
		xrvk::getActivePerformanceMode() >= 0 ?
			QuestCpuPerformanceModeName(xrvk::getActivePerformanceMode()) :
			"PENDING");
	snprintf(rows[VR_GRAPHICS_GPU_PERFORMANCE], sizeof(rows[0]),
		"GPU PERFORMANCE < %s > ACTIVE %s",
		QuestCpuPerformanceModeName(gQuestGpuPerformanceMode),
		xrvk::getActiveGpuPerformanceMode() >= 0 ?
			QuestCpuPerformanceModeName(xrvk::getActiveGpuPerformanceMode()) :
			"PENDING");
	snprintf(rows[VR_GRAPHICS_SHADOWS], sizeof(rows[0]),
		"WORLD SHADOWS  < %s >",
		CShadows::IsRenderEnabled() ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_DYNAMIC_LIGHTS], sizeof(rows[0]),
		"EFFECTS  < OPEN >  LIGHTS %s",
		gDynamicLights >= 2 ? "ON + AIR GLOW" :
		gDynamicLights == 1 ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_OCCLUSION], sizeof(rows[0]),
		"OCCLUSION CULLING  < %s >",
		CRenderer::GetVrOcclusionCullingModeName());
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(VrCullViz::IsActive())
		snprintf(rows[VR_GRAPHICS_CULL_VIZ], sizeof(rows[0]),
			"CULLING VISUALIZER  < FROZEN - SELECT TO RESUME >");
	else
		snprintf(rows[VR_GRAPHICS_CULL_VIZ], sizeof(rows[0]),
			"CULLING VISUALIZER  < FREEZE AND PAINT >");
#endif
	snprintf(rows[VR_GRAPHICS_ACTIVE_PROFILING], sizeof(rows[0]),
		"ACTIVE PERFORMANCE PROFILING  < %s >",
		QuestProfilerIsRecording() ? "ON" : "OFF");
	snprintf(rows[VR_GRAPHICS_FOG], sizeof(rows[0]),
		"DISTANCE FOG  < %s >", gDistanceFog ? "ON" : "OFF");
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	snprintf(rows[VR_GRAPHICS_QUICK_START], sizeof(rows[0]),
		"QUICK TEST START  < %s - NEXT LAUNCH >",
		gQuestQuickTestStart ? "ON" : "OFF");
#endif
	snprintf(rows[VR_GRAPHICS_OPTIMIZATIONS],sizeof(rows[0]),"OPTIMIZATIONS  < OPEN >");
	snprintf(rows[VR_GRAPHICS_VISUALIZATION],sizeof(rows[0]),"VISUALIZATION DEBUG  < OPEN >");
	snprintf(rows[VR_GRAPHICS_DRAW_DISTANCE], sizeof(rows[0]), "DRAW DISTANCE  < %.2fX >", CMenuManager::m_PrefsLOD);
	strcpy(rows[VR_GRAPHICS_BACK], "BACK TO SETTINGS");
	for(int item = 0; item < VR_GRAPHICS_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_GRAPHICS, item)) continue;
#endif
		// Compact rows leave room for the status footer.
		DrawFullVrMenuRow(rows[item], 170+item*(VR_GRAPHICS_ITEM_COUNT>24 ? 20 : VR_GRAPHICS_ITEM_COUNT>23 ? 21 : 22), 2,
			item == gVrGraphicsSelection, true, false,
			item == VR_GRAPHICS_PROFILER ||
				item == VR_GRAPHICS_MIPMAPS ||
				item == VR_GRAPHICS_PS2_ALPHA ||
				item == VR_GRAPHICS_MSAA ||
				item == VR_GRAPHICS_DIAGNOSTICS ||
				item == VR_GRAPHICS_FOLIAGE,
			// Highlight the lighting submenu.
			item == VR_GRAPHICS_DYNAMIC_LIGHTS || item == VR_GRAPHICS_OPTIMIZATIONS || item == VR_GRAPHICS_VISUALIZATION);
	}
	if(scaleStatusValid){
		char activeScale[192];
		snprintf(activeScale, sizeof(activeScale),
			"OUTPUT ACTIVE %.0f%%  %u X %u  BASE %u X %u%s%s",
			scaleStatus.effectivePercent,
			scaleStatus.actualWidth, scaleStatus.actualHeight,
			scaleStatus.recommendedWidth, scaleStatus.recommendedHeight,
			scaleStatus.fallbackReason !=
				xrvk::RENDER_SCALE_FALLBACK_NONE ? "  FALLBACK: " : "",
			scaleStatus.fallbackReason !=
				xrvk::RENDER_SCALE_FALLBACK_NONE ?
				xrvk::getRenderScaleFallbackReasonName(
					scaleStatus.fallbackReason) : "");
		const bool fallback = scaleStatus.fallbackReason !=
			xrvk::RENDER_SCALE_FALLBACK_NONE;
		DrawVrMenuText(activeScale, VR_MENU_WIDTH/2, 674, 2,
			fallback ? 255 : 240, fallback ? 95 : 178,
			fallback ? 85 : 48);
		DrawVrMenuText("NATIVE SCENE  SPATIAL AA SINGLE-FRAME",
			VR_MENU_WIDTH/2, 692, 2, 210, 190, 145);
		if(scaleStatus.previousFallbackReason !=
		   xrvk::RENDER_SCALE_FALLBACK_NONE){
			char recoveredScale[192];
			snprintf(recoveredScale, sizeof(recoveredScale),
				"LAST FALLBACK %d%% TO %d%%: %s",
				scaleStatus.previousFallbackRequestedPercent,
				scaleStatus.previousFallbackPercent,
				xrvk::getRenderScaleFallbackReasonName(
					scaleStatus.previousFallbackReason));
			DrawVrMenuText(recoveredScale, VR_MENU_WIDTH/2, 710, 2,
				255, 105, 85);
		}
	}
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(VrCullViz::IsActive()){
		DrawVrMenuText(VrCullViz::StatusLine(),
			VR_MENU_WIDTH/2, 728, 2, 210, 190, 145);
		DrawVrMenuText("BLUE DRAWN   RED OFF-FRUSTUM   ORANGE OCCLUDED   YELLOW DISTANCE",
			VR_MENU_WIDTH/2, 746, 2, 210, 190, 145);
	}
	else
#endif
	if(gOcclusionCullingMode >= VR_OCCLUSION_CULLING_AUTHORED)
		DrawVrMenuText("AUTHORED CULLING IS EXPERIMENTAL: USE STEREO SAFE IF EYES DISAGREE",
			VR_MENU_WIDTH/2, 746, 2, 255, 105, 95);
	else if(gQuestRenderScalePercent >= 150)
		DrawVrMenuText("150/175% IS EXPERIMENTAL: HIGH GPU AND MEMORY LOAD",
			VR_MENU_WIDTH/2, 746, 2, 255, 120, 95);
	else if(gQuestRenderScalePercent > 100)
		DrawVrMenuText("HIGHER SCALE SHARPENS THE IMAGE BUT INCREASES GPU LOAD",
			VR_MENU_WIDTH/2, 746, 2, 255, 175, 95);
}

static void
DrawQuestWeaponsPage(void)
{
	BeginFullVrMenuPage("WEAPONS", "PHYSICAL HANDS, GRIPS AND CALIBRATION");
	char rows[VR_WEAPONS_ITEM_COUNT][112];
	for(int item = VR_WEAPONS_HANDS; item <= VR_WEAPONS_GRIP_LOCK; item++){
		const int setting = QuestWeaponSettingForWeaponItem(item);
		if(item == VR_WEAPONS_SCOPE_AIM){
			snprintf(rows[item], sizeof(rows[item]), "%s  < %s >",
				OculusVR::GetQuestWeaponSettingName(setting),
				OculusVR::GetQuestScopeAimModeName());
		}else if(item == VR_WEAPONS_PISTOL_FIRE){
			snprintf(rows[item], sizeof(rows[item]), "%s  < %s >",
				OculusVR::GetQuestWeaponSettingName(setting),
				OculusVR::IsQuestPistolHoldToRepeatEnabled() ?
					"HOLD TO REPEAT" : "SINGLE SHOT");
		}else{
			snprintf(rows[item], sizeof(rows[item]), "%s  < %s >",
				OculusVR::GetQuestWeaponSettingName(setting),
				OculusVR::GetQuestWeaponSetting(setting) ? "ON" : "OFF");
		}
	}
	const int dualType = OculusVR::GetQuestCalibrationWeaponType(1);
	snprintf(rows[VR_WEAPONS_DUAL_WIELD], sizeof(rows[0]), "DUAL WIELD %s  < %s >",
		OculusVR::IsQuestDualWieldEligible(dualType) ? GetVrWeaponName(dualType) : "",
		OculusVR::IsQuestDualWieldEligible(dualType) ?
			(OculusVR::IsQuestDualWieldEnabled(dualType) ? "ON" : "OFF") : "UNAVAILABLE");
	snprintf(rows[VR_WEAPONS_VIRTUAL_STOCK], sizeof(rows[0]),
		"VIRTUAL SHOULDER STOCK  < %s >", gVirtualStock ? "ON" : "OFF");
	snprintf(rows[VR_WEAPONS_AIM_SMOOTHING], sizeof(rows[0]),
		"TWO-HAND AIM SMOOTHING  < %s >", gAimSmoothing ? "ON" : "OFF");
	strcpy(rows[VR_WEAPONS_CALIBRATION], "WEAPON CALIBRATION  < OPEN >");
	strcpy(rows[VR_WEAPONS_BACK], "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_WEAPONS_ITEM_COUNT; item++){
		if(item == VR_WEAPONS_DUAL_WIELD) continue;
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_WEAPONS, item)) continue;
#endif
		DrawFullVrMenuRow(rows[item], 160+visibleRow++*41, 3,
			item == gVrWeaponsSelection);
	}
}

static void
DrawQuestLightingPage(void)
{
	BeginFullVrMenuPage("EFFECTS",
		"DYNAMIC LIGHTS, AIR GLOW AND CAR REFLECTIONS");
	char rows[VR_LIGHTING_ITEM_COUNT][112];
	snprintf(rows[VR_LIGHTING_MODE], sizeof(rows[0]),
		"MODE  < %s >",
		gDynamicLights >= 2 ? "ON + AIR GLOW" :
		gDynamicLights == 1 ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_INTENSITY], sizeof(rows[0]),
		"LIGHT INTENSITY  < %d%% >", gDynamicLightIntensity);
	snprintf(rows[VR_LIGHTING_GLOW_INTENSITY], sizeof(rows[0]),
		"AIR GLOW INTENSITY  < %d%% >", gDynamicLightGlowIntensity);
	snprintf(rows[VR_LIGHTING_MAX_LIGHTS], sizeof(rows[0]),
		"MAX LIGHTS  < %d >", gDynamicLightMax);
	snprintf(rows[VR_LIGHTING_CAR_REFLECTIONS], sizeof(rows[0]),
		"CAR REFLECTIONS  < %s >",
		gCarReflections ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_REFLECTION_INTENSITY], sizeof(rows[0]),
		"REFLECTION INTENSITY  < %d%% >", gCarReflectionIntensity);
	snprintf(rows[VR_LIGHTING_REFLECTION_SSR], sizeof(rows[0]),
		"SSR STRENGTH  < %d%% >", gCarReflectionSsr);
	if(gCarReflectionSsrDistance == 0)
		snprintf(rows[VR_LIGHTING_SSR_DISTANCE], sizeof(rows[0]),
			"SSR DISTANCE  < UNLIMITED >");
	else
		snprintf(rows[VR_LIGHTING_SSR_DISTANCE], sizeof(rows[0]),
			"SSR DISTANCE  < %dM >", gCarReflectionSsrDistance);
	snprintf(rows[VR_LIGHTING_SSR_SCALE], sizeof(rows[0]),
		"SSR RESOLUTION  < %s - RESTART >",
		gCarReflectionScale == 1 ? "FULL" :
		gCarReflectionScale == 2 ? "HALF" :
		gCarReflectionScale == 4 ? "QUARTER" : "EIGHTH");
	snprintf(rows[VR_LIGHTING_MODERN_WATER], sizeof(rows[0]),
		"MODERN WATER  < OPEN - %s >", gModernWater ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_SUN_SHADOWS], sizeof(rows[0]),
		"SUN SHADOW MAP  < %s >", gSunShadows ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_WET_ROADS], sizeof(rows[0]),
		"WET ROAD PUDDLES  < %s >", gWetRoadPuddles ? "ON" : "OFF");
	snprintf(rows[VR_LIGHTING_HDR_BLOOM], sizeof(rows[0]),
		"HDR BLOOM  < %s - RESTART >", gHdrBloom ? "ON" : "OFF");
	if(gRcasSharpening == 0)
		snprintf(rows[VR_LIGHTING_RCAS_SHARPENING], sizeof(rows[0]),
			"RCAS SHARPENING  < OFF >");
	else
		snprintf(rows[VR_LIGHTING_RCAS_SHARPENING], sizeof(rows[0]),
			"RCAS SHARPENING  < %d%% >", gRcasSharpening);
	snprintf(rows[VR_LIGHTING_MAX_ANISOTROPY], sizeof(rows[0]),
		"ANISOTROPIC FILTER  < %dX >", gMaxAnisotropy);
	strcpy(rows[VR_LIGHTING_BACK], "BACK TO GRAPHICS");
	for(int item = 0; item < VR_LIGHTING_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 148+item*28, 2,
			item == gVrLightingSelection, true, false);
	DrawVrMenuText("INTENSITY TAMES NEON-DENSE STREETS LIKE OCEAN DRIVE",
		VR_MENU_WIDTH/2, 620, 2, 210, 190, 145);
	DrawVrMenuText("SSR 0% OR A SHORT SSR DISTANCE GIVES THE CLASSIC LOOK",
		VR_MENU_WIDTH/2, 644, 2, 210, 190, 145);
}

static void
DrawQuestWaterPage(void)
{
	BeginFullVrMenuPage("MODERN WATER",
		"WAVES, MIRROR AND SPECULARS OVER THE ORIGINAL WATER");
	char rows[VR_WATER_ITEM_COUNT][112];
	snprintf(rows[VR_WATER_ENABLED], sizeof(rows[0]),
		"MODERN WATER  < %s >", gModernWater ? "ON" : "OFF");
	snprintf(rows[VR_WATER_WAVES], sizeof(rows[0]),
		"WAVE STRENGTH  < %d%% >", gWaterWaves);
	snprintf(rows[VR_WATER_SPEED], sizeof(rows[0]),
		"WAVE SPEED  < %d%% >", gWaterSpeed);
	snprintf(rows[VR_WATER_DISTORTION], sizeof(rows[0]),
		"MIRROR DISTORTION  < %d%% >", gWaterDistortion);
	snprintf(rows[VR_WATER_REFLECTION], sizeof(rows[0]),
		"REFLECTION  < %d%% >", gWaterReflection);
	snprintf(rows[VR_WATER_SHEEN], sizeof(rows[0]),
		"SKY SHEEN  < %d%% >", gWaterSheen);
	snprintf(rows[VR_WATER_GLINT], sizeof(rows[0]),
		"SUN GLINT  < %d%% >", gWaterGlint);
	snprintf(rows[VR_WATER_SPARKS], sizeof(rows[0]),
		"LIGHT SPARKS  < %d%% >", gWaterSparks);
	snprintf(rows[VR_WATER_SSR_SCALE], sizeof(rows[0]),
		"SSR RESOLUTION  < %s - RESTART >",
		gCarReflectionScale == 1 ? "FULL" :
		gCarReflectionScale == 2 ? "HALF" :
		gCarReflectionScale == 4 ? "QUARTER" : "EIGHTH");
	strcpy(rows[VR_WATER_BACK], "BACK TO EFFECTS");
	for(int item = 0; item < VR_WATER_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 166+item*40, 2,
			item == gVrWaterSelection, true, false);
	DrawVrMenuText("BLUR AND SHIMMER LIVE IN WAVES AND DISTORTION - TURN THEM DOWN",
		VR_MENU_WIDTH/2, 620, 2, 210, 190, 145);
	DrawVrMenuText("REFLECTION IS THE MIRROR, SHEEN THE SKY WHERE IT CANNOT REACH",
		VR_MENU_WIDTH/2, 644, 2, 210, 190, 145);
	DrawVrMenuText("SSR RESOLUTION IS ONE COPY SHARED WITH CAR REFLECTIONS",
		VR_MENU_WIDTH/2, 668, 2, 210, 190, 145);
}

static void
DrawQuestTrafficPage(void)
{
	BeginFullVrMenuPage("TRAFFIC SETTINGS",
		"LIVE DENSITY - SAFE ENTITIES CONVERGE WITHOUT HARD DELETION");
	char rows[VR_TRAFFIC_ITEM_COUNT][112];
	// Zero reads as OFF: no new spawns. What is already on the street
	// stays and leaves on its own, which is what the page promises.
	if(gTrafficPedPercent == 0)
		strcpy(rows[VR_TRAFFIC_PEDESTRIANS], "PEDESTRIANS  < OFF >");
	else
		snprintf(rows[VR_TRAFFIC_PEDESTRIANS], sizeof(rows[0]),
			"PEDESTRIANS  < %d%% >", gTrafficPedPercent);
	if(gTrafficCarPercent == 0)
		strcpy(rows[VR_TRAFFIC_VEHICLES], "VEHICLES  < OFF >");
	else
		snprintf(rows[VR_TRAFFIC_VEHICLES], sizeof(rows[0]),
			"VEHICLES  < %d%% >", gTrafficCarPercent);
	snprintf(rows[VR_TRAFFIC_PHYSICS_DIRECTOR], sizeof(rows[0]),
		"PHYSICS DIRECTOR  < %s >",
		QuestPhysicsDirectorGetModeName());
	snprintf(rows[VR_TRAFFIC_PHYSICS_PRESET], sizeof(rows[0]),
		"PHYSICS PRESET  < %s >",
		QuestPhysicsDirectorGetPresetName());
	snprintf(rows[VR_TRAFFIC_VISUAL_BUDGET], sizeof(rows[0]),
		"MODERN CAR VISUALS  < %s >",
		QuestVehicleVisualBudgetGetModeName());
	snprintf(rows[VR_TRAFFIC_VEHICLE_DEFORMATION], sizeof(rows[0]),
		"VEHICLE DEFORMATION  < OPEN - %s >",
		VehicleDeformation::IsVehicleDeformationEnabled() ? "ON" : "OFF");
	strcpy(rows[VR_TRAFFIC_RAGDOLLS], "RAGDOLL  < OPEN >");
	strcpy(rows[VR_TRAFFIC_DEFAULTS],
		"RESTORE DEFAULTS < 100/100% / MEASURE / BALANCED / STOCK / DEFORM OFF >");
	strcpy(rows[VR_TRAFFIC_BACK], "BACK TO SETTINGS");
	const bool modernVehicles = ModelSets::GetActiveForCategory(
		ModelSets::MODEL_CATEGORY_VEHICLES) == ModelSets::MODEL_SET_MODERN;
	for(int item = 0; item < VR_TRAFFIC_ITEM_COUNT; item++){
		const bool gpuWarning = modernVehicles &&
			(item == VR_TRAFFIC_VEHICLES ||
			 item == VR_TRAFFIC_VISUAL_BUDGET);
		DrawFullVrMenuRow(rows[item], 166+item*36, 2,
			item == gVrTrafficSelection, true, gpuWarning);
	}

	char status[112];
	const QuestPhysicsDirectorSnapshot physics =
		QuestPhysicsDirectorGetSnapshot();
	if(QuestPhysicsDirectorGetMode() == QUEST_PHYSICS_DIRECTOR_MEASURE &&
	   !QuestProfilerIsEnabled())
		strcpy(status, "ENABLE PROFILER FOR PHYSICS TIERS");
	else
		snprintf(status, sizeof(status),
			"%s  F/R/R/P %d/%d/%d/%d  %.2f/%.2fMS",
			QuestPhysicsDirectorGetStatusName(),
			physics.tierCount[QUEST_VEHICLE_PHYSICS_FULL],
			physics.tierCount[QUEST_VEHICLE_PHYSICS_REDUCED],
			physics.tierCount[QUEST_VEHICLE_PHYSICS_RAIL],
			physics.tierCount[QUEST_VEHICLE_PHYSICS_PROXY],
			physics.managedAverageMs, physics.budgetMs);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 478, 2,
		240, 178, 48);
	const QuestVehicleVisualBudgetSnapshot visual =
		QuestVehicleVisualBudgetGetSnapshot();
	if(visual.mode != QUEST_VEHICLE_VISUAL_STOCK)
		DrawVrMenuText("FORCED VLO CAN POP IN VR - STOCK IS RECOMMENDED",
			VR_MENU_WIDTH/2, 690, 2, 255, 105, 95);
	snprintf(status, sizeof(status),
		"VIS VHI/VLO %llu / %llu   SKIP/OCC %llu / %llu",
		(unsigned long long)visual.highVehicleSubmissions,
		(unsigned long long)visual.vloVehicleSubmissions,
		(unsigned long long)visual.atomicsSkipped,
		(unsigned long long)visual.occupantsSkipped);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 504, 2,
		240, 178, 48);
	snprintf(status, sizeof(status),
		"WALKERS %u / %.1f   CAP %d",
		CPopulation::ms_nTotalPeds, CPopulation::VrTargetAmbientPeds,
		CPopulation::MaxNumberOfPedsInUse);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 530, 3,
		240, 178, 48);
	CPedPool *pedPool = CPools::GetPedPool();
	snprintf(status, sizeof(status), "PED POOL %d / %d",
		pedPool != nil ? pedPool->GetNoOfUsedSpaces() : 0,
		pedPool != nil ? pedPool->GetSize() : 0);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 566, 3,
		240, 178, 48);
	CVehiclePool *vehPool = CPools::GetVehiclePool();
	snprintf(status, sizeof(status), "VEHICLE POOL %d / %d",
		vehPool != nil ? vehPool->GetNoOfUsedSpaces() : 0,
		vehPool != nil ? vehPool->GetSize() : 0);
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 602, 3,
		240, 178, 48);
	DrawVrMenuText("RANGES 50-300%   STEP 5%",
		VR_MENU_WIDTH/2, 664, 2, 255, 222, 145);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestRagdollPage(void)
{
	BeginFullVrMenuPage("RAGDOLL", "BODY AND VEHICLE RESPONSE");
	char rows[VR_RAGDOLL_ITEM_COUNT][80];
	snprintf(rows[VR_RAGDOLL_ENABLED], sizeof(rows[0]),
		"RAGDOLL  < %s >", VrRagdoll::IsEnabled() ? "ON" : "OFF");
	snprintf(rows[VR_RAGDOLL_BRAKING], sizeof(rows[0]),
		"VEHICLE BRAKING  < %d%% >", VrRagdoll::GetBrakePercent());
	snprintf(rows[VR_RAGDOLL_WEIGHT], sizeof(rows[0]),
		"BODY WEIGHT  < %d%% >", VrRagdoll::GetWeightPercent());
	snprintf(rows[VR_RAGDOLL_GRIP], sizeof(rows[0]),
		"CAR BODY GRIP  < %d%% >", VrRagdoll::GetGripPercent());
	snprintf(rows[VR_RAGDOLL_SHOTS], sizeof(rows[0]),
		"BULLET REACTION  < %d%% >", VrRagdoll::GetShotPercent());
	strcpy(rows[VR_RAGDOLL_DEFAULTS], "RESET RAGDOLL DEFAULTS");
	strcpy(rows[VR_RAGDOLL_BACK], "BACK TO TRAFFIC");
	for(int item = 0; item < VR_RAGDOLL_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 180+item*40, 3,
			item == gVrRagdollSelection);

	static const char *help[VR_RAGDOLL_ITEM_COUNT][2] = {
		{"PHYSICAL FALLS AND CORPSE REACTIONS",
		 "OFF USES STANDARD DEATH ANIMATIONS"},
		{"HOW MUCH A BODY SLOWS A MOVING CAR",
		 "200%: DEFAULT   1000-2000%: VERY STRONG BRAKING"},
		{"MORE MASS: SMALLER RECOIL AND STRONGER CAR RESISTANCE",
		 "50-300%   100%: 70 KG   FALL SPEED UNCHANGED"},
		{"HIGHER VALUES HELP BODIES STAY ON THE HOOD",
		 "BODIES CAN STILL SLIDE OFF WHEN TURNING OR BRAKING"},
		{"HOW STRONGLY BODIES REACT TO BULLETS",
		 "100%: DEFAULT   LOWER: SUBTLER HITS"},
		{"RESTORES WEIGHT 200% / BRAKE 200% / GRIP 150%",
		 "SHOTS 100% / RAGDOLL OFF"},
		{"RETURN TO TRAFFIC SETTINGS", ""}
	};
	const int selected = Min(Max(gVrRagdollSelection, 0),
		VR_RAGDOLL_ITEM_COUNT-1);
	DrawVrMenuText(help[selected][0], VR_MENU_WIDTH/2, 470, 2,
		255, 222, 145);
	DrawVrMenuText(help[selected][1], VR_MENU_WIDTH/2, 494, 2,
		210, 190, 145);
	DrawVrMenuText("WEIGHT 50-300%   BRAKE 0-2000%   GRIP 0-300%   SHOTS 25-200%",
		VR_MENU_WIDTH/2, 548, 2, 210, 190, 145);
	DrawVrMenuText("CHANGES APPLY NOW AND SAVE AUTOMATICALLY",
		VR_MENU_WIDTH/2, 576, 2, 210, 190, 145);
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	DrawVrMenuText(VrRagdoll::DebugLine(), VR_MENU_WIDTH/2, 620, 2,
		240, 178, 48);
	DrawVrMenuText(VrRagdoll::VehicleDebugLine(), VR_MENU_WIDTH/2, 648, 2,
		240, 178, 48);
#endif
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestDeformationPage(void)
{
	BeginFullVrMenuPage("VEHICLE DEFORMATION", "CAR BODY RESPONSE");
	char rows[VR_DEFORMATION_ITEM_COUNT][80];
	snprintf(rows[VR_DEFORMATION_ENABLED], sizeof(rows[0]),
		"DEFORMATION  < %s >", VehicleDeformation::IsVehicleDeformationEnabled() ? "ON" : "OFF");
	snprintf(rows[VR_DEFORMATION_STRENGTH], sizeof(rows[0]),
		"IMPACT STRENGTH  < %d%% >", VehicleDeformation::GetStrengthPercent());
	snprintf(rows[VR_DEFORMATION_RADIUS], sizeof(rows[0]),
		"IMPACT RADIUS  < %d%% >", VehicleDeformation::GetRadiusPercent());
	snprintf(rows[VR_DEFORMATION_MAX_DENT], sizeof(rows[0]),
		"MAXIMUM DENT  < %d CM >", VehicleDeformation::GetMaxDentCentimeters());
	snprintf(rows[VR_DEFORMATION_THRESHOLD], sizeof(rows[0]),
		"IMPACT THRESHOLD  < %d%% >", VehicleDeformation::GetThresholdPercent());
	strcpy(rows[VR_DEFORMATION_DEFAULTS], "RESET DEFORMATION DEFAULTS");
	strcpy(rows[VR_DEFORMATION_BACK], "BACK TO TRAFFIC");
	for(int item = 0; item < VR_DEFORMATION_ITEM_COUNT; item++)
		DrawFullVrMenuRow(rows[item], 180+item*40, 3,
			item == gVrDeformationSelection);
	static const char *help[VR_DEFORMATION_ITEM_COUNT][2] = {
		{"PHYSICAL DENTS IN THE CAR BODY", "OFF RESTORES THE ORIGINAL BODY SHAPE"},
		{"HIGHER: MORE DEFORMATION FROM THE SAME HIT", "25-400%   STEP 25%"},
		{"HOW WIDE THE DENT SPREADS AROUND THE IMPACT", "50-200%   STEP 10%"},
		{"LIMITS HOW FAR THE BODY CAN MOVE", "10-60 CM   STEP 2 CM"},
		{"LOWER: SMALLER IMPACTS CAN DENT THE BODY", "25-200%   STEP 25%"},
		{"STRENGTH 100% / RADIUS 100% / MAX DENT 32 CM", "THRESHOLD 100% / DEFORMATION OFF"},
		{"RETURN TO TRAFFIC SETTINGS", ""}
	};
	const int selected = Min(Max(gVrDeformationSelection, 0), VR_DEFORMATION_ITEM_COUNT-1);
	DrawVrMenuText(help[selected][0], VR_MENU_WIDTH/2, 470, 2, 255, 222, 145);
	DrawVrMenuText(help[selected][1], VR_MENU_WIDTH/2, 494, 2, 210, 190, 145);
	DrawVrMenuText("CHANGES APPLY NOW AND SAVE AUTOMATICALLY",
		VR_MENU_WIDTH/2, 576, 2, 210, 190, 145);
	DrawVrMenuText("LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestModelAssetsPage(void)
{
	BeginFullVrMenuPage("APPEARANCE", "ASSET SOURCE AND PLAYER SKIN");
	char row[112];
	snprintf(row, sizeof(row), "ASSET SOURCE  < %s >%s",
		ModelSets::GetSourceName(ModelSets::GetRequested()),
		ModelSets::IsRestartRequired() ? "  RESTART" : "");
	DrawFullVrMenuRow(row, 210, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_PRESET, true);
#ifdef __ANDROID__
	constexpr int textureRowSpace = 42;
	snprintf(row, sizeof(row), "TEXTURE FORMAT  < %s >%s",
		ModelSets::IsAstcTextureRequested() ? "ASTC 6X6" : "ORIGINAL",
		ModelSets::IsTextureRestartRequired() ? "  RESTART" : "");
	DrawFullVrMenuRow(row, 252, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_TEXTURES, ModelSets::IsAstcTextureAvailable());
#else
	constexpr int textureRowSpace = 0;
#endif
	snprintf(row,sizeof(row),"XBOX NEO MATERIALS  < %s >",gNeoEffects?"ON":"OFF");
	DrawFullVrMenuRow(row,252 + textureRowSpace,2,gVrModelAssetsSelection==VR_MODEL_ASSETS_NEO,true);
	snprintf(row,sizeof(row),"XBOX RAIN DROPLETS  < %s >",gNeoDroplets?"ON":"OFF");
	DrawFullVrMenuRow(row,294 + textureRowSpace,2,gVrModelAssetsSelection==VR_MODEL_ASSETS_DROPLETS,true);
	snprintf(row, sizeof(row), "PLAYER SKIN  < %.48s >", QuestGameSettings::SkinName());
	DrawFullVrMenuRow(row, 336 + textureRowSpace, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_SKIN, true);
	snprintf(row, sizeof(row), "UPSTATE LIBERTY  %s%s",
		gVrUpstateAvailable ? (gVrUpstateRequested ? "< ON >" : "< OFF >") : "N/A",
		gVrUpstateAvailable && gVrUpstateRequested != QuestUpstate::Active() ? "  RESTART REQUIRED" : "");
	DrawFullVrMenuRow(row, 378 + textureRowSpace, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_UPSTATE, gVrUpstateAvailable);
#if defined(_WIN32) && (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
	DrawFullVrMenuRow("TRI-PACK III  < OPEN >", 420, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_TRI_PACK, true);
	constexpr int triPackRowSpace = 42;
#else
	constexpr int triPackRowSpace = 0;
#endif
	DrawFullVrMenuRow("BACK TO SETTINGS", 420 + textureRowSpace + triPackRowSpace, 2, gVrModelAssetsSelection == VR_MODEL_ASSETS_BACK, true);
#ifdef __ANDROID__
	DrawVrMenuText(ModelSets::IsAstcTextureActive() ? "ACTIVE TEXTURES: ASTC 6X6 CACHE" :
		"ACTIVE TEXTURES: ORIGINAL", VR_MENU_WIDTH/2, 466, 2, 245, 205, 90);
	if(!ModelSets::IsAstcTextureAvailable())
		DrawVrMenuText("ASTC UNAVAILABLE FOR SELECTED ASSET SOURCE", VR_MENU_WIDTH/2, 497, 2, 210, 190, 145);
#endif
	DrawVrMenuText(ModelSets::IsOriginalXboxAudioActive() ? "ACTIVE AUDIO: ORIGINAL XBOX - SPEECH, SFX AND RADIO" :
		ModelSets::IsModernActive() ? "ACTIVE AUDIO: CLASSIC - REIMPORT XBOX ISO TO ADD AUDIO" : "ACTIVE AUDIO: CLASSIC PC",
		VR_MENU_WIDTH/2, 610, 2, 245, 205, 90);
	if(gVrUpstateSaveFailed)
		DrawVrMenuText("COULD NOT CHANGE UPSTATE LIBERTY", VR_MENU_WIDTH/2, 570, 2, 245, 205, 90);
	else if(QuestUpstate::Active())
		DrawVrMenuText("UPSTATE OVERRIDES THE SELECTED BASE ASSETS", VR_MENU_WIDTH/2, 570, 2, 245, 205, 90);
	if(!ModelSets::IsAvailable(ModelSets::MODEL_SET_CLASSIC))
		DrawVrMenuText("PC BASE NOT INSTALLED", VR_MENU_WIDTH/2, 530, 2, 210, 190, 145);
	if(!ModelSets::IsAvailable(ModelSets::MODEL_SET_MODERN))
		DrawVrMenuText("XBOX BASE NOT INSTALLED", VR_MENU_WIDTH/2, 550, 2, 210, 190, 145);
#ifdef __ANDROID__
	DrawVrMenuText("ASSET SOURCE AND TEXTURE CHANGES NEED A FULL RESTART", VR_MENU_WIDTH/2, 650, 2, 245, 205, 90);
#else
	DrawVrMenuText("ASSET SOURCE CHANGES REQUIRE A FULL RESTART", VR_MENU_WIDTH/2, 650, 2, 245, 205, 90);
#endif
}

static void
DrawQuestTriPackPage(void)
{
	BeginFullVrMenuPage("TRI-PACK III", "PC CLASSIC ASSETS");
	const bool available = ModelSets::IsTriPackAvailable() && !WorldSession::IsViewer();
	const bool requested = ModelSets::IsTriPackRequested();
	const bool active = ModelSets::IsTriPackActive();
	char row[112];
	snprintf(row, sizeof(row), "HD VEHICLES & WHEELS  %s",
		available ? (requested ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 210, 2, gVrTriPackSelection == 0, available);
	const bool policeAvailable = available && ModelSets::IsTriPackPoliceAvailable();
	snprintf(row, sizeof(row), "POLICE CAR  %s", policeAvailable ?
		(ModelSets::IsTriPackPoliceBetaRequested() ? "< BETA >" : "< RELEASE >") : "N/A");
	DrawFullVrMenuRow(row, 252, 2, gVrTriPackSelection == 1, policeAvailable);
	const bool hudAvailable = available && ModelSets::IsTriPackHudAvailable();
	snprintf(row, sizeof(row), "HD HUD & RADAR  %s", hudAvailable ?
		(ModelSets::IsTriPackHudRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 294, 2, gVrTriPackSelection == 2, hudAvailable);
	const bool weaponsAvailable = available && ModelSets::IsTriPackWeaponsAvailable();
	snprintf(row, sizeof(row), "HD WEAPONS  %s", weaponsAvailable ?
		(ModelSets::IsTriPackWeaponsRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 336, 2, gVrTriPackSelection == 3, weaponsAvailable);
	const bool vehicleOptions = available && ModelSets::IsTriPackVehicleOptionsAvailable();
	const bool vehicleOptionsEnabled = vehicleOptions && requested;
	static const char *labels[] = {"PATRIOT LIVERY", "CUBAN HERMES LIVERY", "VEHICLE DATA"};
	static const char *choices[][6] = {
		{"DEFAULT", "PAINT 1", "PAINT 2", "PAINT 3", "PAINT 4", "PAINT 5"},
		{"GTA III", "VICE CITY"},
		{"CLASSIC", "TRI-PACK"},
	};
	bool vehicleOptionsPending = false;
	for (int i = 0; i < ModelSets::TRI_PACK_VEHICLE_OPTION_COUNT; ++i) {
		const auto option = static_cast<ModelSets::eTriPackVehicleOption>(i);
		const int value = ModelSets::GetTriPackVehicleOption(option);
		if (vehicleOptions)
			snprintf(row, sizeof(row), "%s  < %s >", labels[i], choices[i][value]);
		else
			snprintf(row, sizeof(row), "%s  N/A", labels[i]);
		DrawFullVrMenuRow(row, 378 + 42*i, 2, gVrTriPackSelection == 4 + i, vehicleOptionsEnabled);
		vehicleOptionsPending |= vehicleOptionsEnabled && value != ModelSets::GetTriPackVehicleOption(option, true);
	}
	const bool fontsAvailable = available && ModelSets::IsTriPackFontsAvailable();
	snprintf(row, sizeof(row), "HD FONTS  %s", fontsAvailable ?
		(ModelSets::IsTriPackFontsRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 504, 2, gVrTriPackSelection == 7, fontsAvailable);
	const bool particlesAvailable = available && ModelSets::IsTriPackParticlesAvailable();
	snprintf(row, sizeof(row), "HD PARTICLES  %s", particlesAvailable ?
		(ModelSets::IsTriPackParticlesRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 546, 2, gVrTriPackSelection == 8, particlesAvailable);
	const bool claudeAvailable = available && ModelSets::IsTriPackClaudeAvailable();
	snprintf(row, sizeof(row), "HD CLAUDE  %s", claudeAvailable ?
		(ModelSets::IsTriPackClaudeRequested() ? "< ON >" : "< OFF >") : "N/A");
	DrawFullVrMenuRow(row, 588, 2, gVrTriPackSelection == 9, claudeAvailable);
	DrawFullVrMenuRow("BACK TO APPEARANCE", 630, 2, gVrTriPackSelection == 10, true);
	snprintf(row, sizeof(row), "ACTIVE: VEHICLES %s / HUD %s / WEAPONS %s",
		active ? "ON" : "OFF", ModelSets::IsTriPackHudActive() ? "ON" : "OFF",
		ModelSets::IsTriPackWeaponsActive() ? "ON" : "OFF");
	DrawVrMenuText(row, VR_MENU_WIDTH/2, 672, 2, 245, 205, 90);
	snprintf(row, sizeof(row), "FONTS %s / PARTICLES %s / CLAUDE %s",
		ModelSets::IsTriPackFontsActive() ? "ON" : "OFF", ModelSets::IsTriPackParticlesActive() ? "ON" : "OFF",
		ModelSets::IsTriPackClaudeActive() ? "ON" : "OFF");
	DrawVrMenuText(row, VR_MENU_WIDTH/2, 696, 2, 245, 205, 90);
	const char *status = gVrTriPackSaveFailed ? "COULD NOT SAVE SETTING" :
		!available ? (ModelSets::GetActive() != ModelSets::MODEL_SET_CLASSIC ?
			"SWITCH ASSET SOURCE TO PC AND RESTART" :
			"INSTALL TRI-PACK III IN MANAGER OR SETUP") :
		requested != active || (active && policeAvailable &&
		ModelSets::IsTriPackPoliceBetaRequested() != ModelSets::IsTriPackPoliceBetaActive()) ||
		(hudAvailable && ModelSets::IsTriPackHudRequested() != ModelSets::IsTriPackHudActive()) ||
		(weaponsAvailable && ModelSets::IsTriPackWeaponsRequested() != ModelSets::IsTriPackWeaponsActive()) ||
		(fontsAvailable && ModelSets::IsTriPackFontsRequested() != ModelSets::IsTriPackFontsActive()) ||
		(particlesAvailable && ModelSets::IsTriPackParticlesRequested() != ModelSets::IsTriPackParticlesActive()) ||
		(claudeAvailable && ModelSets::IsTriPackClaudeRequested() != ModelSets::IsTriPackClaudeActive()) ||
		vehicleOptionsPending ? "FULL RESTART REQUIRED" :
		vehicleOptions && !requested ? "ENABLE HD VEHICLES & WHEELS FOR LIVERIES AND VEHICLE DATA" :
		"CHANGES APPLY AFTER A FULL RESTART";
	DrawVrMenuText(status, VR_MENU_WIDTH/2, 720, 2, 245, 205, 90);
}

static void
DrawQuestHudPage(void)
{
	BeginFullVrMenuPage("HUD SETTINGS",
		"HEAD-LOCKED GAMEPLAY INTERFACE");
	char rows[VR_HUD_ITEM_COUNT][112];
	const int preset = CurrentHudPreset();
	snprintf(rows[VR_HUD_PRESET], sizeof(rows[0]),
		"HUD PRESET  < %s >",
		preset == VR_HUD_PRESET_IMMERSIVE ? "IMMERSIVE (EXPERIMENTAL)" :
			(preset == VR_HUD_PRESET_CLASSIC ? "CLASSIC (ON SCREEN)" :
			"CUSTOM"));
	snprintf(rows[VR_HUD_ENABLED], sizeof(rows[0]),
		"GAMEPLAY HUD  < %s >", gGameplayHudEnabled ? "ON" : "OFF");
	snprintf(rows[VR_HUD_HORIZONTAL_SCALE], sizeof(rows[0]),
		"HORIZONTAL WIDTH  < %d%% >", gHudWidthPercent);
	snprintf(rows[VR_HUD_SCALE], sizeof(rows[0]),
		"UNIFORM SCALE  < %d%% >", gHudScalePercent);
	snprintf(rows[VR_HUD_OFFSET_X], sizeof(rows[0]),
		"HORIZONTAL OFFSET  < %+d CM >", gHudOffsetXCm);
	snprintf(rows[VR_HUD_OFFSET_Y], sizeof(rows[0]),
		"VERTICAL OFFSET  < %+d CM >", gHudOffsetYCm);
	const int panel = gVrWristPanelEdit;
	snprintf(rows[VR_HUD_PANEL], sizeof(rows[0]),
		"PANEL  < %s >", WristPanelName(panel));
	snprintf(rows[VR_HUD_PANEL_SHOW], sizeof(rows[0]),
		"%s  < %s >", WristPanelName(panel),
		gWristPanelOn[panel] ? "WORN" : "OFF");
	snprintf(rows[VR_HUD_PANEL_HAND], sizeof(rows[0]),
		"WORN ON  < %s HAND >",
		gWristPanelHand[panel] ? "RIGHT" : "LEFT");
	snprintf(rows[VR_HUD_PANEL_SIDE], sizeof(rows[0]),
		"WORN  < %s >",
		gWristPanelUnderside[panel] ? "UNDER THE WRIST" : "ON TOP");
	snprintf(rows[VR_HUD_PANEL_CALIBRATE], sizeof(rows[0]),
		"PLACE AND SIZE %s  < OPEN >", WristPanelName(panel));
	snprintf(rows[VR_HUD_PANEL_GAZE], sizeof(rows[0]),
		"SHOW PANELS  < %s >",
		gWristPanelGaze ? "WHEN LOOKED AT" : "ALWAYS");
	snprintf(rows[VR_HUD_PANEL_GAZE_RANGE], sizeof(rows[0]),
		"LOOK RANGE  < %d CM >", gWristPanelGazeRangeCm);
	snprintf(rows[VR_HUD_WRIST_IN_VEHICLE], sizeof(rows[0]),
		"WRIST PANELS WHILE DRIVING  < %s >",
		gWristPanelsInVehicle ? "FIRST PERSON" : "OFF");
	snprintf(rows[VR_HUD_WEAPON_PANEL], sizeof(rows[0]),
		"WEAPON ICON AND AMMO  < %s >", gHudWeaponPanel ? "ON" : "OFF");
	snprintf(rows[VR_HUD_CLOCK], sizeof(rows[0]),
		"CLOCK  < %s >", gHudClock ? "ON" : "OFF");
	strcpy(rows[VR_HUD_SPEEDOMETER], "VEHICLE SPEEDOMETER  < OPEN >");
	strcpy(rows[VR_HUD_NOTIFICATIONS], "NOTIFICATIONS  < OPEN >");
	strcpy(rows[VR_HUD_BACK], "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_HUD_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_HUD, item))
			continue;
		DrawFullVrMenuRow(rows[item], 146+visibleRow++*33, 3,
			item == gVrHudSelection);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHudNotificationsPage(void)
{
	BeginFullVrMenuPage("HUD NOTIFICATIONS");
	for(int item = 0; item < kHudNotificationCount; item++){
		const auto &notification = gHudNotifications[item];
		char row[80];
		snprintf(row, sizeof(row), "%s  < %s >",
			notification.label, notification.enabled ? "ON" : "OFF");
		DrawFullVrMenuRow(row, 172+item*48, 3, item == gVrHudNotificationSelection);
	}
	DrawFullVrMenuRow("BACK TO HUD SETTINGS", 172+kHudNotificationCount*48, 3,
		gVrHudNotificationSelection == kHudNotificationCount);
	DrawVrMenuText("LEFT STICK SELECT   A TOGGLE   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestWristRadarPage(void)
{
	const int panel = gVrWristPanelEdit;
	const int side = gWristPanelUnderside[panel] ?
		WRIST_SIDE_INNER : WRIST_SIDE_OUTER;
	const char *sideName = side == WRIST_SIDE_INNER ? "INNER" : "OUTER";
	const char *otherName = side == WRIST_SIDE_INNER ? "OUTER" : "INNER";
	const char *panelName = WristPanelName(panel);
	const int context = gVrWristContextEdit;
	const int slot = WRIST_SLOT(context, side);
	float display[7]={gWristAlong[panel][slot]*.1f,gWristAcross[panel][slot]*.1f,gWristLift[panel][slot]*.1f,
		gWristPitch[panel][slot]*.1f,gWristYaw[panel][slot]*.1f,gWristRoll[panel][slot]*.1f,(float)gWristSize[panel][slot]};
	CVehicle *vehicle=FindPlayerVehicle();
	if(context!=WRIST_CONTEXT_DEFAULT && vehicle && context==ActiveWristContext()){
		const int set=ModelSets::GetVehiclePlacementSet(vehicle->GetModelIndex());
		const std::string prefix=VehiclePlacement::panelName(panel);
		const char *suffix[]={"Y","X","Z","Pitch","Yaw","Roll","Size"};
		for(int i=0;i<7;i++)display[i]=VehiclePlacement::runtime().value(set,vehicle->GetModelIndex(),prefix+suffix[i],i>=3&&i<=5?0:display[i]);
	}
	char heading[96];
	snprintf(heading, sizeof(heading), "WRIST %s - %s SIDE - %s",
		panelName, sideName, kWristContextName[context]);
	BeginFullVrMenuPage(heading, gVrWristCalibrationTurbo ?
		"Y: STEP 10 CM / DEG - LEFT HAND EDITS MIRROR TO RIGHT" :
		"Y: STEP 0.5 CM / DEG - LEFT HAND EDITS MIRROR TO RIGHT");
	char rows[VR_WRIST_ITEM_COUNT][112];
	snprintf(rows[VR_WRIST_CONTEXT], sizeof(rows[0]),
		"CALIBRATING FOR  < %s%s >", kWristContextName[context],
		context == WRIST_CONTEXT_DEFAULT ? "" :
			(gWristContextOwned[panel][context] ? "" :
				" - SAME AS ON FOOT"));
	snprintf(rows[VR_WRIST_SIDE], sizeof(rows[0]),
		"SIDE  < %s >", side == WRIST_SIDE_INNER ?
			"INNER (UNDER WRIST)" : "OUTER (TOP OF WRIST)");
	snprintf(rows[VR_WRIST_HAND], sizeof(rows[0]),
		"WORN ON  < %s HAND >",
		gWristPanelHand[panel] ? "RIGHT" : "LEFT");
	snprintf(rows[VR_WRIST_ALONG], sizeof(rows[0]),
		"ALONG THE ARM  < %+.1f CM >",
		display[0]);
	snprintf(rows[VR_WRIST_ACROSS], sizeof(rows[0]),
		"ACROSS THE WRIST  < %+.1f CM >",
		display[1]);
	snprintf(rows[VR_WRIST_LIFT], sizeof(rows[0]),
		"OFF THE WRIST  < %+.1f CM >", display[2]);
	snprintf(rows[VR_WRIST_PITCH], sizeof(rows[0]),
		"TILT  < %+.1f DEG >", display[3]);
	snprintf(rows[VR_WRIST_YAW], sizeof(rows[0]),
		"TURN  < %+.1f DEG >", display[4]);
	snprintf(rows[VR_WRIST_ROLL], sizeof(rows[0]),
		"SPIN  < %+.1f DEG >", display[5]);
	snprintf(rows[VR_WRIST_SIZE], sizeof(rows[0]),
		"SIZE  < %.0f%% >", display[6]);
	static const char *const colourName[3] = { "RED", "GREEN", "BLUE" };
	for(int channel = 0; channel < 3; channel++)
		snprintf(rows[VR_WRIST_COLOUR_RED+channel], sizeof(rows[0]),
			"TEXT %s  < %d >", colourName[channel],
			gAmmoColour[channel]);
	snprintf(rows[VR_WRIST_COPY], sizeof(rows[0]),
		"COPY FROM %s SIDE", otherName);
	if(context == WRIST_CONTEXT_DEFAULT)
		snprintf(rows[VR_WRIST_RESET], sizeof(rows[0]),
			"RESET %s SIDE", sideName);
	else
		strcpy(rows[VR_WRIST_RESET], "RESET PERSONAL PLACEMENT TO TEMPLATE");
	strcpy(rows[VR_WRIST_BACK], "BACK TO HUD SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_WRIST_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_WRIST_RADAR, item))
			continue;
		DrawFullVrMenuRow(rows[item], 148+visibleRow++*42, 3,
			item == gVrWristRadarSelection,
			item <= VR_WRIST_HAND || gWristPanelOn[panel]);
	}
	if(!gWristPanelOn[panel])
		DrawVrMenuText("THIS PANEL IS OFF - TURN IT ON IN HUD SETTINGS",
			VR_MENU_WIDTH/2, 690, 2, 245, 205, 90);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestVehiclePage(void)
{
	LoadPersistentBodyIKSettings();
	BeginFullVrMenuPage(gVrVehicleSubpage ? "VEHICLES / CONTROLS (2/2)" : "VEHICLES / VIEW (1/2)",
		"DRIVING CONTROLS AND PER-VEHICLE CALIBRATION");
	char rows[VR_VEHICLE_ITEM_COUNT][112];
	// Third person is a per-kind choice now, so the page reads the one it is
	// showing rather than whatever the player happens to be sitting in.
	const bool thirdPersonView = OculusVR::IsQuestVehicleKindThirdPerson();
	snprintf(rows[VR_VEHICLE_KIND], sizeof(rows[0]),
		"SETTINGS FOR  < %s >", OculusVR::GetQuestVehicleKindName());
	snprintf(rows[VR_VEHICLE_DRIVING_TYPE], sizeof(rows[0]),
		"DRIVING TYPE  < %s >", thirdPersonView ?
			"DEFAULT (THIRD PERSON)" :
			OculusVR::GetQuestVehicleKindDrivingTypeName());
	snprintf(rows[VR_VEHICLE_SITTING_BODY_IK], sizeof(rows[0]),
		"SITTING BODY IK  < %s >",
		gVehicleBodyIKEnabled ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_THIRD_PERSON], sizeof(rows[0]),
		"VIEW  < %s >",
		thirdPersonView ? "THIRD PERSON" : "FIRST PERSON");
	snprintf(rows[VR_VEHICLE_FORWARD_FIRE], sizeof(rows[0]),
		"DEFAULT FORWARD FIRE (B)  < %s >",
		OculusVR::IsQuestVehicleForwardFireEnabled() ? "ON" : "OFF");
	if(OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		snprintf(rows[VR_VEHICLE_DEFAULT_SEAT_HEIGHT], sizeof(rows[0]),
			"DEFAULT %s HEIGHT  < %+d CM >",
			OculusVR::GetQuestDefaultVehicleViewOffsetName(),
			OculusVR::GetQuestDefaultVehicleSeatHeightCm());
		snprintf(rows[VR_VEHICLE_DEFAULT_SEAT_FORWARD], sizeof(rows[0]),
			"DEFAULT %s FORWARD  < %+d CM >",
			OculusVR::GetQuestDefaultVehicleViewOffsetName(),
			OculusVR::GetQuestDefaultVehicleSeatDistanceCm());
	}else{
		strcpy(rows[VR_VEHICLE_DEFAULT_SEAT_HEIGHT],
			"DEFAULT VIEW HEIGHT  < ENTER DEFAULT CAR / BIKE >");
		strcpy(rows[VR_VEHICLE_DEFAULT_SEAT_FORWARD],
			"DEFAULT VIEW FORWARD  < ENTER DEFAULT CAR / BIKE >");
	}
	if(OculusVR::HasQuestVehicleSeatCalibrationTarget() &&
	   !OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		snprintf(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT], sizeof(rows[0]),
			"%s GLOBAL HEIGHT  < %+d CM >", OculusVR::GetQuestVehicleCategoryName(),
			OculusVR::GetQuestVehicleGlobalSeatHeightCm());
		snprintf(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD], sizeof(rows[0]),
			"%s GLOBAL FORWARD  < %+d CM >", OculusVR::GetQuestVehicleCategoryName(),
			OculusVR::GetQuestVehicleGlobalSeatDistanceCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], sizeof(rows[0]),
			"MODEL HEIGHT  < %+d CM >", OculusVR::GetQuestVehicleModelSeatHeightCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], sizeof(rows[0]),
			"MODEL FORWARD  < %+d CM >", OculusVR::GetQuestVehicleModelSeatDistanceCm());
	}else if(OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT],
			"GLOBAL HEIGHT  < IMMERSIVE / MOTION ONLY >");
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD],
			"GLOBAL FORWARD  < IMMERSIVE / MOTION ONLY >");
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], sizeof(rows[0]),
			"MODEL HEIGHT  < %+d CM >",
			OculusVR::GetQuestVehicleModelSeatHeightCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], sizeof(rows[0]),
			"MODEL FORWARD  < %+d CM >",
			OculusVR::GetQuestVehicleModelSeatDistanceCm());
	}else{
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT], "GLOBAL HEIGHT  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD], "GLOBAL FORWARD  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], "MODEL HEIGHT  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], "MODEL FORWARD  < ENTER VEHICLE >");
	}
	snprintf(rows[VR_VEHICLE_WINDOWS_VISIBLE], sizeof(rows[0]),
		"SHOW CAR WINDOWS  < %s >",
		OculusVR::AreQuestCarWindowsVisible() ? "VISIBLE" : "HIDDEN");
	snprintf(rows[VR_VEHICLE_DAMAGED_HOOD], sizeof(rows[0]),
		"DAMAGED HOOD  < %s >",
		OculusVR::GetQuestDamagedHoodModeName());
	snprintf(rows[VR_VEHICLE_PAGE], sizeof(rows[0]),
		"%s  < OPEN >", gVrVehicleSubpage ? "VIEW SETTINGS (1/2)" : "CONTROLS (2/2)");
	snprintf(rows[VR_VEHICLE_MOTION_HAND], sizeof(rows[0]),
		"MOTION STEERING HAND  < %s >",
		OculusVR::GetQuestMotionSteeringHand() == 0 ?
			"LEFT" : "RIGHT");
	snprintf(rows[VR_VEHICLE_WHEEL_VISIBLE], sizeof(rows[0]),
		"ALL CARS VIRTUAL WHEEL  < %s >",
		OculusVR::IsQuestImmersiveCarWheelVisible() ? "VISIBLE" : "HIDDEN");
	snprintf(rows[VR_VEHICLE_MODEL_WHEEL_VISIBLE], sizeof(rows[0]),
		"THIS MODEL VIRTUAL WHEEL  < %s >",
		OculusVR::GetQuestVehicleModelWheelVisibilityName());
	snprintf(rows[VR_VEHICLE_WHEEL_HAND_PULL_BACK], sizeof(rows[0]),
		"WHEEL HAND PULL BACK  < %+d MM >",
		OculusVR::GetQuestWheelHandPullBackMm());
	snprintf(rows[VR_VEHICLE_HANDLE_HIGHLIGHTS], sizeof(rows[0]),
		"GRIP HIGHLIGHTS  < %s >",
		OculusVR::AreQuestVehicleHandleHighlightsEnabled() ?
			"ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_LOCK_HORIZON], sizeof(rows[0]),
		"BIKE LOCK HORIZON  < %s >",
		OculusVR::IsQuestBikeHorizonLocked() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_THROTTLE], sizeof(rows[0]),
		"BIKE THROTTLE  < %s >",
		OculusVR::IsQuestBikeManualThrottle() ?
			"WRIST TWIST" : "RIGHT TRIGGER");
	snprintf(rows[VR_VEHICLE_BIKE_VISUAL_LEAN], sizeof(rows[0]),
		"BIKE LEAN SHOWN  < %d%% >",
		OculusVR::GetQuestBikeVisualLeanPercent());
	snprintf(rows[VR_VEHICLE_BIKE_VIEW_TILT], sizeof(rows[0]),
		"BIKE VIEW FOLLOWS TILT  < %s >",
		OculusVR::IsQuestBikeViewFollowingTilt() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_THROW_RIDER], sizeof(rows[0]),
		"THROWN OFF ON A CRASH  < %s >",
		OculusVR::CanQuestBikeRiderBeThrown() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_CALIBRATION], sizeof(rows[0]),
		"CONTROL CALIBRATION  < %s >",
		OculusVR::IsQuestVehicleCalibrationAvailable() ?
			"OPEN" : "ENTER VEHICLE");
	strcpy(rows[VR_VEHICLE_SPEEDOMETER], "SPEEDOMETER  < OPEN >");
	strcpy(rows[VR_VEHICLE_MIRRORS], "MIRRORS  < OPEN >");
	strcpy(rows[VR_VEHICLE_BACK], gVrVehicleSubpage ? "BACK TO VIEW SETTINGS" : "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_VEHICLE_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_VEHICLE, item))
			continue;
		// Which control the bike takes its throttle from decides whether the
		// thing moves at all, and it is the first row a new rider comes
		// looking for. It is marked so it can be found without reading.
		DrawFullVrMenuRow(rows[item], 158+visibleRow++*32, 2,
			item == gVrVehicleSelection, true,
			item == VR_VEHICLE_BIKE_THROTTLE);
	}
	DrawVrMenuText("VALUES ARE SAVED IN VR SETTINGS",
		VR_MENU_WIDTH/2, 694, 2, 240, 178, 48);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestMirrorsPage(void)
{
	BeginFullVrMenuPage("VEHICLE MIRRORS");
	for(int row = 0; row < QuestVehicleMirrors::MenuRows; row++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_MIRRORS, row)) continue;
		char text[112];
		QuestVehicleMirrors::MenuRow(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 145+row*33, 2, row == *CurrentMenuSelection(), true);
	}
	DrawVrMenuText(QuestVehicleMirrors::Status(), VR_MENU_WIDTH/2, 640, 2, 240, 178, 48);
}

static void
DrawQuestSpeedometerPage(void)
{
	BeginFullVrMenuPage("VEHICLE SPEEDOMETER");
	for(int row=0; row<QuestSpeedometer::MenuRows; ++row) {
		if(!IsMenuItemVisible(VR_MENU_PAGE_SPEEDOMETER, row)) continue;
		char text[112]; QuestSpeedometer::MenuRow(row,text,sizeof(text));
		DrawFullVrMenuRow(text,158+row*36,2,row==*CurrentMenuSelection(),true);
	}
	DrawVrMenuText(QuestSpeedometer::Status(),VR_MENU_WIDTH/2,640,2,240,178,48);
	DrawVrMenuText("PLACEMENT SAVES PER MODEL / MODELSET - BOTH STYLES SHARE IT",VR_MENU_WIDTH/2,678,2,210,190,145);
}

static void
DrawQuestRadioPage(void)
{
    BeginFullVrMenuPage("RADIO AND CUSTOM MUSIC");
    for(int row=0;row<QuestRadio::MenuRows;++row) {
		if(!IsMenuItemVisible(VR_MENU_PAGE_RADIO, row)) continue;
        char text[112]; QuestRadio::MenuRow(row,text,sizeof(text));
        DrawFullVrMenuRow(text,158+row*28,2,row==gVrRadioSelection,true);
    }
    DrawVrMenuText(QuestMusic::Status(),VR_MENU_WIDTH/2,626,2,110,230,170);
    DrawVrMenuText(QuestRadio::MenuStatus(),VR_MENU_WIDTH/2,654,2,240,178,48);
    DrawVrMenuText("POSITION CHANGES ARE PREVIEWS UNTIL SAVED",VR_MENU_WIDTH/2,686,2,210,190,145);
    DrawVrMenuText("LEFT STICK SELECT   L2 / R2 ADJUST   A SELECT   B BACK",VR_MENU_WIDTH/2,718,2,210,190,145);
}

static void
DrawQuestPdaPage(void)
{
	BeginFullVrMenuPage("LOVEPAD 2001 SETTINGS");
	for(int row = 0; row < QuestPda::MenuRows; ++row) {
		char text[112];
		QuestPda::MenuRow(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 158 + row * 40, 2, row == gVrPdaSelection, true);
	}
	DrawVrMenuText(QuestPda::MenuStatus(), VR_MENU_WIDTH / 2, 654, 2, 240, 178, 48);
}

static void
DrawQuestVehicleCalibrationPage(void)
{
	char heading[128];
	snprintf(heading, sizeof(heading), "VEHICLE CONTROLS - %s",
		OculusVR::GetQuestActiveVehicleName());
	BeginFullVrMenuPage(heading,
		"VALUES ARE SAVED FOR THIS VEHICLE MODEL");
	const int valueCount =
		OculusVR::GetQuestVehicleCalibrationItemCount();
	for(int rowIndex = 0; rowIndex <= valueCount; rowIndex++){
		char row[112];
		const int item = OculusVR::GetQuestVehicleCalibrationItemForRow(rowIndex);
		const char *label = OculusVR::GetQuestVehicleCalibrationItemName(item);
		if(item == OculusVR::QUEST_VEHICLE_CAL_HAND)
			snprintf(row, sizeof(row), "%s  < %s >", label,
				gVrVehicleCalibrationHand == 0 ?
					"LEFT" : "RIGHT");
		else if(rowIndex < valueCount){
			const int value =
				OculusVR::GetQuestVehicleCalibrationValue(
					gVrVehicleCalibrationHand, item);
			if(OculusVR::IsQuestVehicleCalibrationRotation(item))
				snprintf(row, sizeof(row),
					"%s  < %+.1f DEG >", label,
					(float)value/2.0f);
			else if(OculusVR::IsQuestVehicleCalibrationWholeCentimeters(item))
				snprintf(row, sizeof(row), "%s  < %d CM >",
					label, value);
			else
				snprintf(row, sizeof(row),
					"%s  < %+.1f CM >", label,
					(float)value/2.0f);
		}else
			strcpy(row, "BACK TO VEHICLE SETTINGS");
		DrawFullVrMenuRow(row, 166+rowIndex*29, 2,
			rowIndex == gVrVehicleCalibrationSelection,
			true);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestLocomotionPage(void)
{
	LoadPersistentBodyIKSettings();
	LoadXboxHeadFit();
	BeginFullVrMenuPage("LOCOMOTION",
		"MOVEMENT AND COMFORT TURNING");
	char rows[VR_LOCOMOTION_ITEM_COUNT][112];
	snprintf(rows[VR_LOCOMOTION_COMFORT_PRESET], sizeof(rows[0]),
		"COMFORT PRESET  < %s >",
		VrComfortPresets::ComfortPresetName(VrComfortPresets::ClampPreset(gVrComfortPreset)));
	snprintf(rows[VR_LOCOMOTION_COMFORT_VIGNETTE], sizeof(rows[0]),
		"COMFORT VIGNETTE  < %s >", gComfortVignette ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_VIGNETTE_STRENGTH], sizeof(rows[0]),
		"VIGNETTE STRENGTH  < %d%% >", gComfortVignetteStrength);
	snprintf(rows[VR_LOCOMOTION_SEATED_MODE], sizeof(rows[0]),
		"SEATED MODE (+35 CM)  < %s >", gSeatedMode ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_SEATED_HEIGHT], sizeof(rows[0]),
		"HEIGHT OFFSET  < %+d CM >", gSeatedHeightOffsetCm);
	snprintf(rows[VR_LOCOMOTION_PHYSICAL_CROUCH], sizeof(rows[0]),
		"PHYSICAL IRL CROUCH  < %s >", gPhysicalCrouch ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_MOVEMENT_ORIENTATION], sizeof(rows[0]),
		"MOVEMENT DIRECTION  < %s >",
		gQuestMovementOrientation ==
			QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL ?
				"HEAD TURN EXP" :
		gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_HEAD ?
			"HEAD" : "BODY");
	snprintf(rows[VR_LOCOMOTION_TURN_MODE], sizeof(rows[0]),
		"TURNING  < %s >",
		gQuestTurnMode == QUEST_TURN_SNAP ? "SNAP" : "SMOOTH");
	if(gQuestMovementOrientation ==
	   QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL)
		snprintf(rows[VR_LOCOMOTION_TURN_SENSITIVITY], sizeof(rows[0]),
			"HEAD TURN SENSITIVITY  < %d%% >",
			gQuestHeadSteeringSensitivityPercent);
	else
		snprintf(rows[VR_LOCOMOTION_TURN_SENSITIVITY], sizeof(rows[0]),
			"SMOOTH TURN SENSITIVITY  < %d%% >",
			gQuestTurnSensitivityPercent);
	snprintf(rows[VR_LOCOMOTION_SNAP_ANGLE], sizeof(rows[0]),
		"SNAP TURN ANGLE  < %d DEG >", gQuestSnapTurnAngleDegrees);
	snprintf(rows[VR_LOCOMOTION_HEAD_BOBBING], sizeof(rows[0]),
		"WALKING HEAD BOB  < %s >", gQuestHeadBobbing ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_KNOCKDOWN_TILT], sizeof(rows[0]),
		"KNOCKDOWN VIEW  < %s >",
		ModelSets::IsModernActive() ?
			(gXboxHeadFit.value[QuestHeadCalibration::BONE_VIEW] ? "HEAD BONE" : "LEVEL HORIZON") :
			(androidgame::VrKnockdownTiltEnabled() ? "IMMERSIVE TILT" : "LEVEL HORIZON"));
	snprintf(rows[VR_LOCOMOTION_FALL_VIEW], sizeof(rows[0]),
		"FALL VIEW  < %s >",
		androidgame::VrImmersiveFallViewEnabled() ? "IMMERSIVE" : "STANDARD");
	snprintf(rows[VR_LOCOMOTION_CUTSCENES], sizeof(rows[0]),
		"CUTSCENES  < %s >",
		gCutsceneMode ? "STEREO  R3 CAMERA  L3 KEEP" : "CINEMA SCREEN");
	snprintf(rows[VR_LOCOMOTION_BODY_IK], sizeof(rows[0]),
		"BODY IK  < %s >", gBodyIKEnabled ? "ON" : "OFF");
	strcpy(rows[VR_LOCOMOTION_HEAD_CALIBRATION],"XBOX HEAD / BODY FIT  < OPEN >");
	snprintf(rows[VR_LOCOMOTION_REFRESH_RATE], sizeof(rows[0]),
		"REFRESH RATE  < %d HZ >", gQuestRefreshRateHz);
	strcpy(rows[VR_LOCOMOTION_RECENTER], "RECENTER VIEW");
	snprintf(rows[VR_LOCOMOTION_BORDERS], sizeof(rows[0]), "CINEMA SCREEN BORDERS  < %s >", CMenuManager::m_PrefsCutsceneBorders ? "ON" : "OFF");
	strcpy(rows[VR_LOCOMOTION_BACK], "BACK TO SETTINGS");
	std::vector<int> visibleItems;
	visibleItems.reserve(VR_LOCOMOTION_ITEM_COUNT);
	int selectedVisibleIndex = 0;
	for(int item = 0; item < VR_LOCOMOTION_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_LOCOMOTION, item)) continue;
#endif
		if(item == gVrLocomotionSelection)
			selectedVisibleIndex = static_cast<int>(visibleItems.size());
		visibleItems.push_back(item);
	}
	const int total = static_cast<int>(visibleItems.size());
	const int visibleWindow = 12;
	const int first = gNativeSettingsPage ? 0 : (selectedVisibleIndex / visibleWindow) * visibleWindow;
	const int last = gNativeSettingsPage ? total : Min(total, first + visibleWindow);
	for(int idx = first; idx < last; ++idx){
		const int item = visibleItems[idx];
		DrawFullVrMenuRow(rows[item], 154 + (idx - first) * 41, 2,
			item == gVrLocomotionSelection);
	}
	// The one setting a standing player can be hurt by without knowing why.
	if(gVrLocomotionSelection == VR_LOCOMOTION_MOVEMENT_ORIENTATION)
		DrawVrMenuText(
			"BODY IGNORES PHYSICAL TURNS - PRESS A TO REACH IT",
			VR_MENU_WIDTH/2, 668, 2, 255, 205, 90);
	else if(!gNativeSettingsPage && total > visibleWindow){
		char pageBuf[32];
		snprintf(pageBuf, sizeof(pageBuf), "PAGE %d / %d",
			(first / visibleWindow) + 1,
			(total + visibleWindow - 1) / visibleWindow);
		DrawVrMenuText(pageBuf, VR_MENU_WIDTH/2, 668, 2, 255, 205, 90);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHeadCalibrationPage(void)
{
	using namespace QuestHeadCalibration;
	LoadXboxHeadFit();
	BeginFullVrMenuPage("XBOX HEAD / BODY FIT","LIVE ADJUSTMENTS - CENTIMETRES AND DEGREES");
	char rows[COUNT][112];
	snprintf(rows[FORWARD],sizeof(rows[0]),"CAMERA FORWARD  < %+d CM >",gXboxHeadFit.value[FORWARD]);
	snprintf(rows[HEIGHT],sizeof(rows[0]),"CAMERA HEIGHT  < %+d CM >",gXboxHeadFit.value[HEIGHT]);
	snprintf(rows[SIDE],sizeof(rows[0]),"CAMERA RIGHT  < %+d CM >",gXboxHeadFit.value[SIDE]);
	snprintf(rows[BODY_YAW],sizeof(rows[0]),"BODY YAW  < %+d DEG >",gXboxHeadFit.value[BODY_YAW]);
	snprintf(rows[LOCK],sizeof(rows[0]),"KNOCKDOWN MOVEMENT  < %s >",gXboxHeadFit.value[LOCK] ? "HEAD LOCKED" : "ROOMSCALE");
	snprintf(rows[BONE_VIEW],sizeof(rows[0]),"KNOCKDOWN VIEW  < %s >",gXboxHeadFit.value[BONE_VIEW] ? "HEAD BONE" : "LEVEL");
	strcpy(rows[SAVE],"SAVE AS MY DEFAULT"); strcpy(rows[RESTORE],"RESTORE MY DEFAULT");
	strcpy(rows[FACTORY],"RESET FACTORY FIT"); strcpy(rows[RECENTER],"RECENTER VIEW");
	strcpy(rows[BACK],"BACK TO LOCOMOTION");
	for(int row=0;row<COUNT;++row)
		DrawFullVrMenuRow(rows[row],150+row*42,3,row==gVrHeadCalibrationSelection);
	DrawVrMenuText(gXboxHeadFitNotice[0] ? gXboxHeadFitNotice :
		(ModelSets::IsModernActive() ? "XBOX FIT ACTIVE - ADJUSTMENTS ARE SAVED AUTOMATICALLY" : "SELECT ORIGINAL XBOX ASSETS TO PREVIEW THIS FIT"),
		VR_MENU_WIDTH/2,668,2,255,205,90);
	DrawVrMenuText("LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2,718,2,210,190,145);
}

static void
DrawQuestControlsPage(void)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
	const bool editable = gVrProfileStore.CanEditActiveProfile(ctrl);

	BeginFullVrMenuPage("CONTROLS",
		profile.isDefault ?
			"DEFAULT PROFILE IS LOCKED - STICKS, GRIP AND HAPTICS STAY EDITABLE" :
			"REMAP BUTTONS, STICKS, GRIP MODES AND HAPTICS");

	std::vector<VrControlsRow> rows;
	BuildVrControlsRows(rows);

	const int total = static_cast<int>(rows.size());
	const int visibleWindow = 12;
	const int first = gNativeSettingsPage ? 0 : (gVrControlsSelection / visibleWindow) * visibleWindow;
	const int last = gNativeSettingsPage ? total : Min(total, first + visibleWindow);

	char ctrlLabel[64];
	FormatControllerSelectorLabel(ctrlLabel, sizeof(ctrlLabel));

	for(int idx = first; idx < last; ++idx){
		const VrControlsRow row = rows[idx];
		char line[112];
		bool available = true;
		switch(row.kind){
		case VR_CTRL_ROW_CONTROLLER:
			snprintf(line, sizeof(line), "CONTROLLER  < %s >", ctrlLabel);
			break;
		case VR_CTRL_ROW_PROFILE:
			if(profile.isDefault)
				snprintf(line, sizeof(line), "PROFILE  < DEFAULT (LOCKED) >");
			else
				snprintf(line, sizeof(line), "PROFILE  < %s >", profile.name.c_str());
			break;
		case VR_CTRL_ROW_DIAGRAM:
			strcpy(line, "CONTROLLER DIAGRAM  < VIEW >");
			break;
		case VR_CTRL_ROW_NEW_PROFILE:
			available = gVrProfileStore.CanCreateProfile(ctrl);
			snprintf(line, sizeof(line), "NEW PROFILE (COPY DEFAULT)  < %s >",
			         available ? "CREATE" : "FULL");
			break;
		case VR_CTRL_ROW_DELETE_PROFILE:
			available = gVrProfileStore.CanDeleteActiveProfile(ctrl);
			if(!available)
				strcpy(line, "DELETE PROFILE");
			else if(gVrControlsDeleteArmed)
				strcpy(line, "DELETE PROFILE  < CONFIRM? >");
			else
				strcpy(line, "DELETE PROFILE");
			break;
		case VR_CTRL_ROW_BINDING:
			available = editable;
			snprintf(line, sizeof(line), "%s  < %s >",
			         VrPadSourceName(row.source),
			         VrPadTargetName(profile.bindings[row.source]));
			break;
		case VR_CTRL_ROW_LOOK_BEHIND:
			available = editable;
			snprintf(line, sizeof(line), "R3 LOOKS BEHIND  < %s >",
			         profile.stickLookBehind ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_CROUCH:
			available = editable;
			snprintf(line, sizeof(line), "L3 CROUCHES  < %s >",
			         profile.stickCrouch ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_GRIP_FORCE_GATE:
			available = editable;
			snprintf(line, sizeof(line), "INDEX GRIP FORCE GATE  < %s >",
			         profile.gripForceGate ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_GRIP_THRESHOLD:
			available = editable && profile.gripForceGate;
			snprintf(line, sizeof(line), "GRIP FORCE THRESHOLD  < %d%% >",
			         profile.gripThresholdPercent);
			break;
		case VR_CTRL_ROW_SOUTHPAW:
			snprintf(line, sizeof(line), "SOUTHPAW (SWAP STICKS)  < %s >",
			         gSouthpawMode ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_STICK_DEADZONE:
			snprintf(line, sizeof(line), "STICK DEADZONE  < %d%% >",
			         gStickDeadzonePercent);
			break;
		case VR_CTRL_ROW_STICK_CURVE:
			snprintf(line, sizeof(line), "STICK RESPONSE CURVE  < %.2f%s >",
			         gStickResponseCurvePercent * 0.01f,
			         gStickResponseCurvePercent == 100 ? " LINEAR" : " EXPO");
			break;
		case VR_CTRL_ROW_HAPTIC_STRENGTH:
			snprintf(line, sizeof(line), "HAPTIC STRENGTH  < %d%% >",
			         gHapticStrengthPercent);
			break;
		case VR_CTRL_ROW_DRIVING_GRIP_TOGGLE:
			snprintf(line, sizeof(line), "STEERING WHEEL GRIP  < %s >",
			         gDrivingGripToggle ? "TOGGLE" : "HOLD");
			break;
		case VR_CTRL_ROW_FOREGRIP_TOGGLE:
			snprintf(line, sizeof(line), "TWO-HAND FOREGRIP  < %s >",
			         gForegripToggle ? "TOGGLE" : "HOLD");
			break;
		case VR_CTRL_ROW_VEHICLE_REMAPPING:
			snprintf(line, sizeof(line), "VEHICLE BUTTON REMAP  < %s >",
			         gVehicleRemapping ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_BACK:
		default:
			strcpy(line, "BACK TO SETTINGS");
			break;
		}
		DrawFullVrMenuRow(line, 162 + (idx - first) * 42, 2,
		                  idx == gVrControlsSelection, available);
	}
	if(!gNativeSettingsPage && total > visibleWindow){
		char pageBuf[32];
		snprintf(pageBuf, sizeof(pageBuf), "PAGE %d / %d",
		         (first / visibleWindow) + 1,
		         (total + visibleWindow - 1) / visibleWindow);
		DrawVrMenuText(pageBuf, VR_MENU_WIDTH/2, 676, 2, 255, 205, 90);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestControllerDiagramPage(void)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
	const bool isDetected = gVrProfileStore.IsDetectedControllerKnown() &&
	                        ctrl == gVrProfileStore.DetectedController();

	BeginFullVrMenuPage("CONTROLLER DIAGRAM",
		"LIVE BUTTON MAP FOR ACTIVE PROFILE");

#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
	if(gNativeSettingsPage){
		gNativeSettingsPage->controllerDiagram = true;
		gNativeSettingsPage->diagramController = static_cast<int>(ctrl);
		gNativeSettingsPage->diagramLegendMode = gVrDiagramLegendMode;
		gNativeSettingsPage->diagramDetected = isDetected;
		gNativeSettingsPage->diagramProfile = profile;
		return;
	}
#endif
	VrControllerDiagram::RenderRequest req;
	req.controller = ctrl;
	req.profile = profile;
	req.legendMode = VrControllerDiagram::ClampLegendMode(gVrDiagramLegendMode);
	req.isDetectedController = isDetected;
	req.showHeader = true;
	VrControllerDiagram::Render(
		gVrMenuPixels, VR_MENU_WIDTH, VR_MENU_HEIGHT,
		44, 134, VR_MENU_WIDTH - 88, 548,
		req, VrControllerDiagram::MakeVrOverlayPalette());
	DrawVrMenuText(
		"L2 / R2 CONTROLLER   A ON-FOOT / VEHICLE   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestWeaponCalibrationPage(void)
{
	using namespace VrWeaponCalibrationMenu;
	const int weaponType = OculusVR::GetQuestCalibrationWeaponType(gVrCalibrationHand);
	char weaponName[48], heading[128];
	CopyMenuText(weaponName, ARRAY_SIZE(weaponName), GetVrWeaponName(weaponType));
	static const char *groups[GROUP_COUNT] = {
		"AIM OFFSET", "AIM LOCAL ROTATION", "WEAPON OFFSET", "WEAPON LOCAL ROTATION",
		"SUPPORT GRIP OFFSET", "SUPPORT GRIP ROTATION"
	};
	snprintf(heading, sizeof(heading), "CALIBRATION - %s - %s",
		weaponName, gVrCalibrationHand == 0 ? "LEFT" : "RIGHT");
	char subtitle[112];
	snprintf(subtitle, sizeof(subtitle), "%s - EDITS AUTO-SAVE",
		gVrCalibrationGroup < 0 ? "PER-WEAPON / PER-HAND DEFAULTS" : groups[gVrCalibrationGroup]);
	BeginFullVrMenuPage(heading, subtitle);
	for(int rowIndex = 0; rowIndex < Count(gVrCalibrationGroup); ++rowIndex){
		char row[112];
		const int item = ValueItem(gVrCalibrationGroup, rowIndex);
		if(rowIndex == HAND)
			snprintf(row, sizeof(row), "EDIT HAND  < %s >", gVrCalibrationHand == 0 ? "LEFT" : "RIGHT");
		else if(rowIndex == STEP)
			snprintf(row, sizeof(row), "STEP  < %s >", gVrCalibrationTurbo ? "TURBO 10.0" : "NORMAL 0.5");
		else if(item >= 0)
			snprintf(row, sizeof(row), "%s %c  < %+.1f %s >", groups[gVrCalibrationGroup],
				'X'+rowIndex-2, (float)OculusVR::GetQuestCalibrationValue(gVrCalibrationHand, weaponType, item)/2.0f,
				IsRotation(item) ? "DEG" : "CM");
		else if(gVrCalibrationGroup >= 0)
			strcpy(row, "BACK TO WEAPON CALIBRATION");
		else if(rowIndex >= AIM_OFFSET && rowIndex <= SUPPORT_ROTATION)
			snprintf(row, sizeof(row), "%s  < OPEN >", groups[rowIndex-AIM_OFFSET]);
		else if(rowIndex == STYLE)
			snprintf(row, sizeof(row), "SUPPORT GRIP STYLE  < %s >",
				OculusVR::GetQuestCalibrationValue(gVrCalibrationHand, weaponType, 18) == 1 ? "FROM BELOW" : "MAGAZINE");
		else if(rowIndex == LASER){
			const int laser = OculusVR::GetQuestWeaponLaserOverride(weaponType);
			snprintf(row, sizeof(row), "LASER SIGHT  < %s >", laser < 0 ? "FOLLOW WEAPONS PAGE" : laser ? "ON" : "OFF");
		}else if(rowIndex == DUAL_WIELD){
			snprintf(row, sizeof(row), "DUAL WIELD  < %s >",
				OculusVR::IsQuestDualWieldEligible(weaponType) ?
					(OculusVR::IsQuestDualWieldEnabled(weaponType) ? "ON" : "OFF") : "UNAVAILABLE");
		}else if(rowIndex == SAVE_DEFAULT) strcpy(row, "SAVE AS DEFAULT");
		else if(rowIndex == RESTORE_DEFAULT) strcpy(row, "RESTORE DEFAULT");
		else if(rowIndex == COPY_HAND)
			snprintf(row, sizeof(row), "COPY VALUES TO %s HAND", gVrCalibrationHand == 0 ? "RIGHT" : "LEFT");
		else if(rowIndex == FACTORY_DEFAULT) strcpy(row, "RESTORE FACTORY VALUES");
		else strcpy(row, "BACK TO WEAPONS");
		DrawFullVrMenuRow(row, 182+rowIndex*31, 2, rowIndex == gVrCalibrationSelection);
	}
	DrawVrMenuText(gVrCalibrationNotice, VR_MENU_WIDTH/2, 672, 2, 180, 220, 145);
	DrawVrMenuText("LEFT STICK SELECT  L2 MINUS  R2 / A PLUS  Y STEP  B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHolsterPage(void)
{
	BeginFullVrMenuPage("HOLSTER LOADOUT",
		"SEVEN BODY POINTS - CENTER SELECTS GRENADE OR MOLOTOV");
	const int points = OculusVR::GetQuestHolsterPointCount();
	for(int item = 0; item <= points+2; item++){
		char row[128];
		if(item < points){
			const int slot =
				OculusVR::GetQuestHolsterPointSlot(item);
			const char *slotName = OculusVR::GetVrHolsterSlotName(slot);
			snprintf(row, sizeof(row), "%s  %c %s %c",
				OculusVR::GetQuestHolsterPointName(item),
				'<', slotName, '>');
		}else if(item == points)
			snprintf(row, sizeof(row), "FRONT GRAB DISTANCE  < %s >",
				OculusVR::GetQuestHolsterGrabDistanceName());
		else if(item == points+1)
			snprintf(row, sizeof(row), "HOLSTERED WEAPONS  < %s >",
				OculusVR::AreQuestHolsteredWeaponsVisible() ? "SHOW" : "HIDE");
		else
			strcpy(row, "BACK TO SETTINGS");
		DrawFullVrMenuRow(row, 180+item*48, 3,
			item == gVrHolsterSelection);
	}
	DrawVrMenuText(
		"HIDDEN WEAPONS CAN STILL BE GRABBED AT THEIR BODY POINTS",
		VR_MENU_WIDTH/2, 650, 2, 255, 222, 145);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestCheatPage(void)
{
	if(gVrCheatCategory < 0){
		BeginFullVrMenuPage("CHEATS", "CHOOSE A CATEGORY");
		for(int item = 0; item < VrCheatMenu::CATEGORY_COUNT+2; ++item){
			char row[96];
			if(item < VrCheatMenu::CATEGORY_COUNT)
				snprintf(row, sizeof(row), "%s  < OPEN >",
					VrCheatMenu::CategoryName(item));
			else
				snprintf(row, sizeof(row), "%s",
					item == VrCheatMenu::CATEGORY_COUNT ?
					"MISSION SELECTOR  < OPEN >" : "BACK TO SETTINGS");
			DrawFullVrMenuRow(row, 166+item*49, 2,
				item == gVrCheatCategorySelection);
		}
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK UP/DOWN SELECT   A ACTIVATE/OPEN   B BACK TO SETTINGS",
			VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
		return;
	}
	if(gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR){
		BeginFullVrMenuPage("CHEATS / VEHICLE SPAWN");
		char spawnToggle[64];
		snprintf(spawnToggle, sizeof(spawnToggle), "SPAWN INSIDE VEHICLE - %s",
			gVrSpawnInsideVehicle ? "ON" : "OFF");
		DrawFullVrMenuRow(spawnToggle, 158, 2,
			gVrCheatSelection == 0, true, !gVrSpawnInsideVehicle, gVrSpawnInsideVehicle);
		const int vehicles = SpawnVehiclePageSize();
		for(int row = 0; row < vehicles; ++row){
			const char *name = GetVrVehicleModelName(GetVrSpawnVehicleModel(gVrSpawnVehiclePage*VR_SPAWN_VEHICLES_PER_PAGE+row));
			DrawFullVrMenuRow(name, 195+row*37, 2, gVrCheatSelection == row+1);
		}
		char page[48];
		snprintf(page, sizeof(page), "PAGE %d OF %d", gVrSpawnVehiclePage+1, SpawnVehiclePageCount());
		DrawVrMenuText(page, VR_MENU_WIDTH/2, 680, 2, 240, 178, 48);
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK SELECT   LEFT/RIGHT PAGE   A SPAWN/TOGGLE   B BACK",
			VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
		return;
	}
	char heading[96];
	snprintf(heading, sizeof(heading), "CHEATS / %s",
		VrCheatMenu::CategoryName(gVrCheatCategory));
	BeginFullVrMenuPage(heading,
		gVrCheatCategory == VrCheatMenu::GENERAL ? "FLIGHT: STICK MOVE / A UP / B DOWN / R2 BOOST" : nullptr);
	const int cheatCount = VrCheatMenu::Count(gVrCheatCategory,
		GetVrCheatCount());
	const int count = gVrCheatCategory == VrCheatMenu::WEAPONS ?
		1+VrCheatWeapons::Count() : cheatCount;
	const int first = count > 0 ?
		(gVrCheatSelection/VR_CHEAT_ITEMS_PER_PAGE)*
			VR_CHEAT_ITEMS_PER_PAGE : 0;
	for(int row = 0;
	    row < VR_CHEAT_ITEMS_PER_PAGE && first+row < count;
	    row++){
		const int item = first+row;
		const int source = VrCheatMenu::SourceIndex(gVrCheatCategory,
			item, GetVrCheatCount());
		const char *name = gVrCheatCategory == VrCheatMenu::WEAPONS ?
			(item == 0 ? "GIVE ALL WEAPONS" : VrCheatWeapons::kWeapons[item-1].name) :
			GetVrCheatName(source);
		bool toggleEnabled = false;
		const bool isToggle = source >= 0 &&
			GetVrCheatToggleState(source, &toggleEnabled);
		char label[128];
		int nameLength = (int)strlen(name);
		// Older backend names already carry a state suffix. Render it once,
		// using the live toggle state for both old and new cheats.
		if(isToggle){
			if(nameLength >= 5 && strcmp(name+nameLength-5, " - ON") == 0)
				nameLength -= 5;
			else if(nameLength >= 6 && strcmp(name+nameLength-6, " - OFF") == 0)
				nameLength -= 6;
		}
		snprintf(label, sizeof(label), isToggle ? "%.*s - %s" : "%.*s",
			nameLength, name, toggleEnabled ? "ON" : "OFF");
		DrawFullVrMenuRow(label, (gVrCheatCategory == VrCheatMenu::GENERAL ? 178 : 158)+row*37, 2,
			item == gVrCheatSelection, true,
			isToggle && !toggleEnabled, isToggle && toggleEnabled);
	}
	char page[48];
	const int pageCount = Max(1,
		(count+VR_CHEAT_ITEMS_PER_PAGE-1)/VR_CHEAT_ITEMS_PER_PAGE);
	snprintf(page, sizeof(page), "PAGE %d OF %d",
		first/VR_CHEAT_ITEMS_PER_PAGE+1, pageCount);
	DrawVrMenuText(page, VR_MENU_WIDTH/2, 680, 2,
		240, 178, 48);
	DrawVrMenuText(
		gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK UP/DOWN SELECT   LEFT/RIGHT MODEL   A ACTIVATE   B BACK",
		VR_MENU_WIDTH/2, 718, 2,
		gVrCheatStatusFrames > 0 ? 255 : 210,
		gVrCheatStatusFrames > 0 ? 220 : 190,
		gVrCheatStatusFrames > 0 ? 80 : 145);
}

static void
DrawQuestMissionPage(void)
{
	if(gVrMissionCategory < 0){
		BeginFullVrMenuPage("CHEATS / MISSIONS",
			"STARTS IN THE CURRENT SAVE STATE");
		const int count = GetVrMissionCategoryCount();
		for(int item = 0; item < count; item++){
			char row[112];
			snprintf(row, sizeof(row), "%s  < OPEN >",
				GetVrMissionCategoryName(item));
			DrawFullVrMenuRow(row, 195+item*85, 3,
				item == gVrMissionCategorySelection);
		}
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"UP/DOWN SELECT   A OPEN   B BACK TO CHEATS",
			VR_MENU_WIDTH/2, 718, 2,
			gVrCheatStatusFrames > 0 ? 255 : 210,
			gVrCheatStatusFrames > 0 ? 220 : 190,
			gVrCheatStatusFrames > 0 ? 80 : 145);
		return;
	}

	BeginFullVrMenuPage("CHEATS / MISSIONS", GetVrMissionCategoryName(gVrMissionCategory));
	const int count = GetVrMissionCount(gVrMissionCategory);
	const int first = (gVrMissionSelection/VR_CHEAT_ITEMS_PER_PAGE)*
		VR_CHEAT_ITEMS_PER_PAGE;
	for(int row = 0; row < VR_CHEAT_ITEMS_PER_PAGE && first+row < count;
	    row++){
		const int item = first+row;
		DrawFullVrMenuRow(GetVrMissionName(gVrMissionCategory, item),
			180+row*34, 2, item == gVrMissionSelection);
	}
	char page[48];
	const int pageCount = Max(1,
		(count+VR_CHEAT_ITEMS_PER_PAGE-1)/VR_CHEAT_ITEMS_PER_PAGE);
	snprintf(page, sizeof(page), "PAGE %d OF %d",
		first/VR_CHEAT_ITEMS_PER_PAGE+1, pageCount);
	DrawVrMenuText(page, VR_MENU_WIDTH/2, 650, 2, 240, 178, 48);
	DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
		"A STARTS THE MISSION   B RETURNS TO CATEGORIES",
		VR_MENU_WIDTH/2, 718, 2,
		gVrCheatStatusFrames > 0 ? 255 : 210,
		gVrCheatStatusFrames > 0 ? 220 : 190,
		gVrCheatStatusFrames > 0 ? 80 : 145);
}

static void
DrawQuestAboutPage(void)
{
	BeginFullVrMenuPage(gVrWelcomeFirstRun ?
		"WELCOME TO LIBERTY CITY VR" : "ABOUT LIBERTY CITY VR",
		"VERSION " LIBERTYVR_VERSION_TEXT " " LIBERTYVR_RELEASE_STAGE " - NOT FOR SALE");
	ReleaseUpdateCheck::Snapshot updateSnapshot;
	ReleaseUpdateCheck::GetSnapshot(updateSnapshot);
	std::string updateBanner;
	if(updateSnapshot.updateAvailable && !updateSnapshot.latestVersion.empty()){
		updateBanner = "NEW RELEASE AVAILABLE: V" + updateSnapshot.latestVersion +
			" (INSTALLED: V" LIBERTYVR_VERSION_TEXT ")";
	}
	static const char *lines[] = {
		"OPEN THE VR MENU: HOLD BOTH GRIPS + MENU",
		"CHEATS: VR MENU OR BOTH GRIPS + B",
		"CHOOSE IMMERSIVE DRIVING IN VEHICLE SETTINGS",
		"CALIBRATE WEAPONS IF A MODEL OR GRIP IS MISALIGNED",
		"ASSET SOURCE SELECTS VISUALS AND AUDIO TOGETHER",
		"CLASSIC VEGETATION IS RECOMMENDED FOR QUEST PERFORMANCE",
		"MODERN VEHICLES + HIGH TRAFFIC CAN HEAVILY LOAD THE GPU",
		"AUTHORED CULLING HELPS PERFORMANCE BUT MAY SHOW RARE ARTIFACTS",
		"IF EYES DISAGREE: GRAPHICS > OCCLUSION > STEREO SAFE OR OFF",
		"PHYSICS DIRECTOR V2 IS EXPERIMENTAL",
		"IF TRAFFIC MISBEHAVES: TRAFFIC > PHYSICS DIRECTOR > ORIGINAL",
		"THE FULL CAMPAIGN IS PLAYABLE, BUT THE MOD IS STILL IN DEVELOPMENT",
		"DISCUSSION: FLAT2VR DISCORD",
		"discord.com/channels/747967102895390741/1574137259706548284",
		"PRESS ANY BUTTON TO CLOSE"
	};
	const bool hasUpdate = !updateBanner.empty();
	const int rowPitch = hasUpdate ? 29 : 32;
	int y = 170;
	if(hasUpdate){
		DrawVrMenuText(updateBanner.c_str(), VR_MENU_WIDTH/2, y, 2, 145, 235, 145);
		y += rowPitch;
		DrawVrMenuText(ReleaseUpdateCheck::kDisplayReleaseUrl, VR_MENU_WIDTH/2, y, 2, 145, 235, 145);
		y += rowPitch;
	}
	for(int index = 0; index < (int)ARRAY_SIZE(lines); index++){
		const bool warning = index >= 6 && index <= 10;
		const bool close = index == (int)ARRAY_SIZE(lines)-1;
		DrawVrMenuText(lines[index], VR_MENU_WIDTH/2, y + index * rowPitch,
			2, close ? 255 : (warning ? 255 : 240),
			close ? 205 : (warning ? 145 : 178),
			close ? 80 : (warning ? 70 : 48));
	}
}

static const char *
SpawnDenyReasonName(int reason)
{
	static const char *const names[16] = {
		"MODEL", "COORS", "DICE", "COLLIDE", "CLOSE", "LANES",
		"NOWHERE", "GROUND", "FAR", "VIEW", "APPROACH", "COPS",
		"OK", "CELL", "POOL", "DEMAND"
	};
	return reason >= 0 && reason < 16 ? names[reason] : "NONE";
}

static void
DrawCutsceneCameraAnchorCalibrationPage(void)
{
	// This is a head-locked translucent status card, not a full-screen menu:
	// keep the cutscene visible so the player can judge the anchor live.
	FillVrMenuRect(0, 0, VR_MENU_WIDTH, VR_MENU_HEIGHT, 0, 0, 0, 0);
	FillVrMenuRect(120, 28, VR_MENU_WIDTH-120, 258,
		50, 49, 65, 220);
	FillVrMenuRect(120, 28, VR_MENU_WIDTH-120, 34,
		240, 178, 48, 235);
	DrawVrMenuText("CUTSCENE CAMERA ANCHOR", VR_MENU_WIDTH/2, 48, 3,
		240, 178, 48);
	char modelName[48];
	float sideCm = 0.0f, forwardCm = 0.0f, heightCm = 0.0f;
	int modelIndex = -1;
	androidgame::VrGetCutsceneCameraAnchorCalibrationStatus(modelName,
		sizeof(modelName), &sideCm, &forwardCm, &heightCm, &modelIndex);
	char line[160];
	snprintf(line, sizeof(line), "MODEL %s  INDEX %d", modelName,
		modelIndex);
	DrawVrMenuText(line, VR_MENU_WIDTH/2, 88, 2, 240, 178, 48);
	snprintf(line, sizeof(line), "SIDE %+05.1f CM  FORWARD %+05.1f CM  HEIGHT %+05.1f CM",
		sideCm, forwardCm, heightCm);
	DrawVrMenuText(line, VR_MENU_WIDTH/2, 120, 2, 240, 178, 48);
	DrawVrMenuText("LEFT STICK X SIDE  LEFT STICK Y HEIGHT",
		VR_MENU_WIDTH/2, 158, 2, 210, 190, 145);
	DrawVrMenuText("RIGHT STICK Y FORWARD BACK",
		VR_MENU_WIDTH/2, 186, 2, 210, 190, 145);
	DrawVrMenuText("A SAVE AND EXIT   B OR L3+R3 CANCEL",
		VR_MENU_WIDTH/2, 216, 2, 255, 222, 145);
}

static void
DrawCutsceneCameraAnchorNotice(void)
{
	FillVrMenuRect(0, 0, VR_MENU_WIDTH, VR_MENU_HEIGHT, 0, 0, 0, 0);
	FillVrMenuRect(180, 48, VR_MENU_WIDTH-180, 136,
		50, 49, 65, 220);
	DrawVrMenuText(gCutsceneAnchorNotice, VR_MENU_WIDTH/2, 82, 3,
		255, 222, 145);
}

// Fills the same 1024x768 menu surface as desktop. Compact diagnostics use
// 512x64 for minimal FPS/frame time, 512x128 for the legacy FPS line,
// and 512x482 for the full profiler.
const unsigned char *
VrSimulationRecordingPixels(void)
{
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) return nil;
	char text[80];
	const bool recording = SimulationReplayRecordingText(text,sizeof(text));
	const bool playback = !recording && !gVrMenuVisible &&
		QuestProfilerGetDisplayMode() == 2 && SimulationReplayPlaybackText(text,sizeof(text));
	if(!recording && !playback) return nil;
	// Reuse the bitmap font, then retain a separate strip before the profiler
	// paints its own surface. Recording is independent of profiling; playback
	// adds one line below the minimal profiler through the same stereo-safe strip.
	static uint8 pixels[VR_DEBUG_WIDTH*64*4];
	for(int i=0;i<VR_DEBUG_WIDTH*64;++i){
		gDebugPixels[i*4+0]=5;gDebugPixels[i*4+1]=4;
		gDebugPixels[i*4+2]=12;gDebugPixels[i*4+3]=225;
	}
	if(recording){
		DrawDebugText("RECORDING",VR_DEBUG_WIDTH/2,8,3,255,170,80);
		DrawDebugText(text,VR_DEBUG_WIDTH/2,36,3,255,230,145);
	}else{
		DrawDebugText(text,VR_DEBUG_WIDTH/2,22,3,255,230,145);
	}
	memcpy(pixels,gDebugPixels,sizeof(pixels));
	return pixels;
}

static void
DrawSharedSettingsPage()
{
		switch(gVrMenuPage){
		case VR_MENU_PAGE_AUDIO:
			DrawQuestGameSettingsPage(true);
			break;
		case VR_MENU_PAGE_LANGUAGE:
			DrawQuestGameSettingsPage(false);
			break;
		case VR_MENU_PAGE_OPTIMIZATIONS:
			DrawQuestOptimizationsPage();
			break;
		case VR_MENU_PAGE_VISUALIZATION:
			DrawQuestVisualizationPage();
			break;
		case VR_MENU_PAGE_GRAPHICS:
			DrawQuestGraphicsPage();
			break;
		case VR_MENU_PAGE_LIGHTING:
			DrawQuestLightingPage();
			break;
		case VR_MENU_PAGE_WATER:
			DrawQuestWaterPage();
			break;
		case VR_MENU_PAGE_WEAPONS:
			DrawQuestWeaponsPage();
			break;
		case VR_MENU_PAGE_HUD:
			DrawQuestHudPage();
			break;
		case VR_MENU_PAGE_HUD_NOTIFICATIONS:
			DrawQuestHudNotificationsPage();
			break;
		case VR_MENU_PAGE_WRIST_RADAR:
			DrawQuestWristRadarPage();
			break;
		case VR_MENU_PAGE_TRAFFIC:
			DrawQuestTrafficPage();
			break;
		case VR_MENU_PAGE_RAGDOLL:
			DrawQuestRagdollPage();
			break;
		case VR_MENU_PAGE_DEFORMATION:
			DrawQuestDeformationPage();
			break;
		case VR_MENU_PAGE_MODEL_ASSETS:
			DrawQuestModelAssetsPage();
			break;
		case VR_MENU_PAGE_TRI_PACK:
			DrawQuestTriPackPage();
			break;
		case VR_MENU_PAGE_MIRRORS:
			DrawQuestMirrorsPage();
			break;
		case VR_MENU_PAGE_SPEEDOMETER:
			DrawQuestSpeedometerPage();
			break;
		case VR_MENU_PAGE_RADIO:
			DrawQuestRadioPage();
			break;
		case VR_MENU_PAGE_PDA:
			DrawQuestPdaPage();
			break;
		case VR_MENU_PAGE_VEHICLE:
			DrawQuestVehiclePage();
			break;
		case VR_MENU_PAGE_VEHICLE_CALIBRATION:
			DrawQuestVehicleCalibrationPage();
			break;
		case VR_MENU_PAGE_LOCOMOTION:
			DrawQuestLocomotionPage();
			break;
		case VR_MENU_PAGE_HEAD_CALIBRATION:
			DrawQuestHeadCalibrationPage();
			break;
		case VR_MENU_PAGE_CONTROLS:
			DrawQuestControlsPage();
			break;
		case VR_MENU_PAGE_CONTROLLER_DIAGRAM:
			DrawQuestControllerDiagramPage();
			break;
		case VR_MENU_PAGE_CALIBRATION:
			DrawQuestWeaponCalibrationPage();
			break;
		case VR_MENU_PAGE_HOLSTERS:
			DrawQuestHolsterPage();
			break;
		case VR_MENU_PAGE_CHEATS:
			DrawQuestCheatPage();
			break;
		case VR_MENU_PAGE_MISSIONS:
			DrawQuestMissionPage();
			break;
		case VR_MENU_PAGE_ABOUT:
			DrawQuestAboutPage();
			break;
		case VR_MENU_PAGE_SIMULATION:
			DrawQuestSimulationPage();
			break;
		default:
			DrawQuestSettingsPage();
			break;
		}
}

bool
VrCollectNativeSettings(QuestNativeSettings::Page &page)
{
	if(!gSettingsFromFrontend || !gVrMenuVisible) return false;
	NormalizeMenuSelection();
	gNativeSettingsPage = &page;
	DrawSharedSettingsPage();
	page.categories = gVrMenuPage == VR_MENU_PAGE_SETTINGS;
	if(gVrMenuPage == VR_MENU_PAGE_AUDIO) {
		page.radioStation = QuestGameSettings::RadioStation();
		page.customRadioAvailable = QuestGameSettings::CustomRadioAvailable();
	}
	gNativeSettingsPage = nil;
	return true;
}

bool
VrCollectPdaSettingsPage(QuestNativeSettings::Page &page)
{
	if(!gVrMenuVisible) return false;
	NormalizeMenuSelection();
	gNativeSettingsPage = &page;
	DrawSharedSettingsPage();
	page.categories = gVrMenuPage == VR_MENU_PAGE_SETTINGS;
	if(gVrMenuPage == VR_MENU_PAGE_AUDIO) {
		page.radioStation = QuestGameSettings::RadioStation();
		page.customRadioAvailable = QuestGameSettings::CustomRadioAvailable();
	}
	gNativeSettingsPage = nil;
	return true;
}

bool
VrIsMenuVisible(void)
{
	return gVrMenuVisible;
}

bool
VrIsMenuFromFrontend(void)
{
	return gSettingsFromFrontend;
}

bool
VrIsWelcomeFirstRunActive(void)
{
	return gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_ABOUT && gVrWelcomeFirstRun;
}

int
VrGetMenuPage(void)
{
	return gVrMenuPage;
}

void
VrSelectPdaPage(int page)
{
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION &&
	   page != VR_MENU_PAGE_VEHICLE_CALIBRATION)
		OculusVR::SetQuestVehicleCalibrationPreview(false);
	gVrMenuPage = page;
	if(gVrMenuPage == VR_MENU_PAGE_MODEL_ASSETS){
		const char *root = platform::gameDataRoot();
		gVrUpstateAvailable = !WorldSession::IsViewer() && QuestUpstate::Available(root);
		gVrUpstateRequested = gVrUpstateAvailable && QuestUpstate::Requested(root);
		gVrUpstateSaveFailed = false;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS) OpenCheatMenu();
	if(gVrMenuPage == VR_MENU_PAGE_MISSIONS) {
		gVrMissionCategory = -1;
		gVrMissionCategorySelection = 0;
		gVrMissionSelection = 0;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CALIBRATION) {
		gVrCalibrationGroup = -1;
		gVrCalibrationNotice[0] = '\0';
	}
	if(gVrMenuPage == VR_MENU_PAGE_SIMULATION) SimulationReplayMenuAction(-1, 0);
	if(gVrMenuPage == VR_MENU_PAGE_ABOUT) {
		gVrWelcomeFirstRun = false;
		gVrWelcomePending = false;
		gVrAboutDismissArmed = false;
	}
	*CurrentMenuSelection() = 0;
	NormalizeMenuSelection();
}

void
VrDispatchPdaRowAction(int visibleRowIndex, int actionMode)
{
	if(!gVrMenuVisible || visibleRowIndex < 0) return;
	const int itemCount = CurrentMenuItemCount();
	int visibleIdx = 0;
	int targetItem = -1;
	for(int item = 0; item < itemCount; ++item) {
		if(!IsMenuItemVisible(gVrMenuPage, item)) continue;
		if(visibleIdx == visibleRowIndex) {
			targetItem = item;
			break;
		}
		++visibleIdx;
	}
	if(targetItem < 0) return;
	*CurrentMenuSelection() = targetItem;
	gPdaPendingAction = true;
	gPdaPendingMode = actionMode;
}

bool
VrPdaNavigateBack(void)
{
	if(!gVrMenuVisible) return false;
	const int prevPage = gVrMenuPage;
	ReturnFromCurrentMenuPage();
	// In the tabbed LovePad UI, popping a nested sub-screen returns true.
	// Reaching the hidden flat root page means we're ready to return to Home.
	if(!gVrMenuVisible || gVrMenuPage == VR_MENU_PAGE_SETTINGS) {
		gVrMenuVisible = true;
		gVrMenuPage = prevPage;
		NormalizeMenuSelection();
		return false;
	}
	NormalizeMenuSelection();
	return true;
}

bool
VrPdaCyclePage(int direction)
{
	if(!gVrMenuVisible || direction == 0) return false;
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS &&
	   gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR) {
		const bool ok = CycleQuestCheatMenuSelection(direction);
		NormalizeMenuSelection();
		return ok;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE) {
		gVrVehicleSubpage = 1 - gVrVehicleSubpage;
		*CurrentMenuSelection() = 0;
		NormalizeMenuSelection();
		return true;
	}
	return false;
}

bool
VrPdaCanCyclePage(int *curPageOut, int *totalPagesOut)
{
	if(!gVrMenuVisible) return false;
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS &&
	   gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR) {
		const int total = SpawnVehiclePageCount();
		if(curPageOut) *curPageOut = gVrSpawnVehiclePage + 1;
		if(totalPagesOut) *totalPagesOut = total;
		return total > 1;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE) {
		if(curPageOut) *curPageOut = gVrVehicleSubpage + 1;
		if(totalPagesOut) *totalPagesOut = 2;
		return true;
	}
	return false;
}

void
VrOpenPdaMenu(void)
{
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) return;
	if(!gVrMenuVisible) {
		gVrMenuVisible = true;
		OculusVR::InvalidateQuestWeaponLaserOverrides();
		if(gVrMenuPage == VR_MENU_PAGE_SETTINGS)
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		*CurrentMenuSelection() = 0;
		NormalizeMenuSelection();
	}
}

void
VrClosePdaMenu(void)
{
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION)
		OculusVR::SetQuestVehicleCalibrationPreview(false);
	QuestRadio::CloseEditor();
	gVrMenuVisible = false;
	gPdaPendingAction = false;
	gPdaPendingMode = 0;
}

const unsigned char *
VrDebugPixels(int *width, int *height)
{
	// Frontend settings use the native game surface, never an OpenXR quad.
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) {
		*width = *height = 0;
		return nil;
	}
	const bool legacyQuadMenu = gVrMenuVisible && !QuestPda::IsActive();
	gProfilerDisplayMode = QuestProfilerGetDisplayMode();
	const bool minimalProfiler = gProfilerDisplayMode == 2;
	const bool profilerVisible = gProfilerDisplayMode != 0;
	const bool anchorCalibration =
		androidgame::VrCutsceneCameraAnchorCalibrationActive();
	const bool anchorNotice = !legacyQuadMenu && !anchorCalibration &&
		gCutsceneAnchorNotice[0] != '\0' &&
		MonotonicMilliseconds() < gCutsceneAnchorNoticeUntilMs;
	if(anchorCalibration || anchorNotice){
		*width = VR_MENU_WIDTH;
		*height = VR_MENU_HEIGHT;
		if(anchorCalibration)
			DrawCutsceneCameraAnchorCalibrationPage();
		else
			DrawCutsceneCameraAnchorNotice();
		return gVrMenuPixels;
	}
	*width = legacyQuadMenu ? VR_MENU_WIDTH : VR_DEBUG_WIDTH;
	*height = legacyQuadMenu ? VR_MENU_HEIGHT :
		(gProfilerDisplayMode == 3 ? VR_DETAILS_HEIGHT :
		 minimalProfiler ? VR_MINIMAL_HEIGHT :
		 profilerVisible ? VR_DEBUG_HEIGHT : VR_FPS_HEIGHT);
	if(!gDebugVisible && !legacyQuadMenu && !profilerVisible)
		return nil;

	if(legacyQuadMenu){
		DrawSharedSettingsPage();
		return gVrMenuPixels;
	}

	for(int pixel = 0; pixel < VR_DEBUG_WIDTH*(*height); pixel++){
		gDebugPixels[pixel*4+0] = 5; gDebugPixels[pixel*4+1] = 4;
		gDebugPixels[pixel*4+2] = 12; gDebugPixels[pixel*4+3] = 225;
	}

	char value[128];
	if(!profilerVisible){
		sprintf(value, "OPENXR FPS:%d", gDebugFps);
		DrawDebugText(value, VR_DEBUG_WIDTH/2, 10, 3,
			255, 230, 64);
		return gDebugPixels;
	}

	if(minimalProfiler){
		snprintf(value, sizeof(value), "FPS:%.1f",
			gDebugSmoothedFrameMs > 0.0f ? 1000.0f/gDebugSmoothedFrameMs : 0.0f);
		DrawDebugText(value, VR_DEBUG_WIDTH/2, 8, 3, 100, 230, 120);
		snprintf(value, sizeof(value), "FRAME:%.2f MS", gDebugSmoothedFrameMs);
		DrawDebugText(value, VR_DEBUG_WIDTH/2, 36, 3, 100, 230, 120);
		return gDebugPixels;
	}

	if(gProfilerDisplayMode == 3){
		for(int eye=0;eye<2;++eye){
			const int left=eye?320:96;
			DrawDebugText(eye?"RIGHT MAP":"LEFT MAP",left+48,4,2,140,215,255);
			int size=0;
			const unsigned char *map=QuestProfilerOcclusionMap(eye,&size);
			if(!map||size!=48){DrawDebugText("N/A",left+48,54,2,140,215,255);continue;}
			for(int row=0;row<size;++row)for(int col=0;col<size;++col){
				const unsigned char depth=map[row*size+col];
				for(int dy=0;dy<2;++dy)for(int dx=0;dx<2;++dx)
					PutDebugPixel(left+col*2+dx,22+row*2+dy,
						depth?depth/4:0,depth,depth?128+depth/2:0,255);
			}
		}
		DrawDebugText("BLACK: NO DEPTH / BRIGHT: NEARER",VR_DEBUG_WIDTH/2,123,1,140,215,255);
		const char *line = QuestProfilerRenderingDetails();
		int y = 140;
		while(*line && y+14 < *height){
			const char *end = strchr(line, '\n');
			if(!end) end = line+strlen(line);
			char row[128];
			// Wrap to the 512-pixel surface at the normal readable scale.
			const size_t length = Min((size_t)(end-line), (size_t)41);
			memcpy(row,line,length); row[length]=0;
			DrawDebugText(row,VR_DEBUG_WIDTH/2,y,2,140,215,255);
			y += 16;
			line += length;
			if(*line == '\n') ++line;
		}
		return gDebugPixels;
	}

	const QuestProfilerSnapshot perf = QuestProfilerGetSnapshot();
	sprintf(value, "FPS:%.1f FRAME:%.2f BUDGET:%.2f",
		perf.appFps > 0.0f ? perf.appFps : (float)gDebugFps,
		perf.cpuAppMs, perf.frameBudgetMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 1, 2,
		perf.cpuAppMs > perf.frameBudgetMs ? 255 : 100,
		perf.cpuAppMs > perf.frameBudgetMs ? 90 : 230, 120);
	sprintf(value, "CPU APP:%.2f MAX:%.2f STEP:%.2f",
		perf.cpuAppMs, perf.cpuAppMaxMs, perf.cpuStepMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 16, 2,
		perf.cpuAppMs > perf.frameBudgetMs ? 255 : 100,
		perf.cpuAppMs > perf.frameBudgetMs ? 90 : 230, 120);
	sprintf(value, "GAME:%.2f/%.2f RES:%.2f/%.2f STR:%.2f",
		perf.cpuGameMs, perf.cpuGameMaxMs,
		perf.cpuSimOtherMs, perf.cpuSimOtherMaxMs,
		perf.cpuStreamingMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 31, 2,
		perf.cpuGameMs > perf.frameBudgetMs ? 255 : 100,
		perf.cpuGameMs > perf.frameBudgetMs ? 90 : 230, 120);
	sprintf(value, "SCR:%.2f PRE:%.2f WRLD:%.2f POST:%.2f",
		perf.cpuScriptMs, perf.cpuPreWorldMiscMs,
		perf.cpuWorldProcessMs, perf.cpuPostWorldCameraFxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 46, 2,
		120, 210, 255);
	sprintf(value, "PED A/C/P/COL/S/X:%.2f/%.2f/%.2f/%.2f/%.2f/%.2f",
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_ANIMATION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_COLLISION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_SHIFT],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_PED]
			[QUEST_WORLD_SIM_PHASE_TRANSFORM]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 61, 2,
		120, 210, 255);
	sprintf(value, "VEH A/C/P/COL/S/X:%.2f/%.2f/%.2f/%.2f/%.2f/%.2f",
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_ANIMATION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_POSTPONED_CONTROL],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_COLLISION],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_SHIFT],
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_TRANSFORM]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 76, 2,
		120, 210, 255);
	sprintf(value, "MGR P:%.2f C:%.2f RENDER:%.2f UI:%.2f",
		perf.cpuPopulationMs, perf.cpuCarMs,
		perf.cpuWorldRenderMs, perf.cpuUiMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 91, 2,
		120, 210, 255);
	const float limitingGpuMs = perf.gpuFrameRuntime && perf.gpuVulkanValid ?
		Max(perf.gpuFrameMs, perf.gpuVulkanMs) : perf.gpuFrameMs;
	if(perf.gpuFrameRuntime && perf.gpuVulkanValid)
		sprintf(value, "GPU META:%.2f VK:%.2f LIMIT:%.2f",
			perf.gpuFrameMs, perf.gpuVulkanMs, limitingGpuMs);
	else if(perf.gpuFrameValid)
		sprintf(value, "GPU:%.2f [%s]", perf.gpuFrameMs,
			perf.gpuFrameRuntime ? "META" : "VK");
	else
		sprintf(value, "GPU:N/A VK:N/A");
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 106, 2,
		perf.gpuFrameValid && limitingGpuMs > perf.frameBudgetMs ? 255 : 100,
		perf.gpuFrameValid && limitingGpuMs > perf.frameBudgetMs ? 90 : 210, 255);

	// The local APP bracket includes beginFrame's previous-GPU fence wait.
	// Do not call that a CPU bottleneck when META is unavailable; CPU STEP is
	// the wait-free game/recording workload in that fallback case.
	const float cpuMs = perf.cpuAppRuntime ?
		perf.cpuAppMs : perf.cpuStepMs;
	const char *bottleneck = "UNKNOWN";
	if(perf.gpuFrameValid){
		if(cpuMs < perf.frameBudgetMs*0.8f &&
		   limitingGpuMs < perf.frameBudgetMs*0.8f)
			bottleneck = "HEADROOM";
		else if(cpuMs > limitingGpuMs+0.5f)
			bottleneck = "CPU";
		else if(limitingGpuMs > cpuMs+0.5f)
			bottleneck = "GPU";
		else
			bottleneck = "BALANCED";
	}
	sprintf(value, "PART U:%.2f R:%.2f N:%d H:%d",
		perf.cpuParticleUpdateMs, perf.cpuParticleRenderMs,
		perf.particleActive, perf.heliDustActive);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 121, 2,
		180, 190, 200);
	sprintf(value, "STREAM Q:%d P:%d MEM:%llu/%lluM",
		perf.streamingRequested, perf.streamingPriority,
		(unsigned long long)(perf.streamingMemoryUsed/(1024*1024)),
		(unsigned long long)(perf.streamingMemoryAvailable/(1024*1024)));
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 136, 2,
		120, 210, 255);
	sprintf(value, "PED:%d/%.1f CAP:%d POOL:%d/%d",
		perf.ambientPeds, perf.targetAmbientPeds,
		perf.ambientPedCap, perf.pedPoolUsed, perf.pedPoolSize);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 151, 2,
		120, 210, 255);
	sprintf(value, "POOL V:%d/%d O:%d/%d E:%d/%d",
		perf.vehiclePoolUsed, perf.vehiclePoolSize,
		perf.objectPoolUsed, perf.objectPoolSize,
		perf.entryInfoPoolUsed, perf.entryInfoPoolSize);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 166, 2,
		120, 210, 255);
	sprintf(value, "CFG:%d/%d WANT:%.1f SERV:%.1f",
		perf.pedTrafficPercent, perf.carTrafficPercent,
		perf.trafficDesired, perf.trafficServed);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 181, 2,
		255, 220, 100);
	sprintf(value, "AMB:%d COP:%d PROXY:%d PEND:%d",
		perf.trafficAmbient, perf.trafficPursuit,
		perf.trafficProxies, perf.trafficPending);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 196, 2,
		255, 220, 100);
	sprintf(value, "DEB:%d STL:%d BLK:%d DIR:%.2f/%.2f",
		perf.trafficDebris, perf.trafficStalled,
		perf.trafficPoolReserveBlocks,
		perf.trafficDirectorMs, perf.trafficDirectorMaxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 211, 2,
		255, 180, 100);
	sprintf(value, "SPAWN:%d OK:%d DENY:%d TOP:%s:%d",
		perf.spawnAttemptsPerSecond, perf.spawnSuccessPerSecond,
		perf.spawnDeniedPerSecond,
		SpawnDenyReasonName(perf.spawnTopDenyReason),
		perf.spawnTopDenyCount);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 226, 2,
		perf.spawnDeniedPerSecond > perf.spawnSuccessPerSecond ? 255 : 220,
		perf.spawnDeniedPerSecond > perf.spawnSuccessPerSecond ? 90 : 180,
		120);
	sprintf(value, "JOB D:%d S:%d H:%d M:%d",
		perf.trafficJobDispatchesPerSecond,
		perf.trafficJobSkipsPerSecond,
		perf.trafficJobHitsPerSecond, perf.trafficJobMissesPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 241, 2,
		perf.trafficJobHitsPerSecond > perf.trafficJobMissesPerSecond ? 100 : 255,
		perf.trafficJobHitsPerSecond > perf.trafficJobMissesPerSecond ? 230 : 120,
		160);
	sprintf(value, "JOB W:%.2f/%.2f B:%.2f/%.2f",
		perf.trafficJobMs, perf.trafficJobMaxMs,
		perf.trafficJobBuildMs, perf.trafficJobBuildMaxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 256, 2,
		140, 215, 255);
	sprintf(value, "FLAT S/B/R:%d/%d/%d F:%d I:%d SAVE:%d",
		perf.collisionFlatScopesPerSecond,
		perf.collisionFlatBuildsPerSecond,
		perf.collisionFlatReusesPerSecond,
		perf.collisionFlatStalePerSecond+
			perf.collisionFlatOverflowsPerSecond,
		perf.collisionFlatItemsPerSecond,
		perf.collisionFlatSavedNodeVisitsPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 271, 2,
		perf.collisionFlatStalePerSecond == 0 &&
			perf.collisionFlatOverflowsPerSecond == 0 ? 100 : 255,
		perf.collisionFlatStalePerSecond == 0 &&
			perf.collisionFlatOverflowsPerSecond == 0 ? 230 : 120,
		160);
	sprintf(value, "R SKY:%.2f RD:%.2f WRLD:%.2f WTR:%.2f",
		perf.cpuRenderSkyMs, perf.cpuRenderRoadsMs,
		perf.cpuRenderWorldMs, perf.cpuRenderWaterMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 286, 2,
		140, 215, 255);
	sprintf(value, "R REF:%.2f FAD:%.2f WTH:%.2f FX:%.2f",
		perf.cpuRenderReflectionsMs, perf.cpuRenderFadingMs,
		perf.cpuRenderWeatherMs, perf.cpuRenderEffectsMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 301, 2,
		140, 215, 255);
	sprintf(value, "R OTHER:%.2f/%.2f TOTAL:%.2f/%.2f",
		perf.cpuRenderOtherMs, perf.cpuRenderOtherMaxMs,
		perf.cpuWorldRenderMs, perf.cpuWorldRenderMaxMs);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 316, 2,
		140, 215, 255);
	sprintf(value, "STATIC:%d RD:%d OCC:%d D:%d/%d/%d",
		perf.visibleBuildings, perf.visibleRoads,
		perf.activeOccluders,
		perf.renderEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
		perf.renderEntityCalls[QUEST_RENDER_ENTITY_PED],
		perf.renderEntityCalls[QUEST_RENDER_ENTITY_STATIC]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 331, 2,
		140, 215, 255);
	sprintf(value, "RFAD V:%.2f/%d P:%.2f/%d S:%.2f/%d",
		perf.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_VEHICLE],
		perf.renderFadingEntityCalls[QUEST_RENDER_ENTITY_VEHICLE],
		perf.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_PED],
		perf.renderFadingEntityCalls[QUEST_RENDER_ENTITY_PED],
		perf.cpuRenderFadingEntityMs[QUEST_RENDER_ENTITY_STATIC],
		perf.renderFadingEntityCalls[QUEST_RENDER_ENTITY_STATIC]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 346, 2,
		140, 215, 255);
	sprintf(value, "RV %.2f/%.2f/%.2f/%.2f V:%d/%d S:%d O:%d",
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_LIGHTING],
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_OCCUPANTS],
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_BODY_SUBMIT],
		perf.cpuVehicleRenderPhaseMs[QUEST_VEHICLE_RENDER_PHASE_ALPHA_ATOMICS],
		perf.vehicleVisualHighPerSecond,
		perf.vehicleVisualVloPerSecond,
		perf.vehicleVisualAtomicsSkippedPerSecond,
		perf.vehicleVisualOccupantsSkippedPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 361, 2,
		140, 215, 255);
	gQuestCpuPerformanceMode = Min(Max(xrvk::getPerformanceMode(),
		(int)QUEST_CPU_PERFORMANCE_AUTO),
		(int)QUEST_CPU_PERFORMANCE_COUNT-1);
	if(!xrvk::isPerformanceModeSupported())
		sprintf(value, "CPU PERF:%s UNSUPPORTED",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode));
	else if(xrvk::isPerformanceBoostBlocked())
		sprintf(value, "CPU PERF:%s THERMAL BLOCKED",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode));
	else if(xrvk::getActivePerformanceMode() < 0)
		sprintf(value, "CPU PERF REQ:%s ACTIVE:PENDING",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode));
	else
		sprintf(value, "CPU PERF REQ:%s ACTIVE:%s",
			QuestCpuPerformanceModeName(gQuestCpuPerformanceMode),
			QuestCpuPerformanceModeName(
				xrvk::getActivePerformanceMode()));
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 376, 2,
		180, 205, 120);
	sprintf(value, "PHY M:%d F/RD/RL/P:%d/%d/%d/%d COL:%.2f",
		perf.physicsDirectorMode, perf.physicsFull,
		perf.physicsReduced, perf.physicsRail, perf.physicsProxy,
		perf.cpuWorldEntityPhaseMs[QUEST_WORLD_ENTITY_VEHICLE]
			[QUEST_WORLD_SIM_PHASE_COLLISION]);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 391, 2,
		120, 230, 185);
	sprintf(value, "PHY C/S/K:%d/%d/%d N/P:%d/%d",
		perf.physicsCheckCollisionPerSecond,
		perf.physicsCheckSimplePerSecond,
		perf.physicsSimpleSkippedPerSecond,
		perf.physicsSectorNodesPerSecond,
		perf.physicsPairsAfterFilteringPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 406, 2,
		120, 230, 185);
	sprintf(value, "PHY CM/W/T:%d/%d/%d ST/R:%d/%d",
		perf.physicsProcessColModelsPerSecond,
		perf.physicsWheelLineTestsPerSecond,
		perf.physicsTriangleTestsPerSecond,
		perf.physicsExtraSubstepsPerSecond,
		perf.physicsRetryPassesPerSecond);
	DrawDebugText(value, VR_DEBUG_WIDTH/2, 421, 2,
		120, 230, 185);
    GpuPassProfile::Result geometrySample;
    if(rw::vulkan::getGpuPassProfile(&geometrySample) && geometrySample.status==GpuPassProfile::Complete && geometrySample.geometry){
        uint64 draws=0,triangles=0,alpha=0;
        for(unsigned pass=0;pass<DrawProfile::PassCount;++pass){
            const auto *counts=geometrySample.geometry->passes[pass];
            draws+=counts[DrawProfile::Draws];
            triangles+=counts[DrawProfile::Triangles];
            alpha+=counts[DrawProfile::Alpha];
        }
        snprintf(value,sizeof(value),"GPU DRAWS:%llu TRI:%.1fK",(unsigned long long)draws,(double)triangles/1000.0);
        DrawDebugText(value,VR_DEBUG_WIDTH/2,436,2,140,215,255);
        snprintf(value,sizeof(value),"GPU ALPHA:%llu SAMPLE:1/%u",(unsigned long long)alpha,GpuPassProfile::SampleInterval);
    }else{
        DrawDebugText("GPU GEOMETRY:N/A",VR_DEBUG_WIDTH/2,436,2,140,215,255);
        snprintf(value,sizeof(value),"WAITING FOR A COMPLETE GPU SAMPLE");
    }
    DrawDebugText(value,VR_DEBUG_WIDTH/2,451,2,140,215,255);
    DrawDebugText("DEBUG VIEWS CHANGE RENDER COST",VR_DEBUG_WIDTH/2,466,2,240,178,48);
	(void)bottleneck;
	/* LIMIT remains available in the CSV through CPU/GPU/budget columns; the
	 * compact screen spends its last lines on actionable traffic diagnostics. */
	return gDebugPixels;
}

bool
VrMenuConsumesInput(void)
{
	// Keep the service chord from leaking through as Pause when the menu is
	// opened or closed. Gameplay resumes only after Menu has been released.
	// When the in-game 3D LovePad 2001 is open, gameplay stays active and only
	// hands actively interacting with the PDA are suppressed.
	const bool modalMenu = gVrMenuVisible && (!QuestPda::IsActive() || QuestPda::IsLockModeActive());
	return modalMenu || gSettingsReleaseGate || gVrMenuShortcutDown ||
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

bool
VrHudWeaponPanelEnabled(void)
{
	LoadVrSettings();
	return gHudWeaponPanel;
}

bool
VrHudClockEnabled(void)
{
	LoadVrSettings();
	return gHudClock;
}

bool
VrHudNotificationEnabled(HudNotification notification)
{
	LoadVrSettings();
	return gHudNotifications[static_cast<int>(notification)].enabled;
}

bool
VrGameplayHudEnabled(void)
{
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
	return gQuestMovementOrientation ==
		QUEST_MOVEMENT_ORIENTATION_HEAD;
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

}

#include "RendererSettings.h"
namespace RendererSettings {
using namespace androidgame;
const Control *Controls(size_t &count) {
static const Control controls[]={
{"ColorFilter",0,1,false,[](){LoadVrSettings();return int(gViceCityColorEnabled);},[](int value){gViceCityColorEnabled=static_cast<decltype(gViceCityColorEnabled)>(value);}},
{"GenerateMipmaps",0,1,true,[](){LoadVrSettings();return int(gGenerateMipmaps);},[](int value){gGenerateMipmaps=static_cast<decltype(gGenerateMipmaps)>(value);}},
{"Ps2AlphaTest",0,1,false,[](){LoadVrSettings();return int(gPs2AlphaTest);},[](int value){gPs2AlphaTest=static_cast<decltype(gPs2AlphaTest)>(value);}},
{"LodFadeTransitions",0,1,false,[](){LoadVrSettings();return int(gLodFadeTransitions);},[](int value){gLodFadeTransitions=static_cast<decltype(gLodFadeTransitions)>(value);}},
{"WorldLodMode",0,3,false,[](){LoadVrSettings();return int(gWorldLodMode);},[](int value){gWorldLodMode=static_cast<decltype(gWorldLodMode)>(value);}},
{"AntiAliasing",0,1,false,[](){LoadVrSettings();return int(gSpatialAaMode);},[](int value){gSpatialAaMode=static_cast<decltype(gSpatialAaMode)>(value);}},
{"FxaaIntegerStencil",0,1,false,[](){LoadVrSettings();return int(gFxaaIntegerStencil);},[](int value){gFxaaIntegerStencil=static_cast<decltype(gFxaaIntegerStencil)>(value);}},
{"OpaqueOrderExperiment",0,1,false,[](){LoadVrSettings();return int(gOpaqueOrderExperiment);},[](int value){gOpaqueOrderExperiment=static_cast<decltype(gOpaqueOrderExperiment)>(value);}},
{"WorldOcclusion",0,1,false,[](){LoadVrSettings();return int(gWorldOcclusion);},[](int value){gWorldOcclusion=static_cast<decltype(gWorldOcclusion)>(value);}},
{"WorldBackface",0,1,false,[](){LoadVrSettings();return int(gWorldBackface);},[](int value){gWorldBackface=static_cast<decltype(gWorldBackface)>(value);}},
{"StaticInstances",0,1,false,[](){LoadVrSettings();return int(gStaticInstances);},[](int value){gStaticInstances=static_cast<decltype(gStaticInstances)>(value);}},
{"StaticSubmissionCache",0,1,false,[](){LoadVrSettings();return gStaticSubmissionCache;},[](int value){gStaticSubmissionCache=value;}},
{"StaticMeshCull",0,1,false,[](){LoadVrSettings();return gStaticMeshCull;},[](int value){gStaticMeshCull=value;}},
{"StaticArrayBatch",0,1,false,[](){LoadVrSettings();return gStaticArrayBatch;},[](int value){gStaticArrayBatch=value;}},
{"CrossArrayBatch",0,1,false,[](){LoadVrSettings();return gCrossArrayBatch;},[](int value){gCrossArrayBatch=value;}},
{"OpaqueMeshBatch",0,1,false,[](){LoadVrSettings();return int(gOpaqueMeshBatch);},[](int value){gOpaqueMeshBatch=static_cast<decltype(gOpaqueMeshBatch)>(value);}},
{"MaskedAlphaPassSkip",0,1,false,[](){LoadVrSettings();return int(gMaskedAlphaPassSkip);},[](int value){gMaskedAlphaPassSkip=static_cast<decltype(gMaskedAlphaPassSkip)>(value);}},
{"ClassicFoliageCutout",0,1,false,[](){LoadVrSettings();return gClassicFoliageCutout;},[](int value){gClassicFoliageCutout=value;}},
{"FoveationLevel",0,xrvk::FOVEATION_LEVEL_COUNT-1,false,[](){LoadVrSettings();return gFoveationLevel;},[](int value){gFoveationLevel=value;xrvk::setFoveationLevel(value);}},
{"SpaceWarp",0,1,false,[](){LoadVrSettings();return gSpaceWarp;},[](int value){gSpaceWarp=value!=0;if(gSpaceWarp)rw::vulkan::setDepthSamplingRequested(1);xrvk::setSpaceWarpEnabled(gSpaceWarp!=0);}},
{"EyeTrackedFoveation",0,1,false,[](){LoadVrSettings();return gEyeTrackedFoveation;},[](int value){gEyeTrackedFoveation=value!=0;xrvk::setEyeTrackedFoveationEnabled(gEyeTrackedFoveation!=0);}},
{"CompositorSharpening",0,xrvk::COMPOSITOR_SHARPENING_COUNT-1,false,[](){LoadVrSettings();return gCompositorSharpening;},[](int value){gCompositorSharpening=clamp(value,0,xrvk::COMPOSITOR_SHARPENING_COUNT-1);xrvk::setCompositorSharpeningMode(gCompositorSharpening);}},
{"CurvedTheater",0,1,false,[](){LoadVrSettings();return gCurvedTheater;},[](int value){gCurvedTheater=value!=0;xrvk::setCurvedTheaterEnabled(gCurvedTheater!=0);}},
{"VisibilityMask",0,1,false,[](){LoadVrSettings();return gVisibilityMask;},[](int value){gVisibilityMask=value!=0;xrvk::setVisibilityMaskEnabled(gVisibilityMask!=0);}},
{"DepthLayerSubmit",0,1,true,[](){LoadVrSettings();return gDepthLayerSubmit;},[](int value){gDepthLayerSubmit=value!=0;xrvk::setDepthLayerEnabled(gDepthLayerSubmit!=0);}},
{"OpaqueWorldAlphaFastPath",0,1,false,[](){LoadVrSettings();return int(gOpaqueWorldAlphaFastPath);},[](int value){gOpaqueWorldAlphaFastPath=static_cast<decltype(gOpaqueWorldAlphaFastPath)>(value);}},
{"DynamicLights",0,2,false,[](){LoadVrSettings();return int(gDynamicLights);},[](int value){gDynamicLights=static_cast<decltype(gDynamicLights)>(value);}},
{"DynamicLightIntensity",25,200,false,[](){LoadVrSettings();return int(gDynamicLightIntensity);},[](int value){gDynamicLightIntensity=static_cast<decltype(gDynamicLightIntensity)>(value);}},
{"DynamicLightGlowIntensity",25,200,false,[](){LoadVrSettings();return int(gDynamicLightGlowIntensity);},[](int value){gDynamicLightGlowIntensity=static_cast<decltype(gDynamicLightGlowIntensity)>(value);}},
{"DynamicLightMax",2,(int)rw::vulkan::MAX_POINT_LIGHTS,false,[](){LoadVrSettings();return int(gDynamicLightMax);},[](int value){gDynamicLightMax=clamp(value,2,(int)rw::vulkan::MAX_POINT_LIGHTS)&~1;}},
{"SunShadows",0,1,false,[](){LoadVrSettings();return int(gSunShadows);},[](int value){gSunShadows=value!=0?1:0;}},
{"WetRoadPuddles",0,1,false,[](){LoadVrSettings();return int(gWetRoadPuddles);},[](int value){gWetRoadPuddles=value!=0?1:0;}},
{"HdrBloom",0,1,true,[](){LoadVrSettings();return int(gHdrBloom);},[](int value){gHdrBloom=value!=0?1:0;}},
{"RcasSharpening",0,100,false,[](){LoadVrSettings();return int(gRcasSharpening);},[](int value){gRcasSharpening=clamp(value,0,100);}},
{"MaxAnisotropy",1,16,false,[](){LoadVrSettings();return int(gMaxAnisotropy);},[](int value){gMaxAnisotropy=value>=12?16:value>=6?8:value>=2?4:1;}},
{"XboxNeoEffects",0,1,false,[](){LoadVrSettings();return int(gNeoEffects);},[](int value){gNeoEffects=static_cast<decltype(gNeoEffects)>(value);}},
{"XboxNeoDroplets",0,1,false,[](){LoadVrSettings();return int(gNeoDroplets);},[](int value){gNeoDroplets=static_cast<decltype(gNeoDroplets)>(value);}},
{"CarReflections",0,1,false,[](){LoadVrSettings();return int(gCarReflections);},[](int value){gCarReflections=static_cast<decltype(gCarReflections)>(value);}},
{"CarReflectionIntensity",10,200,false,[](){LoadVrSettings();return int(gCarReflectionIntensity);},[](int value){gCarReflectionIntensity=static_cast<decltype(gCarReflectionIntensity)>(value);}},
{"CarReflectionSsr",0,150,false,[](){LoadVrSettings();return int(gCarReflectionSsr);},[](int value){gCarReflectionSsr=static_cast<decltype(gCarReflectionSsr)>(value);}},
{"CarReflectionScale",1,8,true,[](){LoadVrSettings();return int(gCarReflectionScale);},[](int value){gCarReflectionScale=static_cast<decltype(gCarReflectionScale)>(value);}},
{"CarReflectionSsrDistance",0,150,false,[](){LoadVrSettings();return int(gCarReflectionSsrDistance);},[](int value){gCarReflectionSsrDistance=static_cast<decltype(gCarReflectionSsrDistance)>(value);}},
{"ModernWater",0,1,false,[](){LoadVrSettings();return int(gModernWater);},[](int value){gModernWater=static_cast<decltype(gModernWater)>(value);}},
{"WaterWaves",0,200,false,[](){LoadVrSettings();return int(gWaterWaves);},[](int value){gWaterWaves=static_cast<decltype(gWaterWaves)>(value);}},
{"WaterSpeed",0,200,false,[](){LoadVrSettings();return int(gWaterSpeed);},[](int value){gWaterSpeed=static_cast<decltype(gWaterSpeed)>(value);}},
{"WaterDistortion",0,200,false,[](){LoadVrSettings();return int(gWaterDistortion);},[](int value){gWaterDistortion=static_cast<decltype(gWaterDistortion)>(value);}},
{"WaterReflection",0,200,false,[](){LoadVrSettings();return int(gWaterReflection);},[](int value){gWaterReflection=static_cast<decltype(gWaterReflection)>(value);}},
{"WaterSheen",0,200,false,[](){LoadVrSettings();return int(gWaterSheen);},[](int value){gWaterSheen=static_cast<decltype(gWaterSheen)>(value);}},
{"WaterGlint",0,200,false,[](){LoadVrSettings();return int(gWaterGlint);},[](int value){gWaterGlint=static_cast<decltype(gWaterGlint)>(value);}},
{"WaterSparks",0,200,false,[](){LoadVrSettings();return int(gWaterSparks);},[](int value){gWaterSparks=static_cast<decltype(gWaterSparks)>(value);}},
{"FoliageSoftness",0,3,false,[](){LoadVrSettings();return int(gFoliageSoftness);},[](int value){gFoliageSoftness=static_cast<decltype(gFoliageSoftness)>(value);}},
{"OcclusionCullingModeV2",0,3,false,[](){LoadVrSettings();return int(gOcclusionCullingMode);},[](int value){gOcclusionCullingMode=static_cast<decltype(gOcclusionCullingMode)>(value);}},
{"DistanceFog",0,1,false,[](){LoadVrSettings();return int(gDistanceFog);},[](int value){gDistanceFog=value!=0;}},
{"ShadowsEnabled",0,1,false,[](){LoadVrSettings();return CShadows::IsRenderEnabled()?1:0;},[](int value){CShadows::SetRenderEnabled(value!=0);}},
{"StickDeadzonePercent",VrStickResponse::kMinDeadzonePercent,VrStickResponse::kMaxDeadzonePercent,false,[](){LoadVrSettings();return gStickDeadzonePercent;},[](int value){gStickDeadzonePercent=clamp(value,VrStickResponse::kMinDeadzonePercent,VrStickResponse::kMaxDeadzonePercent);}},
{"StickResponseCurvePercent",VrStickResponse::kMinCurvePercent,VrStickResponse::kMaxCurvePercent,false,[](){LoadVrSettings();return gStickResponseCurvePercent;},[](int value){gStickResponseCurvePercent=clamp(value,VrStickResponse::kMinCurvePercent,VrStickResponse::kMaxCurvePercent);}},
{"SouthpawMode",0,1,false,[](){LoadVrSettings();return gSouthpawMode;},[](int value){gSouthpawMode=value!=0?1:0;}},
{"HapticStrengthPercent",0,200,false,[](){LoadVrSettings();return gHapticStrengthPercent;},[](int value){gHapticStrengthPercent=clamp(value,0,200);}},
{"DrivingGripToggle",0,1,false,[](){LoadVrSettings();return gDrivingGripToggle;},[](int value){gDrivingGripToggle=value!=0?1:0;}},
{"ForegripToggle",0,1,false,[](){LoadVrSettings();return gForegripToggle;},[](int value){gForegripToggle=value!=0?1:0;}},
{"VehicleRemapping",0,1,false,[](){LoadVrSettings();return gVehicleRemapping;},[](int value){gVehicleRemapping=value!=0?1:0;}},
{"ComfortVignette",0,1,false,[](){LoadVrSettings();return gComfortVignette;},[](int value){gComfortVignette=value!=0?1:0;}},
{"ComfortVignetteStrength",0,100,false,[](){LoadVrSettings();return gComfortVignetteStrength;},[](int value){gComfortVignetteStrength=VrComfortVignette::ClampStrengthPercent(value);}},
{"SeatedMode",0,1,false,[](){LoadVrSettings();return gSeatedMode;},[](int value){gSeatedMode=value!=0?1:0;}},
{"SeatedHeightOffsetCm",-40,60,false,[](){LoadVrSettings();return gSeatedHeightOffsetCm;},[](int value){gSeatedHeightOffsetCm=clamp(value,-40,60);}},
{"PhysicalCrouch",0,1,false,[](){LoadVrSettings();return gPhysicalCrouch;},[](int value){gPhysicalCrouch=value!=0?1:0;}},
{"VirtualStock",0,1,false,[](){LoadVrSettings();return gVirtualStock;},[](int value){gVirtualStock=value!=0?1:0;}},
{"AimSmoothing",0,1,false,[](){LoadVrSettings();return gAimSmoothing;},[](int value){gAimSmoothing=value!=0?1:0;}},
};count=sizeof(controls)/sizeof(*controls);return controls;
}
void ApplySideEffects(){
    CRenderer::SetVrOcclusionCullingMode(gOcclusionCullingMode);
    VrWorldLod::SetMode(gWorldLodMode);
    VrWorldLod::SetFadeTransitions(gLodFadeTransitions!=0);
}
}

namespace RendererSettings {
Frame ApplyFrame(bool theaterFrame){
	const bool cutsceneFrame =
		CGame::playingIntro ||
		CCutsceneMgr::IsCutsceneProcessing() ||
		CCutsceneMgr::IsRunning() ||
		TheCamera.m_WideScreenOn;
	const uint32 colourMode =
		(androidgame::VrColorFilterEnabled() &&
		 (!theaterFrame || cutsceneFrame) &&
		 TheCamera.m_BlurType != MOTION_BLUR_NONE ? 1u : 0u);
	uint32 r = (uint32)TheCamera.m_BlurRed;
	uint32 g = (uint32)TheCamera.m_BlurGreen;
	uint32 b = (uint32)TheCamera.m_BlurBlue;
	uint32 a = (uint32)TheCamera.m_motionBlur;
	switch(TheCamera.m_BlurType)
	{
	case MOTION_BLUR_SECURITY_CAM:
		r = 0; g = 255; b = 0; a = 128;
		break;
	case MOTION_BLUR_INTRO:
		r = 100; g = 220; b = 230; a = 158;
		break;
	case MOTION_BLUR_INTRO2:
		r = 80; g = 255; b = 230; a = 138;
		break;
	case MOTION_BLUR_INTRO3:
		r = 255; g = 60; b = 60; a = 200;
		break;
	case MOTION_BLUR_INTRO4:
		r = 255; g = 180; b = 180; a = 128;
		break;
	}
	rw::vulkan::setPostFx(colourMode, r, g, b, a, 1.0f);
	rw::vulkan::setSpatialAaMode((RwUInt32)androidgame::VrSpatialAaMode());
	rw::vulkan::setGenerateMipmaps(androidgame::VrGenerateMipmaps());
	rw::vulkan::setOpaqueOrderEnabled(androidgame::VrOpaqueOrderExperiment());
	rw::vulkan::setWorldOcclusionEnabled(androidgame::VrWorldOcclusion());
	rw::vulkan::setFxaaIntegerStencilEnabled(androidgame::VrFxaaIntegerStencil());
	rw::vulkan::setWorldBackfaceEnabled(androidgame::VrWorldBackface());
	rw::vulkan::setStaticInstancesEnabled(androidgame::VrStaticInstances());
	rw::vulkan::setStaticSubmissionCacheEnabled(gStaticSubmissionCache);
	rw::vulkan::setStaticMeshCullEnabled(gStaticMeshCull);
	rw::vulkan::setStaticArrayBatchEnabled(gStaticArrayBatch);
	rw::vulkan::setCrossArrayBatchEnabled(gCrossArrayBatch);
	rw::vulkan::setOpaqueMeshBatchEnabled(androidgame::VrOpaqueMeshBatch());
	rw::vulkan::setMaskedAlphaPassSkipEnabled(androidgame::VrMaskedAlphaPassSkip());
	rw::vulkan::setClassicFoliageCutoutEnabled(gClassicFoliageCutout);
	rw::vulkan::setOpaqueWorldAlphaFastPathEnabled(androidgame::VrOpaqueWorldAlphaFastPath());
	rw::vulkan::setPs2AlphaTestEnabled(androidgame::VrPs2AlphaTest());
	rw::vulkan::setRenderDiagnostics(androidgame::VrRenderDiagnostics());
	rw::vulkan::setMaskedMipBias(
		(rw::uint32)androidgame::VrFoliageSoftness());
	return {colourMode,r,g,b,a};
}
}
