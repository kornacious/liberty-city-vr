#include "xr_session_internal.h"

#include <string.h>
#include <vector>

namespace xrvk {
namespace detail {
// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

XrAction
makeAction(const char *name, const char *localised, XrActionType type,
           bool perHand)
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
	if(XR_FAILED(xrCreateAction(g.actionSet, &info, &action)))
		LOGE("xrCreateAction failed for %s", name);
	return action;
}

bool
createActions(void)
{
	XrActionSetCreateInfo setInfo = { XR_TYPE_ACTION_SET_CREATE_INFO };
	strcpy(setInfo.actionSetName, "gameplay");
	strcpy(setInfo.localizedActionSetName, "Gameplay");
	XR_CHECK(xrCreateActionSet(g.instance, &setInfo, &g.actionSet),
	         "xrCreateActionSet");

	xrStringToPath(g.instance, "/user/hand/left", &g.handPath[0]);
	xrStringToPath(g.instance, "/user/hand/right", &g.handPath[1]);

	g.thumbstickAction = makeAction("thumbstick", "Thumbstick",
	                                XR_ACTION_TYPE_VECTOR2F_INPUT, true);
	g.gripPoseAction = makeAction("grippose", "Grip Pose",
	                              XR_ACTION_TYPE_POSE_INPUT, true);
	g.aimPoseAction = makeAction("aimpose", "Aim Pose",
	                             XR_ACTION_TYPE_POSE_INPUT, true);
	if(g.palmPoseSupported)
		g.palmPoseAction = makeAction("palmpose", "Palm Pose",
		                              XR_ACTION_TYPE_POSE_INPUT, true);
	g.triggerAction = makeAction("trigger", "Trigger",
	                             XR_ACTION_TYPE_FLOAT_INPUT, true);
	g.squeezeAction = makeAction("squeeze", "Grip",
	                             XR_ACTION_TYPE_FLOAT_INPUT, true);
	g.squeezeForceAction = makeAction("squeezeforce", "Grip Force",
	                                  XR_ACTION_TYPE_FLOAT_INPUT, true);
	g.trackpadAction = makeAction("trackpad", "Trackpad",
	                              XR_ACTION_TYPE_VECTOR2F_INPUT, true);
	g.trackpadForceAction = makeAction("trackpadforce", "Trackpad Force",
	                                   XR_ACTION_TYPE_FLOAT_INPUT, true);
	g.trackpadTouchAction = makeAction("trackpadtouch", "Trackpad Touch",
	                                   XR_ACTION_TYPE_BOOLEAN_INPUT, true);
	g.thumbClickAction = makeAction("thumbclick", "Thumbstick Click",
	                                XR_ACTION_TYPE_BOOLEAN_INPUT, true);
	g.aAction = makeAction("abutton", "A", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	g.bAction = makeAction("bbutton", "B", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	g.xAction = makeAction("xbutton", "X", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	g.yAction = makeAction("ybutton", "Y", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	g.menuAction = makeAction("menu", "Menu", XR_ACTION_TYPE_BOOLEAN_INPUT, false);
	g.hapticAction = makeAction("haptic", "Haptic",
	                            XR_ACTION_TYPE_VIBRATION_OUTPUT, true);
	if(g.hasFbTouchProExt){
		g.hapticTriggerAction = makeAction("haptictrigger", "Trigger Haptic",
		                                   XR_ACTION_TYPE_VIBRATION_OUTPUT, true);
		g.hapticThumbAction = makeAction("hapticthumb", "Thumb Haptic",
		                                 XR_ACTION_TYPE_VIBRATION_OUTPUT, true);
	}

	struct Binding { XrAction action; const char *path; };
	auto suggestProfile = [&](const char *profileStr,
	                          const Binding *profileBindings,
	                          size_t count) -> bool {
		XrPath profile = XR_NULL_PATH;
		if(XR_FAILED(xrStringToPath(g.instance, profileStr, &profile)))
			return false;
		std::vector<XrActionSuggestedBinding> suggested;
		suggested.reserve(count + 2);
		for(size_t i = 0; i < count; ++i){
			if(profileBindings[i].action == XR_NULL_HANDLE)
				continue;
			XrPath path = XR_NULL_PATH;
			if(XR_FAILED(xrStringToPath(g.instance, profileBindings[i].path, &path)))
				continue;
			suggested.push_back({ profileBindings[i].action, path });
		}
		if(g.palmPoseSupported && g.palmPoseAction != XR_NULL_HANDLE){
			const char *palmPaths[2] = {
				"/user/hand/left/input/palm/pose",
				"/user/hand/right/input/palm/pose",
			};
			for(int h = 0; h < 2; ++h){
				XrPath p = XR_NULL_PATH;
				if(XR_SUCCEEDED(xrStringToPath(g.instance, palmPaths[h], &p)))
					suggested.push_back({ g.palmPoseAction, p });
			}
		}
		if(suggested.empty())
			return false;
		XrInteractionProfileSuggestedBinding suggestion = {
			XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
		suggestion.interactionProfile = profile;
		suggestion.countSuggestedBindings = (uint32_t)suggested.size();
		suggestion.suggestedBindings = suggested.data();
		XrResult res = xrSuggestInteractionProfileBindings(g.instance, &suggestion);
		if(XR_FAILED(res) && g.palmPoseSupported && g.palmPoseAction != XR_NULL_HANDLE &&
		   suggested.size() > count){
			// Some profiles or runtimes reject /input/palm/pose on legacy paths; retry without it.
			suggested.resize(count);
			suggestion.countSuggestedBindings = (uint32_t)suggested.size();
			suggestion.suggestedBindings = suggested.data();
			res = xrSuggestInteractionProfileBindings(g.instance, &suggestion);
		}
		if(XR_FAILED(res)){
			LOGW("input: profile %s rejected (%d)", profileStr, (int)res);
			return false;
		}
		LOGI("input: profile %s attached (%zu bindings)", profileStr, suggested.size());
		return true;
	};

	const Binding touchBindings[] = {
		{ g.gripPoseAction,   "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,   "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,    "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,    "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,     "/user/hand/left/output/haptic" },
		{ g.hapticAction,     "/user/hand/right/output/haptic" },
		{ g.thumbstickAction, "/user/hand/left/input/thumbstick" },
		{ g.thumbstickAction, "/user/hand/right/input/thumbstick" },
		{ g.triggerAction,    "/user/hand/left/input/trigger/value" },
		{ g.triggerAction,    "/user/hand/right/input/trigger/value" },
		{ g.squeezeAction,    "/user/hand/left/input/squeeze/value" },
		{ g.squeezeAction,    "/user/hand/right/input/squeeze/value" },
		{ g.thumbClickAction, "/user/hand/left/input/thumbstick/click" },
		{ g.thumbClickAction, "/user/hand/right/input/thumbstick/click" },
		{ g.aAction,          "/user/hand/right/input/a/click" },
		{ g.bAction,          "/user/hand/right/input/b/click" },
		{ g.xAction,          "/user/hand/left/input/x/click" },
		{ g.yAction,          "/user/hand/left/input/y/click" },
		// Only the left controller exposes a menu button; the right one's
		// system button belongs to the runtime.
		{ g.menuAction,       "/user/hand/left/input/menu/click" },
	};

	// Valve Index exposes /input/a/click and /input/b/click on BOTH hands,
	// force-sensitive squeeze/force, and capacitive trackpads (no menu/click).
	const Binding indexBindings[] = {
		{ g.gripPoseAction,      "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,      "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,       "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,       "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,        "/user/hand/left/output/haptic" },
		{ g.hapticAction,        "/user/hand/right/output/haptic" },
		{ g.thumbstickAction,    "/user/hand/left/input/thumbstick" },
		{ g.thumbstickAction,    "/user/hand/right/input/thumbstick" },
		{ g.triggerAction,       "/user/hand/left/input/trigger/value" },
		{ g.triggerAction,       "/user/hand/right/input/trigger/value" },
		{ g.squeezeAction,       "/user/hand/left/input/squeeze/value" },
		{ g.squeezeAction,       "/user/hand/right/input/squeeze/value" },
		{ g.squeezeForceAction,  "/user/hand/left/input/squeeze/force" },
		{ g.squeezeForceAction,  "/user/hand/right/input/squeeze/force" },
		{ g.thumbClickAction,    "/user/hand/left/input/thumbstick/click" },
		{ g.thumbClickAction,    "/user/hand/right/input/thumbstick/click" },
		{ g.trackpadAction,      "/user/hand/left/input/trackpad" },
		{ g.trackpadAction,      "/user/hand/right/input/trackpad" },
		{ g.trackpadForceAction, "/user/hand/left/input/trackpad/force" },
		{ g.trackpadForceAction, "/user/hand/right/input/trackpad/force" },
		{ g.trackpadTouchAction, "/user/hand/left/input/trackpad/touch" },
		{ g.trackpadTouchAction, "/user/hand/right/input/trackpad/touch" },
		{ g.aAction,             "/user/hand/right/input/a/click" },
		{ g.bAction,             "/user/hand/right/input/b/click" },
		{ g.xAction,             "/user/hand/left/input/a/click" },
		{ g.yAction,             "/user/hand/left/input/b/click" },
	};

	// HTC Vive Wand: maps trackpad to thumbstick locomotion/turning and squeeze/click to grip.
	const Binding viveBindings[] = {
		{ g.gripPoseAction,   "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,   "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,    "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,    "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,     "/user/hand/left/output/haptic" },
		{ g.hapticAction,     "/user/hand/right/output/haptic" },
		{ g.thumbstickAction, "/user/hand/left/input/trackpad" },
		{ g.thumbstickAction, "/user/hand/right/input/trackpad" },
		{ g.thumbClickAction, "/user/hand/left/input/trackpad/click" },
		{ g.thumbClickAction, "/user/hand/right/input/trackpad/click" },
		{ g.triggerAction,    "/user/hand/left/input/trigger/value" },
		{ g.triggerAction,    "/user/hand/right/input/trigger/value" },
		{ g.squeezeAction,    "/user/hand/left/input/squeeze/click" },
		{ g.squeezeAction,    "/user/hand/right/input/squeeze/click" },
		{ g.menuAction,       "/user/hand/left/input/menu/click" },
		{ g.bAction,          "/user/hand/right/input/menu/click" },
	};

	// Windows Mixed Reality motion controllers: thumbsticks + trackpad click as primary face buttons.
	const Binding wmrBindings[] = {
		{ g.gripPoseAction,   "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction,   "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,    "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,    "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,     "/user/hand/left/output/haptic" },
		{ g.hapticAction,     "/user/hand/right/output/haptic" },
		{ g.thumbstickAction, "/user/hand/left/input/thumbstick" },
		{ g.thumbstickAction, "/user/hand/right/input/thumbstick" },
		{ g.thumbClickAction, "/user/hand/left/input/thumbstick/click" },
		{ g.thumbClickAction, "/user/hand/right/input/thumbstick/click" },
		{ g.trackpadAction,   "/user/hand/left/input/trackpad" },
		{ g.trackpadAction,   "/user/hand/right/input/trackpad" },
		{ g.triggerAction,    "/user/hand/left/input/trigger/value" },
		{ g.triggerAction,    "/user/hand/right/input/trigger/value" },
		{ g.squeezeAction,    "/user/hand/left/input/squeeze/click" },
		{ g.squeezeAction,    "/user/hand/right/input/squeeze/click" },
		{ g.aAction,          "/user/hand/right/input/trackpad/click" },
		{ g.xAction,          "/user/hand/left/input/trackpad/click" },
		{ g.menuAction,       "/user/hand/left/input/menu/click" },
		{ g.bAction,          "/user/hand/right/input/menu/click" },
	};

	const Binding simpleBindings[] = {
		{ g.gripPoseAction, "/user/hand/left/input/grip/pose" },
		{ g.gripPoseAction, "/user/hand/right/input/grip/pose" },
		{ g.aimPoseAction,  "/user/hand/left/input/aim/pose" },
		{ g.aimPoseAction,  "/user/hand/right/input/aim/pose" },
		{ g.hapticAction,   "/user/hand/left/output/haptic" },
		{ g.hapticAction,   "/user/hand/right/output/haptic" },
		{ g.triggerAction,  "/user/hand/left/input/select/click" },
		{ g.triggerAction,  "/user/hand/right/input/select/click" },
		{ g.menuAction,     "/user/hand/left/input/menu/click" },
	};

	int acceptedProfiles = 0;
	if(suggestProfile("/interaction_profiles/oculus/touch_controller",
	                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0])))
		acceptedProfiles++;
	if(suggestProfile("/interaction_profiles/valve/index_controller",
	                  indexBindings, sizeof(indexBindings)/sizeof(indexBindings[0])))
		acceptedProfiles++;
	if(g.hasBdControllerExt){
		if(suggestProfile("/interaction_profiles/bytedance/pico4_controller",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0])))
			acceptedProfiles++;
		if(suggestProfile("/interaction_profiles/bytedance/pico_neo3_controller",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0])))
			acceptedProfiles++;
	}
	if(g.hasMetaTouchPlusExt){
		if(suggestProfile("/interaction_profiles/meta/touch_controller_plus",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0])))
			acceptedProfiles++;
	}
	if(g.hasFbTouchProExt){
		const Binding touchProBindings[] = {
			{ g.gripPoseAction,      "/user/hand/left/input/grip/pose" },
			{ g.gripPoseAction,      "/user/hand/right/input/grip/pose" },
			{ g.aimPoseAction,       "/user/hand/left/input/aim/pose" },
			{ g.aimPoseAction,       "/user/hand/right/input/aim/pose" },
			{ g.hapticAction,        "/user/hand/left/output/haptic" },
			{ g.hapticAction,        "/user/hand/right/output/haptic" },
			{ g.hapticTriggerAction, "/user/hand/left/output/haptic_trigger_fb" },
			{ g.hapticTriggerAction, "/user/hand/right/output/haptic_trigger_fb" },
			{ g.hapticThumbAction,   "/user/hand/left/output/haptic_thumb_fb" },
			{ g.hapticThumbAction,   "/user/hand/right/output/haptic_thumb_fb" },
			{ g.thumbstickAction,    "/user/hand/left/input/thumbstick" },
			{ g.thumbstickAction,    "/user/hand/right/input/thumbstick" },
			{ g.triggerAction,       "/user/hand/left/input/trigger/value" },
			{ g.triggerAction,       "/user/hand/right/input/trigger/value" },
			{ g.squeezeAction,       "/user/hand/left/input/squeeze/value" },
			{ g.squeezeAction,       "/user/hand/right/input/squeeze/value" },
			{ g.thumbClickAction,    "/user/hand/left/input/thumbstick/click" },
			{ g.thumbClickAction,    "/user/hand/right/input/thumbstick/click" },
			{ g.aAction,             "/user/hand/right/input/a/click" },
			{ g.bAction,             "/user/hand/right/input/b/click" },
			{ g.xAction,             "/user/hand/left/input/x/click" },
			{ g.yAction,             "/user/hand/left/input/y/click" },
			{ g.menuAction,          "/user/hand/left/input/menu/click" },
		};
		if(suggestProfile("/interaction_profiles/facebook/touch_controller_pro",
		                  touchProBindings, sizeof(touchProBindings)/sizeof(touchProBindings[0])))
			acceptedProfiles++;
	}
	if(g.hasHpMixedRealityExt){
		if(suggestProfile("/interaction_profiles/hp/mixed_reality_controller",
		                  touchBindings, sizeof(touchBindings)/sizeof(touchBindings[0])))
			acceptedProfiles++;
	}
	if(suggestProfile("/interaction_profiles/htc/vive_controller",
	                  viveBindings, sizeof(viveBindings)/sizeof(viveBindings[0])))
		acceptedProfiles++;
	if(suggestProfile("/interaction_profiles/microsoft/motion_controller",
	                  wmrBindings, sizeof(wmrBindings)/sizeof(wmrBindings[0])))
		acceptedProfiles++;
	if(suggestProfile("/interaction_profiles/khr/simple_controller",
	                  simpleBindings, sizeof(simpleBindings)/sizeof(simpleBindings[0])))
		acceptedProfiles++;

	if(acceptedProfiles == 0){
		LOGE("xrSuggestInteractionProfileBindings failed for all supported profiles");
		return false;
	}

	XrSessionActionSetsAttachInfo attachInfo = {
		XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
	attachInfo.countActionSets = 1;
	attachInfo.actionSets = &g.actionSet;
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

	LOGI("input: %d interaction profile(s) attached", acceptedProfiles);
	return true;
}

