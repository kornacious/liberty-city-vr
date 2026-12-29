#include "xr_session_internal.h"

#include <string.h>
#include <vector>

namespace xrvk {
namespace detail {
// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

XrAction
makeActionInSet(XrActionSet set, const char *name, const char *localised,
                XrActionType type, bool perHand)
{
	XrActionCreateInfo info = { XR_TYPE_ACTION_CREATE_INFO };
	info.actionType = type;
	strcpy(info.actionName, name);
	strcpy(info.localizedActionName, localised);
	if(perHand){
		info.countSubactionPaths = 2;
		info.subactionPaths = g.handPath;
	}
	XrAction action = XR_NULL_HANDLE;
	if(XR_FAILED(xrCreateAction(set, &info, &action)))
		LOGE("xrCreateAction failed for %s", name);
	return action;
}

static void
createGameplayActions(XrActionSet set, State::GameplayActions &a,
                      bool isVehicle)
{
	auto make = [&](const char *name, const char *label, XrActionType type, bool perHand) {
		return makeActionInSet(set, name, label, type, perHand);
	};
	if(!isVehicle){
		// Semantic On-Foot actions for clean OpenXR / SteamVR Input rebinding.
		a.thumbstick    = make("move_turn", "Move / Turn", XR_ACTION_TYPE_VECTOR2F_INPUT, true);
		a.trigger       = make("fire_attack", "Fire / Attack", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.squeeze       = make("holster_foregrip", "Holster / Foregrip Grab", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.squeezeForce  = make("holster_grab_force", "Grab Force", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.trackpad      = make("trackpad", "Trackpad", XR_ACTION_TYPE_VECTOR2F_INPUT, true);
		a.trackpadForce = make("trackpad_force", "Trackpad Force", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.trackpadTouch = make("trackpad_touch", "Trackpad Touch", XR_ACTION_TYPE_BOOLEAN_INPUT, true);
		a.thumbClick    = make("crouch_look_behind", "Crouch / Look Behind", XR_ACTION_TYPE_BOOLEAN_INPUT, true);
		a.a             = make("sprint_confirm", "Sprint / Confirm", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
		a.b             = make("reload_melee", "Reload / Melee", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
		a.x             = make("jump_pda", "Jump / PDA", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
		a.y             = make("enter_vehicle", "Enter / Exit Vehicle", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	}else{
		// Semantic Vehicle actions decoupled from on-foot bindings.
		a.thumbstick    = make("veh_steer_camera", "Steer / Turret Aim", XR_ACTION_TYPE_VECTOR2F_INPUT, true);
		a.trigger       = make("veh_accel_brake", "Accelerate / Brake", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.squeeze       = make("veh_wheel_cabin_grab", "Wheel / Cabin Grab", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.squeezeForce  = make("veh_grab_force", "Wheel Grab Force", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.trackpad      = make("veh_trackpad", "Vehicle Trackpad", XR_ACTION_TYPE_VECTOR2F_INPUT, true);
		a.trackpadForce = make("veh_trackpad_force", "Vehicle Trackpad Force", XR_ACTION_TYPE_FLOAT_INPUT, true);
		a.trackpadTouch = make("veh_trackpad_touch", "Vehicle Trackpad Touch", XR_ACTION_TYPE_BOOLEAN_INPUT, true);
		a.thumbClick    = make("veh_horn_look_back", "Horn / Look Behind", XR_ACTION_TYPE_BOOLEAN_INPUT, true);
		a.a             = make("veh_handbrake", "Handbrake / Confirm", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
		a.b             = make("veh_turret_fire", "Turret / Drive-By Fire", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
		a.x             = make("veh_radio_siren", "Radio / Siren", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
		a.y             = make("veh_exit_vehicle", "Exit Vehicle", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	}
}

bool
createActions(void)
{
	auto createSet = [&](const char *name, const char *localised, XrActionSet *out) -> bool {
		XrActionSetCreateInfo setInfo = { XR_TYPE_ACTION_SET_CREATE_INFO };
		strcpy(setInfo.actionSetName, name);
		strcpy(setInfo.localizedActionSetName, localised);
		XR_CHECK(xrCreateActionSet(g.instance, &setInfo, out), "xrCreateActionSet");
		return true;
	};
	if(!createSet("menu", "Menu & Shared", &g.actionSet)) return false;
	if(!createSet("on_foot", "On Foot", &g.onFootActionSet)) return false;
	if(!createSet("vehicle", "Vehicle", &g.vehicleActionSet)) return false;

	xrStringToPath(g.instance, "/user/hand/left", &g.handPath[0]);
	xrStringToPath(g.instance, "/user/hand/right", &g.handPath[1]);

	// Persistent menu & shared actions (always synced across every gameplay mode).
	g.gripPoseAction = makeActionInSet(g.actionSet, "grippose", "Grip Pose",
	                                   XR_ACTION_TYPE_POSE_INPUT, true);
	g.aimPoseAction = makeActionInSet(g.actionSet, "aimpose", "Aim Pose",
	                                  XR_ACTION_TYPE_POSE_INPUT, true);
	if(g.palmPoseSupported)
		g.palmPoseAction = makeActionInSet(g.actionSet, "palmpose", "Palm Pose",
		                                   XR_ACTION_TYPE_POSE_INPUT, true);
	g.menuAction = makeActionInSet(g.actionSet, "menu", "Menu",
	                               XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	g.hapticAction = makeActionInSet(g.actionSet, "haptic", "Haptic",
	                                 XR_ACTION_TYPE_VIBRATION_OUTPUT, true);
	if(g.hasFbTouchProExt){
		g.hapticTriggerAction = makeActionInSet(g.actionSet, "haptictrigger", "Trigger Haptic",
		                                        XR_ACTION_TYPE_VIBRATION_OUTPUT, true);
		g.hapticThumbAction = makeActionInSet(g.actionSet, "hapticthumb", "Thumb Haptic",
		                                      XR_ACTION_TYPE_VIBRATION_OUTPUT, true);
	}
	g.triggerTouchAction = makeActionInSet(g.actionSet, "triggertouch", "Trigger Touch",
	                                       XR_ACTION_TYPE_BOOLEAN_INPUT, true);
	g.thumbstickTouchAction = makeActionInSet(g.actionSet, "thumbsticktouch", "Thumbstick Touch",
	                                          XR_ACTION_TYPE_BOOLEAN_INPUT, true);
	g.thumbrestTouchAction = makeActionInSet(g.actionSet, "thumbresttouch", "Thumbrest Touch",
	                                         XR_ACTION_TYPE_BOOLEAN_INPUT, true);
	if(g.eyeGazeSupported){
		g.eyeGazeAction = makeActionInSet(g.actionSet, "eyegaze", "Eye Gaze Pose",
		                                  XR_ACTION_TYPE_POSE_INPUT, false);
	}

	// Independent semantic gameplay action sets so OpenXR runtimes / SteamVR Input
	// can bind On Foot and Vehicle controls separately without conflict.
	createGameplayActions(g.onFootActionSet, g.onFootActions, false);
	createGameplayActions(g.vehicleActionSet, g.vehicleActions, true);

	struct Binding { XrAction action; const char *path; };
	enum {
		CAP_NONE      = 0,
		CAP_TRIG      = 1 << 0,
		CAP_THUMB     = 1 << 1,
		CAP_THUMBREST = 1 << 2,
		CAP_TOUCH_ALL = CAP_TRIG | CAP_THUMB | CAP_THUMBREST,
		CAP_INDEX_CAP = CAP_TRIG | CAP_THUMB,
	};

	auto mirrorGameplayBinding = [&](XrAction onFootAction) -> XrAction {
		if(onFootAction == g.onFootActions.thumbstick)    return g.vehicleActions.thumbstick;
		if(onFootAction == g.onFootActions.trigger)       return g.vehicleActions.trigger;
		if(onFootAction == g.onFootActions.squeeze)       return g.vehicleActions.squeeze;
		if(onFootAction == g.onFootActions.squeezeForce)  return g.vehicleActions.squeezeForce;
		if(onFootAction == g.onFootActions.trackpad)      return g.vehicleActions.trackpad;
		if(onFootAction == g.onFootActions.trackpadForce) return g.vehicleActions.trackpadForce;
		if(onFootAction == g.onFootActions.trackpadTouch) return g.vehicleActions.trackpadTouch;
		if(onFootAction == g.onFootActions.thumbClick)    return g.vehicleActions.thumbClick;
		if(onFootAction == g.onFootActions.a)             return g.vehicleActions.a;
		if(onFootAction == g.onFootActions.b)             return g.vehicleActions.b;
		if(onFootAction == g.onFootActions.x)             return g.vehicleActions.x;
		if(onFootAction == g.onFootActions.y)             return g.vehicleActions.y;
		return XR_NULL_HANDLE;
	};

	auto suggestProfile = [&](const char *profileStr,
	                          const Binding *profileBindings,
	                          size_t count,
	                          int capFlags) -> bool {
		XrPath profile = XR_NULL_PATH;
		if(XR_FAILED(xrStringToPath(g.instance, profileStr, &profile)))
			return false;
		auto appendBinding = [&](std::vector<XrActionSuggestedBinding> &out,
		                         XrAction action, const char *pathStr) {
			if(action == XR_NULL_HANDLE || !pathStr)
				return;
			XrPath path = XR_NULL_PATH;
			if(XR_SUCCEEDED(xrStringToPath(g.instance, pathStr, &path)))
				out.push_back({ action, path });
		};
		std::vector<XrActionSuggestedBinding> base;
		base.reserve(count * 2 + 8);
		for(size_t i = 0; i < count; ++i){
			appendBinding(base, profileBindings[i].action, profileBindings[i].path);
			XrAction vehMirror = mirrorGameplayBinding(profileBindings[i].action);
			if(vehMirror != XR_NULL_HANDLE)
				appendBinding(base, vehMirror, profileBindings[i].path);
		}
		if(base.empty())
			return false;

		auto trySuggest = [&](const std::vector<XrActionSuggestedBinding> &list) -> XrResult {
			XrInteractionProfileSuggestedBinding suggestion = {
				XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
			suggestion.interactionProfile = profile;
			suggestion.countSuggestedBindings = (uint32_t)list.size();
			suggestion.suggestedBindings = list.data();
			return xrSuggestInteractionProfileBindings(g.instance, &suggestion);
		};

		auto buildWithOptional = [&](bool includePalm, bool includeCap, bool includeThumbrest) {
			std::vector<XrActionSuggestedBinding> list = base;
			if(includePalm && g.palmPoseSupported && g.palmPoseAction != XR_NULL_HANDLE){
				appendBinding(list, g.palmPoseAction, "/user/hand/left/input/palm/pose");
				appendBinding(list, g.palmPoseAction, "/user/hand/right/input/palm/pose");
			}
			if(includeCap){
				if((capFlags & CAP_TRIG) != 0){
					appendBinding(list, g.triggerTouchAction, "/user/hand/left/input/trigger/touch");
					appendBinding(list, g.triggerTouchAction, "/user/hand/right/input/trigger/touch");
				}
				if((capFlags & CAP_THUMB) != 0){
					appendBinding(list, g.thumbstickTouchAction, "/user/hand/left/input/thumbstick/touch");
					appendBinding(list, g.thumbstickTouchAction, "/user/hand/right/input/thumbstick/touch");
				}
				if(includeThumbrest && (capFlags & CAP_THUMBREST) != 0){
					appendBinding(list, g.thumbrestTouchAction, "/user/hand/left/input/thumbrest/touch");
					appendBinding(list, g.thumbrestTouchAction, "/user/hand/right/input/thumbrest/touch");
				}
			}
			return list;
		};

		// Try full optional set (palm + capacitive + thumbrest), degrading cleanly
		// if a specific profile/runtime rejects optional paths.
		std::vector<XrActionSuggestedBinding> list = buildWithOptional(true, capFlags != CAP_NONE, true);
		XrResult res = trySuggest(list);
		if(XR_FAILED(res) && (capFlags & CAP_THUMBREST) != 0){
			list = buildWithOptional(true, capFlags != CAP_NONE, false);
			res = trySuggest(list);
		}
		if(XR_FAILED(res) && g.palmPoseSupported){
			list = buildWithOptional(false, capFlags != CAP_NONE, false);
			res = trySuggest(list);
		}
		if(XR_FAILED(res) && capFlags != CAP_NONE){
			list = buildWithOptional(false, false, false);
			res = trySuggest(list);
		}
		if(XR_FAILED(res)){
			LOGW("input: profile %s rejected (%d)", profileStr, (int)res);
			return false;
		}
		LOGI("input: profile %s attached (%zu bindings)", profileStr, list.size());
		return true;
	};

	const Binding touchBindings[] = {
		{ g.gripPoseAction,           "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,           "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,            "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,            "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,             "/user/hand/left/output/haptic" },
		{ g.hapticAction,             "/user/hand/right/output/haptic" },
		{ g.onFootActions.thumbstick, "/user/hand/left/input/thumbstick" },
		{ g.onFootActions.thumbstick, "/user/hand/right/input/thumbstick" },
		{ g.onFootActions.trigger,    "/user/hand/left/input/trigger/value" },
		{ g.onFootActions.trigger,    "/user/hand/right/input/trigger/value" },
		{ g.onFootActions.squeeze,    "/user/hand/left/input/squeeze/value" },
		{ g.onFootActions.squeeze,    "/user/hand/right/input/squeeze/value" },
		{ g.onFootActions.thumbClick, "/user/hand/left/input/thumbstick/click" },
		{ g.onFootActions.thumbClick, "/user/hand/right/input/thumbstick/click" },
		{ g.onFootActions.a,          "/user/hand/right/input/a/click" },
		{ g.onFootActions.b,          "/user/hand/right/input/b/click" },
		{ g.onFootActions.x,          "/user/hand/left/input/x/click" },
		{ g.onFootActions.y,          "/user/hand/left/input/y/click" },
		{ g.menuAction,               "/user/hand/left/input/menu/click" },
	};

	const Binding indexBindings[] = {
		{ g.gripPoseAction,              "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,              "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,               "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,               "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,                "/user/hand/left/output/haptic" },
		{ g.hapticAction,                "/user/hand/right/output/haptic" },
		{ g.onFootActions.thumbstick,    "/user/hand/left/input/thumbstick" },
		{ g.onFootActions.thumbstick,    "/user/hand/right/input/thumbstick" },
		{ g.onFootActions.trigger,       "/user/hand/left/input/trigger/value" },
		{ g.onFootActions.trigger,       "/user/hand/right/input/trigger/value" },
		{ g.onFootActions.squeeze,       "/user/hand/left/input/squeeze/value" },
		{ g.onFootActions.squeeze,       "/user/hand/right/input/squeeze/value" },
		{ g.onFootActions.squeezeForce,  "/user/hand/left/input/squeeze/force" },
		{ g.onFootActions.squeezeForce,  "/user/hand/right/input/squeeze/force" },
		{ g.onFootActions.thumbClick,    "/user/hand/left/input/thumbstick/click" },
		{ g.onFootActions.thumbClick,    "/user/hand/right/input/thumbstick/click" },
		{ g.onFootActions.trackpad,      "/user/hand/left/input/trackpad" },
		{ g.onFootActions.trackpad,      "/user/hand/right/input/trackpad" },
		{ g.onFootActions.trackpadForce, "/user/hand/left/input/trackpad/force" },
		{ g.onFootActions.trackpadForce, "/user/hand/right/input/trackpad/force" },
		{ g.onFootActions.trackpadTouch, "/user/hand/left/input/trackpad/touch" },
		{ g.onFootActions.trackpadTouch, "/user/hand/right/input/trackpad/touch" },
		{ g.onFootActions.a,             "/user/hand/right/input/a/click" },
		{ g.onFootActions.b,             "/user/hand/right/input/b/click" },
		{ g.onFootActions.x,             "/user/hand/left/input/a/click" },
		{ g.onFootActions.y,             "/user/hand/left/input/b/click" },
	};

	const Binding viveBindings[] = {
		{ g.gripPoseAction,           "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,           "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,            "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,            "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,             "/user/hand/left/output/haptic" },
		{ g.hapticAction,             "/user/hand/right/output/haptic" },
		{ g.onFootActions.thumbstick, "/user/hand/left/input/trackpad" },
		{ g.onFootActions.thumbstick, "/user/hand/right/input/trackpad" },
		{ g.onFootActions.thumbClick, "/user/hand/left/input/trackpad/click" },
		{ g.onFootActions.thumbClick, "/user/hand/right/input/trackpad/click" },
		{ g.onFootActions.trigger,    "/user/hand/left/input/trigger/value" },
		{ g.onFootActions.trigger,    "/user/hand/right/input/trigger/value" },
		{ g.onFootActions.squeeze,    "/user/hand/left/input/squeeze/click" },
		{ g.onFootActions.squeeze,    "/user/hand/right/input/squeeze/click" },
		{ g.menuAction,               "/user/hand/left/input/menu/click" },
		{ g.onFootActions.b,          "/user/hand/right/input/menu/click" },
	};

	const Binding wmrBindings[] = {
		{ g.gripPoseAction,           "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,           "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,            "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,            "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,             "/user/hand/left/output/haptic" },
		{ g.hapticAction,             "/user/hand/right/output/haptic" },
		{ g.onFootActions.thumbstick, "/user/hand/left/input/thumbstick" },
		{ g.onFootActions.thumbstick, "/user/hand/right/input/thumbstick" },
		{ g.onFootActions.thumbClick, "/user/hand/left/input/thumbstick/click" },
		{ g.onFootActions.thumbClick, "/user/hand/right/input/thumbstick/click" },
		{ g.onFootActions.trackpad,   "/user/hand/left/input/trackpad" },
		{ g.onFootActions.trackpad,   "/user/hand/right/input/trackpad" },
		{ g.onFootActions.trigger,    "/user/hand/left/input/trigger/value" },
		{ g.onFootActions.trigger,    "/user/hand/right/input/trigger/value" },
		{ g.onFootActions.squeeze,    "/user/hand/left/input/squeeze/click" },
		{ g.onFootActions.squeeze,    "/user/hand/right/input/squeeze/click" },
		{ g.onFootActions.a,          "/user/hand/right/input/trackpad/click" },
		{ g.onFootActions.x,          "/user/hand/left/input/trackpad/click" },
		{ g.menuAction,               "/user/hand/left/input/menu/click" },
		{ g.onFootActions.b,          "/user/hand/right/input/menu/click" },
	};

	const Binding simpleBindings[] = {
		{ g.gripPoseAction,        "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,        "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,         "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,         "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,          "/user/hand/left/output/haptic" },
		{ g.hapticAction,          "/user/hand/right/output/haptic" },
		{ g.onFootActions.trigger, "/user/hand/left/input/select/click" },
		{ g.onFootActions.trigger, "/user/hand/right/input/select/click" },
		{ g.menuAction,            "/user/hand/left/input/menu/click" },
	};

	int acceptedProfiles = 0;
	if(suggestProfile("/interaction_profiles/oculus/touch_controller",
	                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0]), CAP_TOUCH_ALL))
		acceptedProfiles++;
	if(suggestProfile("/interaction_profiles/valve/index_controller",
	                  indexBindings, sizeof(indexBindings)/sizeof(indexBindings[0]), CAP_INDEX_CAP))
		acceptedProfiles++;
	if(g.hasBdControllerExt){
		if(suggestProfile("/interaction_profiles/bytedance/pico4_controller",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0]), CAP_TOUCH_ALL))
			acceptedProfiles++;
		if(suggestProfile("/interaction_profiles/bytedance/pico_neo3_controller",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0]), CAP_TOUCH_ALL))
			acceptedProfiles++;
	}
	if(g.hasMetaTouchPlusExt){
		if(suggestProfile("/interaction_profiles/meta/touch_controller_plus",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0]), CAP_TOUCH_ALL))
			acceptedProfiles++;
	}
	if(g.hasFbTouchProExt){
		const Binding touchProBindings[] = {
			{ g.gripPoseAction,           "/user/hand/left/input/grip/pose" },
			{ g.gripPoseAction,           "/user/hand/right/input/grip/pose" },
			{ g.aimPoseAction,            "/user/hand/left/input/aim/pose" },
			{ g.aimPoseAction,            "/user/hand/right/input/aim/pose" },
			{ g.hapticAction,             "/user/hand/left/output/haptic" },
			{ g.hapticAction,             "/user/hand/right/output/haptic" },
			{ g.hapticTriggerAction,      "/user/hand/left/output/haptic_trigger_fb" },
			{ g.hapticTriggerAction,      "/user/hand/right/output/haptic_trigger_fb" },
			{ g.hapticThumbAction,        "/user/hand/left/output/haptic_thumb_fb" },
			{ g.hapticThumbAction,        "/user/hand/right/output/haptic_thumb_fb" },
			{ g.onFootActions.thumbstick, "/user/hand/left/input/thumbstick" },
			{ g.onFootActions.thumbstick, "/user/hand/right/input/thumbstick" },
			{ g.onFootActions.trigger,    "/user/hand/left/input/trigger/value" },
			{ g.onFootActions.trigger,    "/user/hand/right/input/trigger/value" },
			{ g.onFootActions.squeeze,    "/user/hand/left/input/squeeze/value" },
			{ g.onFootActions.squeeze,    "/user/hand/right/input/squeeze/value" },
			{ g.onFootActions.thumbClick, "/user/hand/left/input/thumbstick/click" },
			{ g.onFootActions.thumbClick, "/user/hand/right/input/thumbstick/click" },
			{ g.onFootActions.a,          "/user/hand/right/input/a/click" },
			{ g.onFootActions.b,          "/user/hand/right/input/b/click" },
			{ g.onFootActions.x,          "/user/hand/left/input/x/click" },
			{ g.onFootActions.y,          "/user/hand/left/input/y/click" },
			{ g.menuAction,               "/user/hand/left/input/menu/click" },
		};
		if(suggestProfile("/interaction_profiles/facebook/touch_controller_pro",
		                  touchProBindings, sizeof(touchProBindings)/sizeof(touchProBindings[0]), CAP_TOUCH_ALL))
			acceptedProfiles++;
	}
	if(g.hasHpMixedRealityExt){
		if(suggestProfile("/interaction_profiles/hp/mixed_reality_controller",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0]), CAP_NONE))
			acceptedProfiles++;
	}
	if(g.hasViveFocus3Ext){
		if(suggestProfile("/interaction_profiles/htc/vive_focus3_controller",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0]), CAP_NONE))
			acceptedProfiles++;
	}
	if(suggestProfile("/interaction_profiles/htc/vive_controller",
	                  viveBindings, sizeof(viveBindings)/sizeof(viveBindings[0]), CAP_NONE))
		acceptedProfiles++;
	if(suggestProfile("/interaction_profiles/microsoft/motion_controller",
	                  wmrBindings, sizeof(wmrBindings)/sizeof(wmrBindings[0]), CAP_NONE))
		acceptedProfiles++;
	const Binding genericBindings[] = {
		{ g.gripPoseAction,           "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,           "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,            "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,            "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,             "/user/hand/left/output/haptic" },
		{ g.hapticAction,             "/user/hand/right/output/haptic" },
		{ g.onFootActions.thumbstick, "/user/hand/left/input/thumbstick" },
		{ g.onFootActions.thumbstick, "/user/hand/right/input/thumbstick" },
		{ g.onFootActions.trigger,    "/user/hand/left/input/trigger/value" },
		{ g.onFootActions.trigger,    "/user/hand/right/input/trigger/value" },
		{ g.onFootActions.squeeze,    "/user/hand/left/input/squeeze/value" },
		{ g.onFootActions.squeeze,    "/user/hand/right/input/squeeze/value" },
		{ g.onFootActions.thumbClick, "/user/hand/left/input/thumbstick/click" },
		{ g.onFootActions.thumbClick, "/user/hand/right/input/thumbstick/click" },
		{ g.onFootActions.a,          "/user/hand/right/input/primary/click" },
		{ g.onFootActions.b,          "/user/hand/right/input/secondary/click" },
		{ g.onFootActions.x,          "/user/hand/left/input/primary/click" },
		{ g.onFootActions.y,          "/user/hand/left/input/secondary/click" },
	};

	if(g.hasGenericControllerExt){
		if(suggestProfile("/interaction_profiles/khr/generic_controller",
		                  genericBindings, sizeof(genericBindings)/sizeof(genericBindings[0]), CAP_NONE))
			acceptedProfiles++;
	}
	if(suggestProfile("/interaction_profiles/khr/simple_controller",
	                  simpleBindings, sizeof(simpleBindings)/sizeof(simpleBindings[0]), CAP_NONE))
		acceptedProfiles++;
	if(g.eyeGazeSupported && g.eyeGazeAction != XR_NULL_HANDLE){
		const Binding eyeGazeBindings[] = {
			{ g.eyeGazeAction, "/user/eyes_ext/input/gaze_ext/pose" },
		};
		suggestProfile("/interaction_profiles/ext/eye_gaze_interaction",
		               eyeGazeBindings, 1, CAP_NONE);
	}

	if(acceptedProfiles == 0){
		LOGE("xrSuggestInteractionProfileBindings failed for all supported profiles");
		return false;
	}

	const XrActionSet allSets[3] = { g.actionSet, g.onFootActionSet, g.vehicleActionSet };
	XrSessionActionSetsAttachInfo attachInfo = {
		XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
	attachInfo.countActionSets = 3;
	attachInfo.actionSets = allSets;
	XR_CHECK(xrAttachSessionActionSets(g.session, &attachInfo),
	         "xrAttachSessionActionSets");

	for(int hand = 0; hand < 2; hand++){
		XrActionSpaceCreateInfo spaceInfo = {
			XR_TYPE_ACTION_SPACE_CREATE_INFO };
		spaceInfo.subactionPath = g.handPath[hand];
		spaceInfo.poseInActionSpace.orientation.w = 1.0f;

		spaceInfo.action = g.gripPoseAction;
		XR_CHECK(xrCreateActionSpace(g.session, &spaceInfo,
		                            &g.gripSpace[hand]),
		         "xrCreateActionSpace(grip)");
		spaceInfo.action = g.aimPoseAction;
		XR_CHECK(xrCreateActionSpace(g.session, &spaceInfo,
		                            &g.aimSpace[hand]),
		         "xrCreateActionSpace(aim)");
		if(g.palmPoseSupported && g.palmPoseAction != XR_NULL_HANDLE){
			spaceInfo.action = g.palmPoseAction;
			if(XR_FAILED(xrCreateActionSpace(g.session, &spaceInfo,
			                                 &g.palmSpace[hand])))
				g.palmSpace[hand] = XR_NULL_HANDLE;
		}
	}
	if(g.eyeGazeSupported && g.eyeGazeAction != XR_NULL_HANDLE){
		XrActionSpaceCreateInfo gazeSpaceInfo = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
		gazeSpaceInfo.action = g.eyeGazeAction;
		gazeSpaceInfo.poseInActionSpace.orientation.w = 1.0f;
		if(XR_FAILED(xrCreateActionSpace(g.session, &gazeSpaceInfo, &g.eyeGazeSpace)))
			g.eyeGazeSpace = XR_NULL_HANDLE;
		else
			LOGI("input: XR_EXT_eye_gaze_interaction space created");
	}

	LOGI("input: %d interaction profile(s) attached (3 action sets: menu, on_foot, vehicle)",
	     acceptedProfiles);
	return true;
}

static bool
isHandOrFallbackProfilePath(const char *path, const char *systemName, bool sawFullController)
{
	if(!path || path[0] == '\0')
		return false;
	if(strstr(path, "hand_interaction") != nullptr || strstr(path, "/hand/") != nullptr)
		return true;
	if(strcmp(path, "/interaction_profiles/khr/simple_controller") == 0){
		if(sawFullController)
			return true;
		// On known motion-controller headsets & PCVR bridges (Quest, WiVRn, Monado, Pico, Vive, Index, PSVR2),
		// /interaction_profiles/khr/simple_controller is synthesized as a hand-tracking / sleeping-controller fallback.
		if(systemName && systemName[0] != '\0'){
			char lower[256] = {};
			for(size_t i = 0; i < sizeof(lower) - 1 && systemName[i]; ++i){
				char c = systemName[i];
				lower[i] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
			}
			if(strstr(lower, "quest") || strstr(lower, "oculus") || strstr(lower, "meta") ||
			   strstr(lower, "wivrn") || strstr(lower, "monado") || strstr(lower, "pico") ||
			   strstr(lower, "vive") || strstr(lower, "index") || strstr(lower, "valve") ||
			   strstr(lower, "psvr") || strstr(lower, "steamvr"))
				return true;
		}
	}
	return false;
}

void
refreshActiveInteractionProfile(void)
{
	if(g.instance == XR_NULL_HANDLE || g.session == XR_NULL_HANDLE)
		return;
	XrPath activeProfile = XR_NULL_PATH;
	for(int hand = 0; hand < 2; ++hand){
		g.handProfilePath[hand][0] = '\0';
		g.handIsHandOrSimpleFallback[hand] = false;
		if(g.handPath[hand] == XR_NULL_PATH)
			continue;
		XrInteractionProfileState state = { XR_TYPE_INTERACTION_PROFILE_STATE };
		if(XR_SUCCEEDED(xrGetCurrentInteractionProfile(g.session, g.handPath[hand], &state)) &&
		   state.interactionProfile != XR_NULL_PATH){
			if(activeProfile == XR_NULL_PATH)
				activeProfile = state.interactionProfile;
			uint32_t hlen = 0;
			if(XR_SUCCEEDED(xrPathToString(g.instance, state.interactionProfile,
			                               sizeof(g.handProfilePath[hand]), &hlen, g.handProfilePath[hand]))){
				g.handProfilePath[hand][sizeof(g.handProfilePath[hand]) - 1] = '\0';
				const bool fallbackOrHand = isHandOrFallbackProfilePath(
					g.handProfilePath[hand], g.systemName, g.sawFullControllerProfile);
				if(!fallbackOrHand)
					g.sawFullControllerProfile = true;
				g.handIsHandOrSimpleFallback[hand] = fallbackOrHand;
			}
		}
	}
	if(activeProfile == XR_NULL_PATH){
		g.activeInteractionProfilePath[0] = '\0';
		g.detectedControllerKnown = false;
		return;
	}
	uint32_t len = 0;
	char buf[256] = {};
	if(XR_SUCCEEDED(xrPathToString(g.instance, activeProfile, sizeof(buf), &len, buf))){
		strncpy(g.activeInteractionProfilePath, buf, sizeof(g.activeInteractionProfilePath) - 1);
		g.activeInteractionProfilePath[sizeof(g.activeInteractionProfilePath) - 1] = '\0';
		bool known = false;
		auto ctrl = VrControllerProfiles::DetectControllerFromPath(
			g.activeInteractionProfilePath, &known);
		// SteamVR's PlayStation VR2 PC driver exposes PSVR2 Sense via the Oculus Touch
		// or KHR generic interaction profile; refine using XrSystemProperties.systemName.
		if((!known || ctrl == VrControllerProfiles::CONTROLLER_QUEST_TOUCH) && g.systemName[0] != '\0'){
			bool sysKnown = false;
			const auto sysCtrl = VrControllerProfiles::DetectControllerFromSystemName(
				g.systemName, &sysKnown);
			if(sysKnown){
				ctrl = sysCtrl;
				known = true;
			}
		}
		g.detectedController = static_cast<int>(ctrl);
		g.detectedControllerKnown = known;
		LOGI("input: active interaction profile '%s' (system '%s') -> %s (%s, handFallback=%d/%d handTrackOptIn=%d)",
		     g.activeInteractionProfilePath,
		     g.systemName,
		     VrControllerProfiles::GetControllerDescriptor(ctrl).displayName,
		     known ? "known" : "fallback",
		     g.handIsHandOrSimpleFallback[0] ? 1 : 0,
		     g.handIsHandOrSimpleFallback[1] ? 1 : 0,
		     g.handTrackingInputEnabled ? 1 : 0);
	}
}

float
readFloat(XrAction action, int hand)
{
	if(action == XR_NULL_HANDLE)
		return 0.0f;
	XrActionStateGetInfo info = { XR_TYPE_ACTION_STATE_GET_INFO };
	info.action = action;
	info.subactionPath = g.handPath[hand];
	XrActionStateFloat state = { XR_TYPE_ACTION_STATE_FLOAT };
	if(XR_FAILED(xrGetActionStateFloat(g.session, &info, &state)) || !state.isActive)
		return 0.0f;
	return state.currentState;
}

bool
readBool(XrAction action, int hand, bool *isActiveOut = nullptr)
{
	if(isActiveOut) *isActiveOut = false;
	if(action == XR_NULL_HANDLE)
		return false;
	XrActionStateGetInfo info = { XR_TYPE_ACTION_STATE_GET_INFO };
	info.action = action;
	info.subactionPath = hand >= 0 ? g.handPath[hand] : XR_NULL_PATH;
	XrActionStateBoolean state = { XR_TYPE_ACTION_STATE_BOOLEAN };
	if(XR_FAILED(xrGetActionStateBoolean(g.session, &info, &state)) || !state.isActive)
		return false;
	if(isActiveOut) *isActiveOut = true;
	return state.currentState == XR_TRUE;
}

void
readVec2(XrAction action, int hand, float *outX, float *outY)
{
	XrActionStateGetInfo info = { XR_TYPE_ACTION_STATE_GET_INFO };
	info.action = action;
	info.subactionPath = g.handPath[hand];
	XrActionStateVector2f state = { XR_TYPE_ACTION_STATE_VECTOR2F };
	if(action == XR_NULL_HANDLE ||
	   XR_FAILED(xrGetActionStateVector2f(g.session, &info, &state)) || !state.isActive){
		*outX = *outY = 0.0f;
		return;
	}
	*outX = state.currentState.x;
	*outY = state.currentState.y;
}

void
clearInput(void)
{
	g.input = {};
	g.input.detectedController = g.detectedController;
	g.input.detectedControllerKnown = g.detectedControllerKnown;
	g.inputSynced = false;
}

void
syncInput(void)
{
	// Focus-aware system overlays can leave the session VISIBLE and rendering.
	// Never carry a held throttle, trigger or stick through a skipped/failed sync.
	clearInput();
	if(g.actionSet == XR_NULL_HANDLE || g.sessionState != XR_SESSION_STATE_FOCUSED)
		return;

	const bool useVehicleSet =
		g.inputContext == INPUT_CONTEXT_VEHICLE && g.vehicleActionSet != XR_NULL_HANDLE;
	const XrActionSet activeGameplaySet =
		useVehicleSet ? g.vehicleActionSet : g.onFootActionSet;
	const State::GameplayActions &ga =
		useVehicleSet ? g.vehicleActions : g.onFootActions;

	XrActiveActionSet active[2] = {
		{ g.actionSet, XR_NULL_PATH },
		{ activeGameplaySet, XR_NULL_PATH },
	};
	XrActionsSyncInfo syncInfo = { XR_TYPE_ACTIONS_SYNC_INFO };
	syncInfo.countActiveActionSets = activeGameplaySet != XR_NULL_HANDLE ? 2u : 1u;
	syncInfo.activeActionSets = active;
	// XR_SESSION_NOT_FOCUSED is a positive result, not XR_FAILED. It can arrive
	// before the corresponding state-change event and must also neutralize input.
	if(xrSyncActions(g.session, &syncInfo) != XR_SUCCESS)
		return;

	const bool allowHand[2] = {
		g.handTrackingInputEnabled || !g.handIsHandOrSimpleFallback[0],
		g.handTrackingInputEnabled || !g.handIsHandOrSimpleFallback[1]
	};

	if(allowHand[0]){
		readVec2(ga.thumbstick, 0, &g.input.leftStickX, &g.input.leftStickY);
		g.input.leftTrigger = readFloat(ga.trigger, 0);
		g.input.leftGrip = readFloat(ga.squeeze, 0);
		g.input.leftGripForce = readFloat(ga.squeezeForce, 0);
		readVec2(ga.trackpad, 0, &g.input.leftTrackpadX, &g.input.leftTrackpadY);
		g.input.leftTrackpadForce = readFloat(ga.trackpadForce, 0);
		g.input.leftTrackpadTouch = readBool(ga.trackpadTouch, 0);
		g.input.leftStickClick = readBool(ga.thumbClick, 0);
		g.input.x = readBool(ga.x, -1);
		g.input.y = readBool(ga.y, -1);
		g.input.menu = readBool(g.menuAction, -1);
	}
	if(allowHand[1]){
		readVec2(ga.thumbstick, 1, &g.input.rightStickX, &g.input.rightStickY);
		g.input.rightTrigger = readFloat(ga.trigger, 1);
		g.input.rightGrip = readFloat(ga.squeeze, 1);
		g.input.rightGripForce = readFloat(ga.squeezeForce, 1);
		readVec2(ga.trackpad, 1, &g.input.rightTrackpadX, &g.input.rightTrackpadY);
		g.input.rightTrackpadForce = readFloat(ga.trackpadForce, 1);
		g.input.rightTrackpadTouch = readBool(ga.trackpadTouch, 1);
		g.input.rightStickClick = readBool(ga.thumbClick, 1);
		g.input.a = readBool(ga.a, -1);
		g.input.b = readBool(ga.b, -1);
	}

	bool trigActiveL = false, trigActiveR = false;
	bool thumbActiveL = false, thumbActiveR = false;
	bool restActiveL = false, restActiveR = false;
	if(allowHand[0]){
		g.input.leftTriggerTouch = readBool(g.triggerTouchAction, 0, &trigActiveL);
		const bool stickTouchL = readBool(g.thumbstickTouchAction, 0, &thumbActiveL);
		const bool restTouchL = readBool(g.thumbrestTouchAction, 0, &restActiveL);
		g.input.leftThumbTouch = stickTouchL || restTouchL || g.input.leftTrackpadTouch || g.input.x || g.input.y;
	}
	if(allowHand[1]){
		g.input.rightTriggerTouch = readBool(g.triggerTouchAction, 1, &trigActiveR);
		const bool stickTouchR = readBool(g.thumbstickTouchAction, 1, &thumbActiveR);
		const bool restTouchR = readBool(g.thumbrestTouchAction, 1, &restActiveR);
		g.input.rightThumbTouch = stickTouchR || restTouchR || g.input.rightTrackpadTouch || g.input.a || g.input.b;
	}
	g.input.hasCapacitiveTouch = trigActiveL || trigActiveR || thumbActiveL || thumbActiveR || restActiveL || restActiveR;

	g.input.detectedController = g.detectedController;
	g.input.detectedControllerKnown = g.detectedControllerKnown;
	g.inputSynced = true;
}

void
locateTrackedPose(XrSpace actionSpace, XrSpace baseSpace, XrTime time,
                  TrackedPose *out)
{
	out->valid = false;
	if(actionSpace == XR_NULL_HANDLE || baseSpace == XR_NULL_HANDLE)
		return;

	XrSpaceLocation location = { XR_TYPE_SPACE_LOCATION };
	if(XR_FAILED(xrLocateSpace(actionSpace, baseSpace, time, &location)))
		return;
	const XrSpaceLocationFlags required =
		XR_SPACE_LOCATION_POSITION_VALID_BIT |
		XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
	if((location.locationFlags & required) != required)
		return;
	if(!g.handTrackingInputEnabled){
		const XrSpaceLocationFlags trackedAny =
			XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
			XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
		if((location.locationFlags & trackedAny) == 0)
			return;
	}

	out->position[0] = location.pose.position.x;
	out->position[1] = location.pose.position.y;
	out->position[2] = location.pose.position.z;
	out->orientation[0] = location.pose.orientation.x;
	out->orientation[1] = location.pose.orientation.y;
	out->orientation[2] = location.pose.orientation.z;
	out->orientation[3] = location.pose.orientation.w;
	out->valid = true;
}

bool
isPoseActionActive(XrAction action, int hand)
{
	if(action == XR_NULL_HANDLE || g.session == XR_NULL_HANDLE)
		return false;

	XrActionStateGetInfo getInfo = { XR_TYPE_ACTION_STATE_GET_INFO };
	getInfo.action = action;
	getInfo.subactionPath = g.handPath[hand];
	XrActionStatePose state = { XR_TYPE_ACTION_STATE_POSE };
	return XR_SUCCEEDED(xrGetActionStatePose(g.session, &getInfo, &state)) &&
	       state.isActive == XR_TRUE;
}

void
locateControllerPoses(XrSpace baseSpace, XrTime time)
{
	if(!g.inputSynced || g.sessionState != XR_SESSION_STATE_FOCUSED){
		clearInput();
		return;
	}
	for(int hand = 0; hand < 2; hand++){
		if(!g.handTrackingInputEnabled && g.handIsHandOrSimpleFallback[hand]){
			g.input.gripPose[hand].valid = false;
			g.input.aimPose[hand].valid = false;
			g.input.palmPose[hand].valid = false;
			continue;
		}
		if(isPoseActionActive(g.gripPoseAction, hand))
			locateTrackedPose(g.gripSpace[hand], baseSpace, time,
			                 &g.input.gripPose[hand]);
		else
			g.input.gripPose[hand].valid = false;

		if(isPoseActionActive(g.aimPoseAction, hand))
			locateTrackedPose(g.aimSpace[hand], baseSpace, time,
			                 &g.input.aimPose[hand]);
		else
			g.input.aimPose[hand].valid = false;

		if(g.palmSpace[hand] != XR_NULL_HANDLE &&
		   isPoseActionActive(g.palmPoseAction, hand))
			locateTrackedPose(g.palmSpace[hand], baseSpace, time,
			                 &g.input.palmPose[hand]);
		else
			g.input.palmPose[hand].valid = false;
	}
}

} // namespace detail
} // namespace xrvk
