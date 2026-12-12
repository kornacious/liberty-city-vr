#pragma once
#ifndef LIBERTYVR_VR_DEBUG_INTERNAL_H
#define LIBERTYVR_VR_DEBUG_INTERNAL_H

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



// Keep legacy ShowProfiler=1 as the full diagnostic view.
// A pad looks behind on R3 and crouches on L3. Both are off in VR: the view
// is the player's own head, so looking behind turns the world around him, and
// a crouch fires from the same click that recenters. CONTROLS hands back
// either one for anyone who wants it.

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




// Rebuild the reference space around the pose being held now. Physical wheel
// grabs belong to the basis being dropped, so they are released with it.

// Body IK persistence cannot depend on the process working directory:
// LoadVrSettings() may be queried before android.cpp chdir()s into gamedata.
// Stable single-frame FXAA. The stronger 3x3 experiment produced no visible
// headset improvement over this path, so do not expose duplicate choices.
// GTA III ships single-level world textures, so distant fences and
// signs are minified straight off the full-size image and crawl. The
// chain is built on a worker thread, so the only cost the player pays
// is about a third more texture memory.
// The PS2 two-pass alpha rule the desktop backends have always run: the
// solid half of a blended mesh writes depth, the faint half only blends.
// Without it the invisible border around a railing cuts its own outline
// out of the wall behind it.
// Off by default all the same: every masked mesh goes twice, and a
// street of railings, fences and foliage is most of what a GTA III
// block is made of. The fringe it removes is faint and daylight-only;
// the draws are paid everywhere. On for anyone who would rather have
// it the other way round.
// The game's point lights -- headlights, explosions, street lamps --
// evaluated per pixel against the world instead of being folded into the
// per-entity directionals the fixed function used. 0 off, 1 on, 2 adds the
// air glow that makes a source visible in the air and not only as its pool.
// Off until the player turns it on: it is new, it costs GPU on a block
// with a lamp every few metres, and off it costs nothing at all -- the
// shaders skip the block when the frame carries no lights.
// Percent scales for the light sum and the glow: neon-dense blocks like
// Ocean Drive stack several lamps over one stretch of pavement and the sum
// can read as overexposure, so the player picks the level, not the code.
// How many of the nearest lights the backend is handed. Fewer is the perf
// lever for lamp-dense streets; visually four is already hard to tell from
// eight, which is why four is the default.
// Optional directional sun shadow map, wet-road puddle reflections,
// HDR+bloom (restart-time target format), RCAS sharpening, and anisotropy.
// Reflections on vehicle env-map materials: the previous frame
// reprojected onto the bodywork, over the DFF's own streak art as a
// panorama where that lookup has no answer. The original drew these
// as a second textured pass the Vulkan backend never picked up.
// Player-tuned reflection strengths. Intensity scales the whole layer --
// at 100 some paints read glassy, lowering it is the cure. The SSR percent
// scales only the live previous-frame part, 0 leaves every car on the
// panorama; and the SSR distance draws the live part only within that many
// metres of the eye, 0 meaning no limit.
// Modern water: world-anchored ripples, Fresnel, the same previous-frame
// city reflection the cars use, and the sun's path across the ripple field.
// Off by default: measured against the frame it costs about what the
// vehicle reflection does, and everything at that price ships off.
// One integer test per water pixel until someone turns it on.
// The WATER page sliders, percent of the shader's base recipe. WAVES is the
// ripple steepness, DISTORTION how far the ripples smear the mirrored
// picture, REFLECTION the mirror itself, SHEEN the flat-sky fallback where
// the mirror has no answer, GLINT and SPARKS the sun and dynamic-light
// speculars.
// How far the finished frame is reduced before the reflection samples
// it, with 1 reading the frame itself. It changes how soft the mirrored
// street looks and how much memory the copy takes; it does not change
// the frame time, which is what it was added to test. Read by the
// backend at startup, hence the restart.
// Renderer counters in logcat. A shipped build has no business
// writing to a player log every ten seconds, so this stays off
// unless it is asked for.
// How far down the mip chain masked geometry is sampled, in half
// levels. A leaf mask is finer than a pixel at any distance worth
// looking at, so it sparkles; nothing spatial can resolve it, and
// softening it is what a temporal filter buys on desktop.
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
// Ammo readout colour. Green by default: it has to be legible against a
// street at night and against a wall in daylight, and it must not be
// mistaken for the health or the wanted stars.
// The watch is the odd one out: both wrists already have a panel underneath,
// so it is worn where a watch is worn, on the outside of the right one.
// The map on the left, the readout and the watch on the right.
// One switch for all four: they are one interface worn in pieces, and
// half of it fading is not a HUD. It comes with IMMERSIVE, which is the
// preset that puts the readouts on the arms in the first place -- an arm
// at rest carrying a lit map is the thing that preset is trying to avoid.
// The reach of that glance: nearer than this and a panel is worth
// showing, beyond it the arm is not being read.
// Driving normally hands the interface back to the head-locked plane. Immersive
// driving keeps the arms on the wheel, so the panels can stay on them there.
// False while a vehicle context is still inheriting the default one.
// Which context the calibration page is editing.
// Settings key prefixes. The map keeps the names it shipped with so an
// existing calibration is read back unchanged.
inline const char *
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
static constexpr int kHudNotificationCount = static_cast<int>(androidgame::HudNotification::Count);

