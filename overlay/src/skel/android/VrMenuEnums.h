#pragma once
#ifndef LIBERTYVR_VR_MENU_ENUMS_H
#define LIBERTYVR_VR_MENU_ENUMS_H

// Pure VR menu item enums, wrist-panel layout tables, and small label helpers.
// Kept free of heavy engine/Vulkan/OpenXR headers so menu enum edits stay fast.
#include "QuestHudNotifications.h"
#include "vulkan/DebugVisualization.h"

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
inline constexpr const char *kWristContextKey[WRIST_CONTEXT_COUNT] = {
	"", "Car", "Bike"
};
inline constexpr const char *kWristContextName[WRIST_CONTEXT_COUNT] = {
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
inline constexpr WristPlacement kWristDefault[WRIST_PANEL_COUNT][WRIST_SIDE_COUNT] = {
	{	// minimap, outer then inner
		{  20, -52, -30,  50, -900,  1200,  60 },
		{  25, -55, -35,  50, -900,  -540,  60 }
	},
	{	// status readout
		{  25, -55, -30,  30, -900, -1520,  85 },
		{  30, -58, -30,  30, -900,  -130,  85 }
	},
	{	// watch, worn on the outside of the wrist
		{  20, -52, -35, -50, -900, -1630,  90 },
		{  25, -55, -35,  50, -900,  -540,  90 }
	},
	{	// ammo, sitting behind the weapon along the barrel
		{   0, -45, -25,   0, -900,     0,  70 },
		{   0, -45, -25,   0, -900,     0,  70 }
	}
};
// Driving places the panels on the vehicle instead of the arms, so the two
// vehicle contexts ship their own dashboard layout rather than inheriting a
// placement authored for a wrist. Only along/across/lift and size are read
// there: a dashboard does not carry the wrist rotations.
inline constexpr WristPlacement kVehicleHudDefault[2][WRIST_PANEL_COUNT] = {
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
// Raised when the shipped on-foot wrist panel defaults are updated to clear
// hand/sleeve clipping, migrating existing configs automatically once.
enum { WRIST_HUD_LAYOUT_VERSION = 1 };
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
inline constexpr const char *kWristPanelKey[WRIST_PANEL_COUNT] = {
	"", "Status", "Clock", "Ammo"
};
// Weapon icon, ammo counter and clock. Part of the classic interface, which is
// what a new player gets: the immersive layout is what switches them off.
inline constexpr int kHudNotificationCount = static_cast<int>(androidgame::HudNotification::Count);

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
	VR_LIGHTING_WORLD_SHADOWS,
	VR_LIGHTING_SUN_SHADOWS,
	VR_LIGHTING_BUILDING_SHADOWS,
	VR_LIGHTING_CAR_REFLECTIONS,
	VR_LIGHTING_REFLECTION_INTENSITY,
	VR_LIGHTING_REFLECTION_SSR,
	VR_LIGHTING_SSR_DISTANCE,
	VR_LIGHTING_SSR_SCALE,
	VR_LIGHTING_WET_ROADS,
	VR_LIGHTING_HDR_BLOOM,
	VR_LIGHTING_GTAO,
	VR_LIGHTING_COLOR,
	VR_LIGHTING_FOG,
	VR_LIGHTING_PARTICLES,
	VR_LIGHTING_CLOUDS,
	VR_LIGHTING_WORLD_CLOUDS,
	VR_LIGHTING_CORONAS,
	VR_LIGHTING_WEATHER_FX,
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
	VR_TRAFFIC_POLICE_EVASION_DECAY,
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
	VR_HUD_NOTIFICATIONS,
	VR_HUD_PDA,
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


enum eVrPerformanceMenuItem {
	VR_PERF_CPU_PERFORMANCE = 0,
	VR_PERF_GPU_PERFORMANCE,
	VR_PERF_FOVEATION,
	VR_PERF_EYE_TRACKED_FOVEATION,
	VR_PERF_DYNAMIC_RESOLUTION,
	VR_PERF_SPACE_WARP,
	VR_PERF_VISIBILITY_MASK,
	VR_PERF_DEPTH_LAYER,
	VR_PERF_LATE_LATCH,
	VR_PERF_PDA_COMPOSITOR_LAYER,
	VR_PERF_BACK,
	VR_PERF_ITEM_COUNT
};

enum eVrOptimizationMenuItem {
	VR_OPT_WORLD_LOD = 0,
	VR_OPT_LOD_FADE,
	VR_OPT_OCCLUSION,
	VR_OPT_WORLD_OCCLUSION,
	VR_OPT_WORLD_BACKFACE,
	VR_OPT_STATIC_MESH_CULL,
	VR_OPT_FXAA_INTEGER,
	VR_OPT_OPAQUE_WORLD,
	VR_OPT_MASKED_ALPHA_SKIP,
	VR_OPT_CLASSIC_FOLIAGE_CUTOUT,
	VR_OPT_OPAQUE_MESH_BATCH,
	VR_OPT_STATIC_INSTANCES,
	VR_OPT_STATIC_SUBMISSION_CACHE,
	VR_OPT_STATIC_ARRAY_BATCH,
	VR_OPT_CROSS_ARRAY_BATCH,
	VR_OPT_OPAQUE_ORDER,
	VR_OPT_BACK,
	VR_OPT_ITEM_COUNT
};

enum eVrDiagnosticsMenuItem {
	VR_DIAG_PROFILER = 0,
	VR_DIAG_ACTIVE_PROFILING,
	VR_DIAG_RENDERER_LOG,
	VR_DIAG_VISUALIZATION,
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	VR_DIAG_CULL_VIZ,
	VR_DIAG_QUICK_START,
#endif
	VR_DIAG_SIMULATION,
	VR_DIAG_BACK,
	VR_DIAG_ITEM_COUNT
};

enum eVrVisualizationMenuItem {
    VR_VIZ_MESH, VR_VIZ_SHADING, VR_VIZ_BOUNDS, VR_VIZ_COLLISION, VR_VIZ_VELOCITY,
    VR_VIZ_RANGE, VR_VIZ_FIRST_LAYER, VR_VIZ_RESET=VR_VIZ_FIRST_LAYER+rw::vulkan::DebugVisualization::LayerCount,
    VR_VIZ_BACK, VR_VIZ_ITEM_COUNT
};

enum eVrGraphicsMenuItem {
	VR_GRAPHICS_RENDER_SCALE = 0,
	VR_GRAPHICS_REFRESH_RATE,
	VR_GRAPHICS_MSAA,
	VR_GRAPHICS_FXAA,
	VR_GRAPHICS_RCAS_SHARPENING,
	VR_GRAPHICS_COMPOSITOR_SHARPENING,
	VR_GRAPHICS_MAX_ANISOTROPY,
	VR_GRAPHICS_MIPMAPS,
	VR_GRAPHICS_DRAW_DISTANCE,
	VR_GRAPHICS_PS2_ALPHA,
	VR_GRAPHICS_FOLIAGE,
	VR_GRAPHICS_CURVED_THEATER,
	VR_GRAPHICS_LIGHTING,
	VR_GRAPHICS_WATER,
	VR_GRAPHICS_PERFORMANCE,
	VR_GRAPHICS_OPTIMIZATIONS,
	VR_GRAPHICS_DIAGNOSTICS,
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
	VR_WEAPONS_HAND_STYLE,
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
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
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
	VR_LOCOMOTION_TELEPORT,
	VR_LOCOMOTION_TURN_MODE,
	VR_LOCOMOTION_TURN_SENSITIVITY,
	VR_LOCOMOTION_SNAP_ANGLE,
	VR_LOCOMOTION_HEAD_BOBBING,
	VR_LOCOMOTION_KNOCKDOWN_TILT,
	VR_LOCOMOTION_FALL_VIEW,
	VR_LOCOMOTION_COMFORT_CURB_DRAG,
	VR_LOCOMOTION_CUTSCENES,
	VR_LOCOMOTION_BODY_IK,
	VR_LOCOMOTION_HAND_TRACKING,
	VR_LOCOMOTION_HEAD_CALIBRATION,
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
	QUEST_MOVEMENT_ORIENTATION_LEFT_HAND,
	QUEST_MOVEMENT_ORIENTATION_RIGHT_HAND,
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


enum {
	VR_HUD_PRESET_IMMERSIVE = 0,
	VR_HUD_PRESET_CLASSIC,
	VR_HUD_PRESET_CUSTOM
};

#endif // LIBERTYVR_VR_MENU_ENUMS_H