void
refreshActiveInteractionProfile(void)
{
	if(g.instance == XR_NULL_HANDLE || g.session == XR_NULL_HANDLE)
		return;
	XrInteractionProfileState state = { XR_TYPE_INTERACTION_PROFILE_STATE };
	XrPath activeProfile = XR_NULL_PATH;
	for(int hand = 0; hand < 2; ++hand){
		if(g.handPath[hand] == XR_NULL_PATH)
			continue;
		state = { XR_TYPE_INTERACTION_PROFILE_STATE };
		if(XR_SUCCEEDED(xrGetCurrentInteractionProfile(g.session, g.handPath[hand], &state)) &&
		   state.interactionProfile != XR_NULL_PATH){
			activeProfile = state.interactionProfile;
			break;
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
		const auto ctrl = VrControllerProfiles::DetectControllerFromPath(
			g.activeInteractionProfilePath, &known);
		g.detectedController = static_cast<int>(ctrl);
		g.detectedControllerKnown = known;
		LOGI("input: active interaction profile '%s' -> %s (%s)",
		     g.activeInteractionProfilePath,
		     VrControllerProfiles::GetControllerDescriptor(ctrl).displayName,
		     known ? "known" : "fallback");
	}
}

float
readFloat(XrAction action, int hand)
{
	XrActionStateGetInfo info = { XR_TYPE_ACTION_STATE_GET_INFO };
	info.action = action;
	info.subactionPath = g.handPath[hand];
	XrActionStateFloat state = { XR_TYPE_ACTION_STATE_FLOAT };
	if(XR_FAILED(xrGetActionStateFloat(g.session, &info, &state)) || !state.isActive)
		return 0.0f;
	return state.currentState;
}

bool
readBool(XrAction action, int hand)
{
	XrActionStateGetInfo info = { XR_TYPE_ACTION_STATE_GET_INFO };
	info.action = action;
	info.subactionPath = hand >= 0 ? g.handPath[hand] : XR_NULL_PATH;
	XrActionStateBoolean state = { XR_TYPE_ACTION_STATE_BOOLEAN };
	if(XR_FAILED(xrGetActionStateBoolean(g.session, &info, &state)) || !state.isActive)
		return false;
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

	XrActiveActionSet active = { g.actionSet, XR_NULL_PATH };
	XrActionsSyncInfo syncInfo = { XR_TYPE_ACTIONS_SYNC_INFO };
	syncInfo.countActiveActionSets = 1;
	syncInfo.activeActionSets = &active;
	// XR_SESSION_NOT_FOCUSED is a positive result, not XR_FAILED. It can arrive
	// before the corresponding state-change event and must also neutralize input.
	if(xrSyncActions(g.session, &syncInfo) != XR_SUCCESS)
		return;

	readVec2(g.thumbstickAction, 0, &g.input.leftStickX, &g.input.leftStickY);
	readVec2(g.thumbstickAction, 1, &g.input.rightStickX, &g.input.rightStickY);
	g.input.leftTrigger = readFloat(g.triggerAction, 0);
	g.input.rightTrigger = readFloat(g.triggerAction, 1);
	g.input.leftGrip = readFloat(g.squeezeAction, 0);
	g.input.rightGrip = readFloat(g.squeezeAction, 1);
	g.input.leftGripForce = readFloat(g.squeezeForceAction, 0);
	g.input.rightGripForce = readFloat(g.squeezeForceAction, 1);
	readVec2(g.trackpadAction, 0, &g.input.leftTrackpadX, &g.input.leftTrackpadY);
	readVec2(g.trackpadAction, 1, &g.input.rightTrackpadX, &g.input.rightTrackpadY);
	g.input.leftTrackpadForce = readFloat(g.trackpadForceAction, 0);
	g.input.rightTrackpadForce = readFloat(g.trackpadForceAction, 1);
	g.input.leftTrackpadTouch = readBool(g.trackpadTouchAction, 0);
	g.input.rightTrackpadTouch = readBool(g.trackpadTouchAction, 1);
	g.input.leftStickClick = readBool(g.thumbClickAction, 0);
	g.input.rightStickClick = readBool(g.thumbClickAction, 1);
	g.input.a = readBool(g.aAction, -1);
	g.input.b = readBool(g.bAction, -1);
	g.input.x = readBool(g.xAction, -1);
	g.input.y = readBool(g.yAction, -1);
	g.input.menu = readBool(g.menuAction, -1);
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