// 0.4.1 PC parity: walking head bob is off by default; the anchor holds a
// stable eye height while the legs animate.
// 72 is the safe default; the Quest 3 display also offers 80/90/120 and the
// game holds 90 with headroom after the traffic director work.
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

inline int
WrapWristAngle(int angle)
{
	// Stored in tenths of a degree; retain either endpoint until crossed.
	while(angle > 1800) angle -= 3600;
	while(angle < -1800) angle += 3600;
	return angle;
}

// Which panel the calibration page is editing: the row that opened it decides.
// Verlet ragdolls for dying ambient peds; the canned death animations
// play when this is off.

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
	VR_VEHICLE_CABIN_CONTROLS,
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

inline const char *
QuestCpuPerformanceModeName(int mode)
{
	static const char *const names[QUEST_CPU_PERFORMANCE_COUNT] = {
		"AUTO", "SUSTAINED", "BOOST (TEST)"
	};
	return mode >= 0 && mode < QUEST_CPU_PERFORMANCE_COUNT ?
		names[mode] : "UNKNOWN";
}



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
extern int gDynamicLights;
extern int gDynamicLightIntensity;
extern int gDynamicLightGlowIntensity;
extern int gDynamicLightMax;
extern int gSunShadows;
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

enum {
	VR_HUD_PRESET_IMMERSIVE = 0,
	VR_HUD_PRESET_CLASSIC,
	VR_HUD_PRESET_CUSTOM
};

namespace androidgame {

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

// Menu core & visibility helpers (vrdebug.cpp)
void EnsureXboxHeadFitLoaded(void);
const char *VrPadTargetName(int target);
void FormatControllerSelectorLabel(char *out, size_t cap);
void CopyMenuText(char *destination, int capacity, const char *source);
double MonotonicMilliseconds(void);
int QuestWeaponSettingForWeaponItem(int item);
void OpenCheatMenu(void);
void ReturnFromCurrentMenuPage(void);
int SpawnVehiclePageCount(void);
int SpawnVehiclePageSize(void);
bool CycleQuestCheatMenuSelection(int direction);
int *CurrentMenuSelection(void);
int CurrentMenuItemCount(void);
bool IsSimulationReplayAvailable(void);
bool IsFrontendMenuItemVisible(int page, int item);
bool IsMenuItemVisible(int page, int item);
void NormalizeMenuSelection(void);

// Menu page drawing (VrMenuPages.cpp)
const char *SpawnDenyReasonName(int reason);
void DrawCutsceneCameraAnchorCalibrationPage(void);
void DrawCutsceneCameraAnchorNotice(void);
void DrawSharedSettingsPage(void);

} // namespace androidgame

#endif // LIBERTYVR_VR_DEBUG_INTERNAL_H
