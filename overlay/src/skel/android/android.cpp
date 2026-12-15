#include <time.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "platform_android.h"
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
#include "DesktopMirror.h"
#include "DesktopSaveDirectory.h"
#endif

#include "common.h"
#include "GenericGameStorage.h"
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
#endif
#include "crossplatform.h"
#include "platform.h"
#include "skeleton.h"
#include "android.h"
#include "VrVehicleSeatRecenter.h"
#include "VrBodyIK.h"
#include "QuestMovementDirection.h"
#include "QuestUpstate.h"
#include "QuestPda.h"
#include "VrStickResponse.h"
#include "VrComfortVignette.h"
#include "VrDrivingPhysics.h"
#include "VrHapticProfiles.h"
#include "VrTeleportLocomotion.h"
#include "xr_vulkan_session.h"

#include "main.h"
#include "FileMgr.h"
#include "Frontend.h"
#include "Game.h"
#include "Pad.h"
#include "ControllerConfig.h"
#include "Text.h"
#include "Timer.h"
#include "Camera.h"
#include "Timecycle.h"
#include "DMAudio.h"
#include "QuestAudio.h"
#include "QuestAudioDsp.h"
#include "QuestAudioListener.h"
#include "MemoryMgr.h"
#include "Lists.h"	// CPtrList, needed by PlayerInfo.h
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "VrKnockdownView.h"
#include "VrCrouchView.h"
#include "ColPoint.h"
#include "CutsceneMgr.h"
#include "CutsceneObject.h"
#include "RpAnimBlend.h"
#include "AnimBlendClumpData.h"
#include "Bones.h"
#include "QuestPlayerRig.h"
#include "QuestHeadAttachment.h"
#include "AnimBlendAssociation.h"
#include "ModelIndices.h"
#include "ModelInfo.h"
#include "Vehicle.h"
#include "Automobile.h"
#include "HandlingMgr.h"
#include "VehicleModelInfo.h"
#include "World.h"
#include "Draw.h"
#include "Renderer.h"
#include "Streaming.h"
#include "vulkan/rwvk.h"
#include "ModelSets.h"
#ifdef GTA_VR_WEAPONS
#include "OculusVR.h"
#endif

#include "RuntimeLog.h"
#define ALOG(...) __android_log_print(ANDROID_LOG_INFO, "LibertyVR", __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, "LibertyVR", __VA_ARGS__)

template<typename T, typename U, typename V>
static inline T clamp(T val, U low, V high) {
	return val < (T)low ? (T)low : (val > (T)high ? (T)high : val);
}

// ---------------------------------------------------------------------------
// Platform globals
// ---------------------------------------------------------------------------

psGlobalType PsGlobal;

extern RsGlobalType RsGlobal;

// Owned by the skeleton on every platform; the desktop builds define these in
// win.cpp / glfw.cpp.
RwUInt32 gGameState;
#ifdef _WIN32
DWORD _dwOperatingSystemVersion;
#else
long _dwOperatingSystemVersion;
#endif

// CStreaming sizes its budget as (_dwMemAvailPhys - 10MB)/2. Quest 3 has 8 GB,
// but an Android app never gets to use all of it and the OpenXR compositor
// needs headroom, so the figure reported here is capped well below the
// physical total.
size_t _dwMemAvailPhys;

static bool gRwInitialised = false;
static bool gForegroundApp = true;
static VrKnockdownView gKnockdownView;
static VrCrouchView gCrouchView;
static VrDrivingPhysics::PhysicalCrouchDetector gPhysicalCrouch;
static bool gButtonCrouchActive = false;
static float gComfortVignetteCurrent = 0.0f;
static uint32 gComfortVignetteLastMs = 0;
static float gComfortVignetteLastYaw = 0.0f;
static bool gComfortVignetteLastYawValid = false;

void
ResetQuestPhysicalCrouchBaseline(void)
{
	gPhysicalCrouch.Reset();
	gButtonCrouchActive = false;
}

bool
androidgame::VrButtonCrouchActive(void)
{
	return gButtonCrouchActive;
}

void
androidgame::VrSetButtonCrouchActive(bool active)
{
	gButtonCrouchActive = active;
}

bool
androidgame::VrPhysicalCrouchActive(void)
{
	return !gButtonCrouchActive && gPhysicalCrouch.crouching;
}

float
androidgame::VrPhysicalCrouchDrop(void)
{
	return gButtonCrouchActive ? 0.0f : gPhysicalCrouch.crouchDropMeters;
}
static int gKnockdownTilt = -1;
static int gImmersiveFallView = -1;
extern bool gVrFirstPersonActive;

bool
androidgame::VrKnockdownTiltEnabled(void)
{
	if(gKnockdownTilt < 0)
		gKnockdownTilt = GetPrivateProfileIntA("VR", "KnockdownCameraTilt", 0,
			".\\vr_settings.ini") != 0;
	return gKnockdownTilt != 0;
}

void
androidgame::VrToggleKnockdownTilt(void)
{
	gKnockdownTilt = !VrKnockdownTiltEnabled();
	WritePrivateProfileStringA("VR", "KnockdownCameraTilt",
		gKnockdownTilt ? "1" : "0", ".\\vr_settings.ini");
}

bool
androidgame::VrImmersiveFallViewEnabled(void)
{
	if(gImmersiveFallView < 0)
		gImmersiveFallView = GetPrivateProfileIntA("VR", "ImmersiveFallView", 1,
			".\\vr_settings.ini") != 0;
	return gImmersiveFallView != 0;
}

void
androidgame::VrToggleImmersiveFallView(void)
{
	gImmersiveFallView = !VrImmersiveFallViewEnabled();
	WritePrivateProfileStringA("VR", "ImmersiveFallView",
		gImmersiveFallView ? "1" : "0", ".\\vr_settings.ini");
}

static bool
PlayerUsingFallView(CPlayerPed *player)
{
	if(!androidgame::VrImmersiveFallViewEnabled() || !player ||
	   player->InVehicle() || player->DyingOrDead() || !player->m_rwObject)
		return false;

	// Scripted outfit changes can leave the player without a render object.
	// GetClump checks the RenderWare object type and requires a live object.
	RpClump *clump = player->GetClump();
	if(!RpAnimBlendClumpIsInitialized(clump))
		return false;

	// A hard drop uses the native fall and collapse animations without
	// entering PED_FALL or PED_GETUP. Collapse includes standing back up.
	if(player->bIsLanding)
		return RpAnimBlendClumpGetAssociation(clump, ANIM_STD_FALL_COLLAPSE) != nil;
	if(!player->bIsInTheAir)
		return false;
	const CAnimBlendAssociation *fall =
		RpAnimBlendClumpGetAssociation(clump, ANIM_STD_FALL);
	return fall && fall->blendDelta >= 0.0f;
}

static bool
PlayerKnockedDown(CPlayerPed *player)
{
	if(!player || player->InVehicle() || player->DyingOrDead()) return false;
	if(ModelSets::IsModernActive() &&
	   (player->GetPedState()==PED_ARRESTED || player->GetPedState()==PED_HANDS_UP ||
	    CWorld::Players[CWorld::PlayerInFocus].m_WBState==WBSTATE_BUSTED)) return true;
	switch(player->GetPedState()){
	case PED_FALL: case PED_GETUP: case PED_STAGGER: case PED_DIVE_AWAY:
		return true;
	default: return PlayerUsingFallView(player);
	}
}

bool
androidgame::VrKnockdownPresentationActive(void)
{
	CPlayerPed *player = FindPlayerPed();
	return gVrFirstPersonActive && player && !player->InVehicle() &&
		!player->DyingOrDead() && !FrontEndMenuManager.m_bMenuActive &&
		!CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing() &&
		(!TheCamera.m_WideScreenOn || (ModelSets::IsModernActive() && PlayerKnockedDown(player))) &&
		(PlayerKnockedDown(player) || gKnockdownView.OwnsBody());
}
static VrVehicleSeatRecenter gVehicleSeatRecenter;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
static uint32 gQuestQuickStartSkipFrames;
static uint32 gQuestQuickStartPlayableFrames;
static bool gQuestQuickStartCutsceneSkipIssued;
static bool gQuestQuickStartTimeScaleOwned;

static bool
QuestQuickTestStartEnabled(void)
{
	return GetPrivateProfileIntA("VR", "QuickTestStart", 0,
	                             ".\\vr_settings.ini") != 0;
}

static void
SkipQuestQuickStartCutsceneIfNeeded(void)
{
	if(gQuestQuickStartSkipFrames == 0)
		return;

	if(FindPlayerPed() != nil &&
	   (CCutsceneMgr::IsRunning() || TheCamera.m_WideScreenOn)){
		gQuestQuickStartPlayableFrames = 0;
		if(!gQuestQuickStartCutsceneSkipIssued){
			ALOG("quick test start: skipping startup cinema %s",
			     CCutsceneMgr::IsRunning() ?
			     CCutsceneMgr::GetCutsceneName() : "SCRIPTED WIDESCREEN");
			if(CCutsceneMgr::IsRunning())
				CCutsceneMgr::FinishCutscene();
			else
				TheCamera.FinishCutscene();
			// FinishCutscene marks the cutscene as skipped, but the script may
			// leave IsRunning true until its cleanup has completed. Do not
			// repeatedly finish the same cutscene while that happens.
			gQuestQuickStartCutsceneSkipIssued = true;
		}
		return;
	}

	// Re-arm for the next formal cutscene in the stock intro chain.
	gQuestQuickStartCutsceneSkipIssued = false;
}

static void
AdvanceQuestQuickStartIntroSkip(void)
{
	if(gQuestQuickStartSkipFrames == 0){
		if(gQuestQuickStartTimeScaleOwned){
			CTimer::SetTimeScale(1.0f);
			gQuestQuickStartTimeScaleOwned = false;
		}
		return;
	}

	--gQuestQuickStartSkipFrames;
	CPlayerPed *player = FindPlayerPed();
	const bool genuinelyPlayable =
		!CGame::playingIntro &&
		!CCutsceneMgr::IsRunning() &&
		!CCutsceneMgr::IsCutsceneProcessing() &&
		player != nil &&
		!CPad::GetPad(0)->ArePlayerControlsDisabled();

	if(!genuinelyPlayable){
		gQuestQuickStartPlayableFrames = 0;
		// Some opening shots are main.scm-controlled cameras rather than formal
		// CCutsceneMgr sequences. Speed only this armed startup interval so their
		// script timers finish quickly even when no skippable spline exists.
		if(CTimer::GetTimeScale() < 6.0f){
			CTimer::SetTimeScale(6.0f);
			gQuestQuickStartTimeScaleOwned = true;
		}
		return;
	}
	if(gQuestQuickStartTimeScaleOwned){
		CTimer::SetTimeScale(1.0f);
		gQuestQuickStartTimeScaleOwned = false;
	}

	// Require stable player control for a little over a second at 72 Hz.
	// This keeps the skip armed across the gaps between the several formal
	// startup cutscenes, but disarms it before later gameplay cutscenes.
	if(++gQuestQuickStartPlayableFrames >= 90){
		ALOG("quick test start: intro chain complete; cutscene skip disarmed");
		gQuestQuickStartSkipFrames = 0;
		gQuestQuickStartPlayableFrames = 0;
		gQuestQuickStartCutsceneSkipIssued = false;
		gQuestQuickStartTimeScaleOwned = false;
	}
}

#endif

// ---------------------------------------------------------------------------
// ps* interface
// ---------------------------------------------------------------------------

#ifdef USE_CUSTOM_ALLOCATOR
extern RwMemoryFunctions memFuncs;
#endif

RwMemoryFunctions *
psGetMemoryFunctions(void)
{
#ifdef USE_CUSTOM_ALLOCATOR
	return &memFuncs;
#else
	return nil;
#endif
}

RwBool
psInstallFileSystem(void)
{
	return TRUE;
}

RwBool
psNativeTextureSupport(void)
{
	return TRUE;
}

#ifdef _WIN32
RwUInt32
#else
double
#endif
psTimer(void)
{
	// While frames are flowing, game time follows the compositor's predicted
	// display time: it advances in exact display intervals, where the wall
	// clock jitters with thread scheduling -- that jitter was directly
	// visible as vehicles pulsing forward.
	//
	// When frames STOP (blocking loads, paused session) the display time
	// freezes, and a frozen clock hangs anything that waits for time to pass
	// -- New Game stalled forever in exactly that way. So after a short
	// grace the clock switches to advancing by wall time from the frozen
	// value, and a monotonicity clamp bridges the switch back when frames
	// resume.
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	const double wallNow = ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;

	extern long long gVrFrameTimeNs;
	static double maxReturned;
	double result;
	if(gVrFrameTimeNs != 0){
		static long long lastSeenNs;
		static double wallAtChange;
		if(gVrFrameTimeNs != lastSeenNs){
			lastSeenNs = gVrFrameTimeNs;
			wallAtChange = wallNow;
		}
		const double frozenFor = wallNow - wallAtChange;
		result = gVrFrameTimeNs / 1000000.0;
		if(frozenFor > 50.0)
			result += frozenFor - 50.0;
	}else
		result = wallNow;

	if(result < maxReturned)
		result = maxReturned;
	maxReturned = result;
	return result;
}

void
psMouseSetPos(RwV2d *pos)
{
	// No pointer device on a headset.
	(void)pos;
}

RwBool
psCameraBeginUpdate(RwCamera *camera)
{
	// The OpenXR layer has already opened the multiview render pass by the time
	// the game reaches here, so the camera update is unconditional.
	if(!RwCameraBeginUpdate(camera)){
		gForegroundApp = FALSE;
		return FALSE;
	}
	return TRUE;
}

void
psCameraShowRaster(RwCamera *camera)
{
	// Presentation belongs to xrEndFrame; nothing to flip here.
	(void)camera;
}

RwImage *
psGrabScreen(RwCamera *camera)
{
	(void)camera;
	return nil;
}

RwBool
psSelectDevice(void)
{
	RwVideoMode videoMode;
	RwEngineGetVideoModeInfo(&videoMode, RwEngineGetCurrentVideoMode());
	if(videoMode.flags & rwVIDEOMODEEXCLUSIVE)
		PsGlobal.fullScreen = TRUE;
	return TRUE;
}

RwInt32
_psGetNumVideModes(void)
{
	// The headset owns the resolution; there is exactly one mode.
	return 1;
}

RwChar **
_psGetVideoModeList(void)
{
	static RwChar *modeName = nil;
	static RwChar *modeList[1];
	if(modeName == nil){
		modeName = (RwChar*)malloc(32);
		snprintf(modeName, 32, "%dx%d", RsGlobal.maximumWidth, RsGlobal.maximumHeight);
	}
	modeList[0] = modeName;
	return modeList;
}

void
_psSelectScreenVM(RwInt32 videoMode)
{
	(void)videoMode;
}

RwBool
_psSetVideoMode(RwInt32 subSystem, RwInt32 videoMode)
{
	(void)subSystem;
	(void)videoMode;
	return TRUE;
}

void
_InputTranslateShiftKeyUpDown(RsKeyCodes *rs)
{
	(void)rs;
}

long
_InputInitialiseMouse(bool exclusive)
{
	(void)exclusive;
	return 0;
}

void _InputShutdownMouse(void) {}
bool _InputMouseNeedsExclusive(void) { return false; }
void _InputInitialiseJoys(void) {}

void
HandleExit(void)
{
	RsGlobal.quit = TRUE;
}

// Saves and settings live beside the staged game data, in the app-specific
// external directory, so they survive an app update and are reachable over adb
// without any storage permission.
const char *
_psGetUserFilesFolder(void)
{
	static char path[512] = "";
	if(path[0] == '\0'){
		const char *root = platform::storageRoot();
		snprintf(path, sizeof(path), "%s/userfiles",
		         root != nil && root[0] != '\0' ? root : ".");
		mkdir(path, 0770);
		if(QuestUpstate::Active()){
			strncat(path, "/upstate-liberty-1.1.2", sizeof(path)-strlen(path)-1);
			mkdir(path, 0770);
		}
	}
	return path;
}

static androidgame::PadInput gPadInput;
static bool gVrRawCrouchJustDown;
static bool gVrRawCrouchConsumed;

// Read by psTimer; written once per frame from the XR layer.
long long gVrFrameTimeNs;

namespace androidgame {
void
SetPadInput(const PadInput &input)
{
	PadInput resolved = input;
	VrNotifyDetectedController(resolved.detectedController,
	                           resolved.detectedControllerKnown);
	VrResolveActivePadInput(resolved);

	const bool oldL3 = gPadInput.leftStickClick;
	gVrRawCrouchJustDown =
		resolved.leftStickClick && !oldL3;

	// A physical L3 rising edge can be queried by several game systems during
	// the same frame. Reset the consume latch only for a NEW physical press.
	if(gVrRawCrouchJustDown)
		gVrRawCrouchConsumed = false;

	gPadInput = resolved;
}

bool
VrCrouchJustDown(void)
{
	// Consume exactly once per physical L3 press. This is the behavior that
	// stopped same-frame duplicate DuckJustDown() callers from instantly
	// toggling native crouch back off.
	if(!gVrRawCrouchJustDown || gVrRawCrouchConsumed)
		return false;

	gVrRawCrouchConsumed = true;
	return true;
}

const PadInput &
GetPadInput(void)
{
	return gPadInput;
}

const char *
VrControlPrompt(int action)
{
	if(gVrFrameTimeNs == 0)
		return nil;

	CVehicle *vehicle = FindPlayerVehicle();
	const bool remote = CWorld::Players[CWorld::PlayerInFocus].IsPlayerInRemoteMode();
	const int mode = CPad::GetPad(0)->GetMode();
	const auto bound = [vehicle, remote](int target) -> const char * {
		for(int source = VR_PAD_SOURCE_A; source < VR_PAD_SOURCE_COUNT; source++){
			if(source == VR_PAD_SOURCE_LEFT_TRIGGER || source == VR_PAD_SOURCE_RIGHT_TRIGGER)
				continue;
			const int binding = vehicle || remote ? VrPadBindingDefault(source) : VrPadBinding(source);
			if(binding == target)
				return VrPadSourceName(source);
		}
		return "Unassigned in VR Controls";
	};

	switch(action){
	case VEHICLE_ACCELERATE:
		if(OculusVR::IsImmersiveBikeDrivingActive() && OculusVR::IsQuestBikeManualThrottle())
			return "Twist the right handlebar grip";
		return mode == 3 ? "Right Stick Up" : "Right Trigger";
	case VEHICLE_BRAKE: return mode == 3 ? "Right Stick Down" : "Left Trigger";
	case VEHICLE_HANDBRAKE: return VrPadSourceName(VR_PAD_SOURCE_A);
	case TOGGLE_SUBMISSIONS: return "Right Stick Click";
	case VEHICLE_ENTER_EXIT:
		return bound(mode == 2 ? VR_PAD_TARGET_L1 : VR_PAD_TARGET_TRIANGLE);
	case VEHICLE_CHANGE_RADIO_STATION:
		if(OculusVR::IsVrRadioControlActive()) return VrPadSourceName(VR_PAD_SOURCE_X);
		if(mode == 1) return "Vehicle radio controls";
		return bound(mode == 2 ? VR_PAD_TARGET_L3 :
			mode == 3 ? VR_PAD_TARGET_CIRCLE : VR_PAD_TARGET_L1);
	case VEHICLE_HORN:
		if(OculusVR::IsImmersiveCarDrivingActive()) return "Press the steering wheel hub";
		return bound(mode == 1 ? VR_PAD_TARGET_L1 :
			mode == 2 ? VR_PAD_TARGET_R1 : VR_PAD_TARGET_L3);
	case VEHICLE_FIREWEAPON:
		if(remote) return VrPadSourceName(VR_PAD_SOURCE_A);
		if(OculusVR::IsImmersiveDrivingActive() &&
		   (OculusVR::IsTrackedWeaponHeld(0) || OculusVR::IsTrackedWeaponHeld(1)))
			return "Trigger on the weapon hand";
		if(vehicle && (vehicle->GetModelIndex() == MI_PREDATOR ||
		   vehicle->GetModelIndex() == MI_RHINO || vehicle->GetModelIndex() == MI_FIRETRUCK))
			return VrPadSourceName(VR_PAD_SOURCE_B);
		if(vehicle && (vehicle->IsCar() || vehicle->IsBike()) &&
		   OculusVR::IsQuestVehicleForwardFireEnabled() && !OculusVR::IsImmersiveDrivingActive())
			return VrPadSourceName(VR_PAD_SOURCE_B);
		return "Hold a steering grip and press Drive-By";
	case VEHICLE_LOOKLEFT: return "Left Trigger";
	case VEHICLE_LOOKRIGHT: return "Right Trigger";
	case CAMERA_CHANGE_VIEW_ALL_SITUATIONS: return "VR Menu - Vehicles - View";
	case PED_FIREWEAPON: return "Trigger on the weapon hand";
	case PED_CYCLE_WEAPON_LEFT:
		return OculusVR::AreTrackedHandsEnabled() ? "Grip a weapon at its holster" :
			"Hold both grips and move Right Stick left";
	case PED_CYCLE_WEAPON_RIGHT:
		return OculusVR::AreTrackedHandsEnabled() ? "Grip a weapon at its holster" :
			"Hold both grips and move Right Stick right";
	case PED_SNIPER_ZOOM_IN: return "Right Stick Up";
	case PED_SNIPER_ZOOM_OUT: return "Right Stick Down";
	case PED_CYCLE_TARGET_LEFT: return bound(VR_PAD_TARGET_L2);
	case PED_CYCLE_TARGET_RIGHT: return bound(VR_PAD_TARGET_R2);
	case PED_LOCK_TARGET: return bound(mode == 3 ? VR_PAD_TARGET_L1 : VR_PAD_TARGET_R1);
	case PED_LOOKBEHIND:
		return VrStickLookBehindEnabled() ? bound(VR_PAD_TARGET_R3) : "Enable R3 Looks Behind in VR Controls";
	case PED_JUMPING: return bound(VR_PAD_TARGET_SQUARE);
	case PED_SPRINT: return bound(mode == 2 ? VR_PAD_TARGET_CIRCLE : VR_PAD_TARGET_CROSS);
	default: return nil;
	}
}

// The pad button a binding target names. Anything the remapping page cannot
// reach -- the sticks, Start, the D-pad -- has no entry and is never touched by
// VrApplyPadBindings.
static int16 *
PadTargetField(CControllerState *state, int target)
{
	switch(target){
	case VR_PAD_TARGET_SQUARE:   return &state->Square;
	case VR_PAD_TARGET_CROSS:    return &state->Cross;
	case VR_PAD_TARGET_CIRCLE:   return &state->Circle;
	case VR_PAD_TARGET_TRIANGLE: return &state->Triangle;
	case VR_PAD_TARGET_L1:       return &state->LeftShoulder1;
	case VR_PAD_TARGET_R1:       return &state->RightShoulder1;
	case VR_PAD_TARGET_L2:       return &state->LeftShoulder2;
	case VR_PAD_TARGET_R2:       return &state->RightShoulder2;
	case VR_PAD_TARGET_L3:       return &state->LeftShock;
	case VR_PAD_TARGET_R3:       return &state->RightShock;
	}
	return nil;
}

void
VrApplyPadBindings(CControllerState *state, const PadInput &input,
                   bool includeTriggers)
{
	if(!state)
		return;
	// Grips and triggers keep their analogue value: the game reads the
	// shoulder buttons as a 0..255 scale, the same way the desktop VR layer
	// hands them over.
	const int16 leftTrigger =
		(int16)(clamp(input.leftTrigger, 0.0f, 1.0f)*255.0f);
	const int16 rightTrigger =
		(int16)(clamp(input.rightTrigger, 0.0f, 1.0f)*255.0f);
	const bool blockCamFace = QuestPda::ConsumesHandheldCameraControls();
	const int16 values[VR_PAD_SOURCE_COUNT] = {
		(int16)((input.a && !QuestPda::ConsumesOnFootA() && !blockCamFace) ? 255 : 0),
		(int16)((input.b && !blockCamFace) ? 255 : 0),
		(int16)((input.x && !blockCamFace) ? 255 : 0),
		(int16)((input.y && !blockCamFace) ? 255 : 0),
		includeTriggers ? leftTrigger : (int16)0,
		includeTriggers ? rightTrigger : (int16)0,
		(int16)(clamp(input.leftGrip,  0.0f, 1.0f)*255.0f),
		(int16)(clamp(input.rightGrip, 0.0f, 1.0f)*255.0f),
		(int16)(input.leftStickClick  ? 255 : 0),
		(int16)(input.rightStickClick ? 255 : 0),
		(int16)(input.leftTrackpadClick  ? 255 : 0),
		(int16)(input.rightTrackpadClick ? 255 : 0),
		(int16)(input.rawMenu ? 255 : 0)
	};

	// Remapping defaults to on-foot only, or also covers vehicles when
	// VehicleRemapping is enabled. In Southpaw mode with default bindings,
	// mirror A/B <-> X/Y so primary face buttons follow the dominant hand.
	const bool onFoot = FindPlayerVehicle() == nil &&
		!CWorld::Players[CWorld::PlayerInFocus].IsPlayerInRemoteMode();
	const bool useCustomBindings = onFoot || VrVehicleRemappingEnabled();
	const bool mirrorSouthpawDefaults = !useCustomBindings && VrSouthpawEnabled();

	for(int target = VR_PAD_TARGET_NONE+1; target < VR_PAD_TARGET_COUNT;
	    target++){
		if(target == VR_PAD_TARGET_PAUSE_MENU)
			continue;
		int16 *field = PadTargetField(state, target);
		if(field)
			*field = 0;
	}
	// Two sources may share a button; the stronger press wins rather than the
	// later one in the table.
	for(int source = 0; source < VR_PAD_SOURCE_COUNT; source++){
		int effectiveSource = source;
		if(mirrorSouthpawDefaults){
			if(source == VR_PAD_SOURCE_A) effectiveSource = VR_PAD_SOURCE_X;
			else if(source == VR_PAD_SOURCE_B) effectiveSource = VR_PAD_SOURCE_Y;
			else if(source == VR_PAD_SOURCE_X) effectiveSource = VR_PAD_SOURCE_A;
			else if(source == VR_PAD_SOURCE_Y) effectiveSource = VR_PAD_SOURCE_B;
		}
		const int target = useCustomBindings ?
			VrPadBindingForContext(source, !onFoot) : VrPadBindingDefault(effectiveSource);
		if(target == VR_PAD_TARGET_PAUSE_MENU)
			continue;
		int16 *field = PadTargetField(state, target);
		if(field)
			*field = Max(*field, values[source]);
	}
}

void
TriggerWeaponHaptic(int hand, float strength)
{
	// 120Hz for a short, punchy report; strength maps to OpenXR amplitude.
	TriggerHapticPulse(hand, strength, 120.0f, 60.0f);
}

void
TriggerHapticPulse(int hand, float amplitude, float frequencyHz, float durationMs)
{
	const float scale = VrHapticStrengthScale();
	if(scale <= 0.001f)
		return;
	const float scaledAmp = clamp(amplitude * scale, 0.0f, 1.0f);
	xrvk::triggerHaptic(hand, scaledAmp, frequencyHz, durationMs);
}

void
TriggerLocalizedHapticPulse(int hand, int location, float amplitude,
                            float frequencyHz, float durationMs)
{
	const float scale = VrHapticStrengthScale();
	if(scale <= 0.001f)
		return;
	const float scaledAmp = clamp(amplitude * scale, 0.0f, 1.0f);
	xrvk::triggerLocalizedHaptic(hand, location, scaledAmp, frequencyHz, durationMs);
}

bool
IsHapticPcmSupported(void)
{
	return xrvk::isHapticPcmSupported();
}

void
TriggerHapticPcm(int hand, const float *samples, unsigned int sampleCount,
                 float sampleRate, bool append)
{
	if(!samples || sampleCount == 0u)
		return;
	const float scale = VrHapticStrengthScale();
	if(scale <= 0.001f)
		return;
	float scaled[VrHapticProfiles::kMaxPcmSamples];
	const unsigned int count = sampleCount > VrHapticProfiles::kMaxPcmSamples ?
		VrHapticProfiles::kMaxPcmSamples : sampleCount;
	for(unsigned int i = 0; i < count; ++i)
		scaled[i] = clamp(samples[i] * scale, -1.0f, 1.0f);
	xrvk::triggerHapticPcm(hand, scaled, count, sampleRate, append);
}

void
TriggerHapticEvent(int hand, int eventId, float intensityScale)
{
	const float scale = VrHapticStrengthScale();
	if(scale <= 0.001f)
		return;
	const VrHapticProfiles::HapticEvent ev =
		(eventId >= 0 && eventId < VrHapticProfiles::HAPTIC_EVENT_COUNT) ?
			static_cast<VrHapticProfiles::HapticEvent>(eventId) :
			VrHapticProfiles::HAPTIC_WEAPON_LIGHT;
	const VrHapticProfiles::HapticPulse pulse =
		VrHapticProfiles::GetHapticPulse(ev, intensityScale);
	if(xrvk::isHapticPcmSupported()){
		float pcm[VrHapticProfiles::kMaxPcmSamples];
		const unsigned int n = VrHapticProfiles::SynthesizeEventPcm(
			ev, intensityScale, VrHapticProfiles::kDefaultPcmSampleRateHz,
			pcm, VrHapticProfiles::kMaxPcmSamples);
		if(n > 0u)
			TriggerHapticPcm(hand, pcm, n, VrHapticProfiles::kDefaultPcmSampleRateHz, false);
	}else{
		TriggerHapticPulse(hand, pulse.amplitude, pulse.frequencyHz, pulse.durationMs);
	}
	if(VrHapticProfiles::EventPrefersThumbActuator(ev) &&
	   xrvk::isLocalizedHapticSupported()){
		TriggerLocalizedHapticPulse(hand, xrvk::HAPTIC_LOCATION_THUMB,
			pulse.amplitude * 0.85f, pulse.frequencyHz * 1.1f, pulse.durationMs * 0.8f);
	}
}

void
SetPreferredRefreshRate(int hz)
{
	xrvk::setPreferredDisplayRefreshRate((float)hz);
}

int
GetSupportedRefreshRates(int *outRates, int maxRates)
{
	float rates[16];
	int count = xrvk::getSupportedDisplayRefreshRates(rates, 16);
	if(count <= 0)
		return 0;
	int copyCount = count < maxRates ? count : maxRates;
	for(int i = 0; i < copyCount; i++)
		outRates[i] = (int)(rates[i] + 0.5f);
	return copyCount;
}

void
SetFrameTimeNs(long long ns)
{
	gVrFrameTimeNs = ns;
}

void SetEyeFovDeg(float fov);
}

float gVrEyeFovDeg;

void
androidgame::SetEyeFovDeg(float fov)
{
	gVrEyeFovDeg = fov;
}

// Updated once the camera's view window has been derived for the frame.
static float gVrViewWindowX = 0.6f, gVrViewWindowY = 0.6f;

void
androidgame::GetIm2DViewWindow(float *x, float *y)
{
	*x = gVrViewWindowX;
	*y = gVrViewWindowY;
}

void
VrCaptureViewWindow(void)
{
	const RwV2d *window = RwCameraGetViewWindow(Scene.camera);
	if(window != nil && window->x > 0.01f && window->y > 0.01f){
		gVrViewWindowX = window->x;
		gVrViewWindowY = window->y;
	}
}
static float gVrSavedFov = -1.0f;

static bool
VrRemoteChaseActive(bool remoteMode)
{
	return remoteMode && !androidgame::VrShouldUseTheaterMode() &&
		!CCutsceneMgr::IsCutsceneProcessing() && !CCutsceneMgr::IsRunning() &&
		!TheCamera.m_WideScreenOn;
}

bool
androidgame::VrHasTrackedSceneCamera(void)
{
	return gVrFirstPersonActive || VrRemoteChaseActive(
		CWorld::Players[CWorld::PlayerInFocus].IsPlayerInRemoteMode());
}

// Called at the top of DoRWStuffStartOfFrame_Horizon, before CameraSize
// derives the view window: with a tracked scene camera the game runs on
// the eye's real field of view, exactly as the desktop BeginEye does, which
// is what sizes coronas and other screen-space sprites correctly.
void
VrApplyEyeFov(void)
{
	if(androidgame::VrHasTrackedSceneCamera() && gVrEyeFovDeg > 1.0f){
		if(gVrSavedFov < 0.0f)
			gVrSavedFov = CDraw::GetFOV();
		CDraw::SetFOV(gVrEyeFovDeg);
	}
}

// Called when the frame's game step is done: game logic outside rendering
// keeps the original fov, mirroring the desktop's save/restore.
void
VrRestoreFov(void)
{
	if(gVrSavedFov > 0.0f){
		CDraw::SetFOV(gVrSavedFov);
		gVrSavedFov = -1.0f;
	}
}

// First person state, consumed by CRenderer to hide the player's own body.
// The body is replaced by tracked hands on foot and during physical vehicle
// driving, but DEFAULT driving retains GTA III's animated in-car Claude.
// Set every frame below, next to the pad capture, which runs before rendering.
bool gVrFirstPersonActive;
bool gVrCameraInsidePlayerHead;
CEntity *gVrPlayerEntity;
// First-person in a vehicle, third-person chase excluded. CPed::PreRender
// reads it to drop the occupant head the camera is sitting inside.
bool gVrInVehicle;
bool gVrHidePlayerBody = true;

static CVector gVrOnFootBodyAnchor;
static CVector gVrOnFootSkeletonHead;
static bool gVrOnFootSkeletonHeadValid;
static bool gVrOnFootBodyAnchorValid;

// The shape of the cinema screen theater mode draws on. The game lays its
// interface out for this ratio while theater mode is up, so the plane in
// android_main and CDraw both take it from here.
float
androidgame::VrTheaterAspectRatio(void)
{
	return 16.0f/9.0f;
}

static float gQuestOnFootAnimationAngle;
static bool gQuestOnFootAnimationAvailable;

bool
androidgame::VrGetOnFootAnimationAngle(float *angle)
{
	if(!gVrFirstPersonActive || !gQuestOnFootAnimationAvailable ||
	   !androidgame::VrUsesHeadRelativeMovement())
		return false;
	if(angle)
		*angle = gQuestOnFootAnimationAngle;
	return true;
}

bool
androidgame::VrGetViewBasis(float position[3], float right[3], float up[3],
                            float forward[3])
{
	if(!gVrFirstPersonActive)
		return false;
	rw::float32 vr[3], vu[3], va[3], vp[3];
	if(!rw::vulkan::getFirstPersonViewFrame(vr, vu, va, vp))
		return false;
	for(int i = 0; i < 3; i++){
		// getFirstPersonViewFrame answers in the RenderWare camera
		// convention, whose right column points left.
		if(right != nil) right[i] = -vr[i];
		if(up != nil) up[i] = vu[i];
		if(forward != nil) forward[i] = va[i];
		if(position != nil) position[i] = vp[i];
	}
	return true;
}

bool
androidgame::VrGetOnFootBodyAnchor(float position[3])
{
	if(!gVrOnFootBodyAnchorValid || position == nil)
		return false;
	position[0] = gVrOnFootBodyAnchor.x;
	position[1] = gVrOnFootBodyAnchor.y;
	position[2] = gVrOnFootBodyAnchor.z;
	return true;
}

bool
androidgame::VrGetOnFootSkeletonHead(float position[3])
{
	if(!gVrOnFootBodyAnchorValid || !gVrOnFootSkeletonHeadValid || position==nil) return false;
	position[0]=gVrOnFootSkeletonHead.x;
	position[1]=gVrOnFootSkeletonHead.y;
	position[2]=gVrOnFootSkeletonHead.z;
	return true;
}

struct PdaGameTransitionState {
	bool active = false;
	bool isLoad = false;
	int slot = 0;
	bool splashPresented = false;
};
static PdaGameTransitionState gPdaGameTransition;

bool
androidgame::VrHasPendingPdaGameTransition(void)
{
	return gPdaGameTransition.active || QuestPda::HasPendingGameTransition();
}

bool
androidgame::VrShouldUseTheaterMode(void)
{
	// This is the Android equivalent of the desktop build's showGameplay
	// predicate. IsRunning covers formal cutscenes, while WideScreenOn covers
	// scripted cinematics such as the opening drive to the Ocean View hotel.
	// The original scripts also use playingIntro while they remove/rebuild the
	// world between opening scenes.  That interval has no valid immersive
	// camera or world to display, so it belongs to the same static theater
	// path instead of exposing the clear-colour sky for one or more frames.
	// A cutscene has a camera of its own, and in stereo that camera is
	// simply the view: the shot keeps its framing and gains depth, and
	// the player can look around inside it. CINEMA is still the default
	// and still puts the same camera on the flat screen. The letterbox
	// flag rides along with the cutscene and was forcing the flat screen
	// by itself, so both belong to the same choice.
	const bool cinematic = androidgame::VrCutsceneMode() != 0;
	const bool attachedIncapacitated=ModelSets::IsModernActive() && PlayerKnockedDown(FindPlayerPed());
	const bool cutsceneOnScreen = !cinematic &&
		(CCutsceneMgr::IsCutsceneProcessing() ||
		 CCutsceneMgr::IsRunning() ||
		 (TheCamera.m_WideScreenOn && !attachedIncapacitated));
	return gGameState != GS_PLAYING_GAME ||
		FrontEndMenuManager.m_bGameNotLoaded ||
		FrontEndMenuManager.m_bMenuActive ||
		FrontEndMenuManager.m_bWantToRestart ||
		FrontEndMenuManager.m_bWantToLoad ||
		CGame::playingIntro ||
		FindPlayerPed() == nil ||
		cutsceneOnScreen;
}

// Camera 0 is the director's own. Camera 1 and up are the staged actors, in
// the order the scene created them; the player steps through them with R3
// and keeps one with L3. Choosing for them never worked -- which actor the
// shot is about changes from line to line -- so the choice is theirs and it
// is remembered per scene.
// The actor the eye is inside this frame, so its head can be kept out of
// the way. Nothing else may touch it.
static CEntity *gCutsceneCameraActor;

// The actor whose head the eye is sitting in, or null. CCutsceneObject
// asks so it can collapse that one head out of the shot.
void *
androidgame::VrCutsceneCameraActor(void)
{
	return gCutsceneCameraActor;
}

// Skinned actors expose their posed head through the hanim matrix array.
// Original non-skinned actors use the named-frame path below.
static RpHAnimHierarchy*
GetPosedHeadHierarchy(CEntity *entity)
{
	if(entity == nil || entity->m_rwObject == nil ||
	   RwObjectGetType(entity->m_rwObject) != rpCLUMP)
		return nil;
	RpClump *clump = (RpClump*)entity->m_rwObject;
	if(!IsClumpSkinned(clump))
		return nil;
	RpHAnimHierarchy *hierarchy = GetAnimHierarchyFromSkinClump(clump);
	if(hierarchy == nil || RpHAnimIDGetIndex(hierarchy, BONE_head) < 0 ||
	   RpHAnimHierarchyGetMatrixArray(hierarchy) == nil)
		return nil;
	return hierarchy;
}

// Original actors animate named frames instead of skin bones.
static RwFrame *
GetAnimatedHeadFrame(CEntity *entity)
{
	if(entity == nil || entity->m_rwObject == nil ||
	   RwObjectGetType(entity->m_rwObject) != rpCLUMP)
		return nil;
	RpClump *clump = (RpClump*)entity->m_rwObject;
	if(IsClumpSkinned(clump) || !RpAnimBlendClumpIsInitialized(clump))
		return nil;
	AnimBlendFrameData *head = RpAnimBlendClumpFindFrame(clump, "Shead");
	return head != nil ? head->frame : nil;
}

static bool
HasAnimatedHead(CEntity *entity)
{
	return GetPosedHeadHierarchy(entity) != nil ||
		GetAnimatedHeadFrame(entity) != nil;
}

// The heads the player can step through, in a fixed order so a remembered
// choice means the same thing the next time the scene plays.
static int
StageCutsceneCameras(CEntity **actors, int maxActors)
{
	int staged = 0;
	const int count = Min(CCutsceneMgr::GetNumCutsceneObjects(),
		(int)NUMCUTSCENEOBJECTS);
	for(int i = 0; i < count && staged < maxActors; i++){
		CEntity *actor = CCutsceneMgr::GetCutsceneObject(i);
		if(HasAnimatedHead(actor))
			actors[staged++] = actor;
	}
	// A real cutscene has no one else in it. The player ped is parked
	// under the world while one runs, so falling back to it there would
	// drop the camera through the floor for the frames before the actors
	// finish streaming in.
	if(staged > 0 || CCutsceneMgr::IsRunning() ||
	   CCutsceneMgr::IsCutsceneProcessing())
		return staged;
	// Not every scene is a cutscene. The drive to the hotel plays out in
	// the real world with the real car and the real peds, and only the
	// letterbox marks it as a scene, so CCutsceneMgr has nothing staged.
	// The people in that shot are the player and whoever shares the car.
	CPlayerPed *player = FindPlayerPed();
	if(player == nil)
		return staged;
	if(HasAnimatedHead(player) && staged < maxActors)
		actors[staged++] = player;
	CVehicle *vehicle = player->bInVehicle ? player->m_pMyVehicle : nil;
	if(vehicle == nil)
		return staged;
	if(vehicle->pDriver != nil && vehicle->pDriver != player &&
	   HasAnimatedHead(vehicle->pDriver) && staged < maxActors)
		actors[staged++] = vehicle->pDriver;
	for(int i = 0; i < (int)ARRAY_SIZE(vehicle->pPassengers) &&
	    staged < maxActors; i++){
		CPed *passenger = vehicle->pPassengers[i];
		if(passenger != nil && passenger != player &&
		   HasAnimatedHead(passenger))
			actors[staged++] = passenger;
	}
	return staged;
}

// One for the director's own camera, then one per staged head.
int
androidgame::VrCutsceneCameraCount(void)
{
	CEntity *actors[NUMCUTSCENEOBJECTS];
	return StageCutsceneCameras(actors, ARRAY_SIZE(actors))+1;
}

static bool
GetAnimatedPedHeadPose(CEntity *actor, CVector *head, CVector *forward)
{
	if(actor == nil || head == nil || forward == nil)
		return false;
	RwMatrix *bonePose = nil;
	RpHAnimHierarchy *hierarchy = GetPosedHeadHierarchy(actor);
	if(hierarchy != nil){
		const int headIndex = RpHAnimIDGetIndex(hierarchy, BONE_head);
		bonePose = &RpHAnimHierarchyGetMatrixArray(hierarchy)[headIndex];
	}else{
		RwFrame *frame = GetAnimatedHeadFrame(actor);
		if(frame == nil)
			return false;
		bonePose = RwFrameGetLTM(frame);
	}

	*head = CVector(RwMatrixGetPos(bonePose)->x,
		RwMatrixGetPos(bonePose)->y,
		RwMatrixGetPos(bonePose)->z);
	*forward = CVector(RwMatrixGetUp(bonePose)->x,
		RwMatrixGetUp(bonePose)->y,
		RwMatrixGetUp(bonePose)->z);
	forward->z = 0.0f;
	if(forward->MagnitudeSqr() < 0.0001f){
		*forward = actor->GetForward();
		forward->z = 0.0f;
	}
	if(forward->MagnitudeSqr() < 0.0001f)
		*forward = CVector(0.0f, 1.0f, 0.0f);
	forward->Normalise();
	return true;
}

static bool
GetAnimatedActorHead(CEntity *actor, CVector *head, CVector *forward)
{
	// Cutscene cameras and gameplay vehicle transitions share the same animated
	// head-pose source. Only actual cutscene selection owns/hides that actor.
	if(!GetAnimatedPedHeadPose(actor, head, forward))
		return false;
	gCutsceneCameraActor = actor;
	return true;
}

static bool
GetCutsceneActorHead(int camera, CVector *head, CVector *forward)
{
	gCutsceneCameraActor = nil;
	if(camera <= 0)
		return false;
	CEntity *actors[NUMCUTSCENEOBJECTS];
	const int staged = StageCutsceneCameras(actors, ARRAY_SIZE(actors));
	if(camera > staged)
		return false;
	CEntity *actor = actors[camera-1];
	return GetAnimatedActorHead(actor, head, forward);
}

// A small per-model calibration table. Offsets are stored in centimetres in
// the actor's local horizontal frame; height is relative to the existing 4 cm
// lift above the authored head bone. The app-specific game-data directory
// keeps the values on the Quest without requiring vr_settings.ini edits.
struct CutsceneCameraAnchorProfile {
	bool used;
	int modelIndex;
	char modelName[48];
	float sideCm;
	float forwardCm;
	float heightCm;
};

static const int CUTSCENE_CAMERA_ANCHOR_PROFILE_LIMIT = 128;
static CutsceneCameraAnchorProfile gCutsceneCameraAnchorProfiles[
	CUTSCENE_CAMERA_ANCHOR_PROFILE_LIMIT];
static int gCutsceneCameraAnchorProfileCount;
static bool gCutsceneCameraAnchorProfilesLoaded;
static bool gCutsceneCameraAnchorDefaultsSeeded;
static bool gCutsceneCameraAnchorCalibrationActive;
static int gCutsceneCameraAnchorCalibrationProfile = -1;
static int gCutsceneCameraAnchorCalibrationModel = -1;
static char gCutsceneCameraAnchorCalibrationName[48];
static float gCutsceneCameraAnchorOriginalSideCm;
static float gCutsceneCameraAnchorOriginalForwardCm;
static float gCutsceneCameraAnchorOriginalHeightCm;

static bool
GetCutsceneCameraAnchorPath(char *out, size_t outSize)
{
	if(out == nil || outSize == 0)
		return false;
	const char *root = platform::configurationRoot();
	if(root == nil || root[0] == '\0')
		return false;
	const int written = snprintf(out, outSize,
		"%s/vr_cutscene_camera_anchors.cfg", root);
	return written > 0 && (size_t)written < outSize;
}

static void
GetCutsceneCameraModelKey(int modelIndex, char *out, size_t outSize)
{
	if(out == nil || outSize == 0)
		return;
	const char *name = nil;
	if(modelIndex >= 0){
		CBaseModelInfo *model = CModelInfo::GetModelInfo(modelIndex);
		name = model != nil ? model->GetModelName() : nil;
	}
	if(name == nil || name[0] == '\0'){
		snprintf(out, outSize, "MODEL_%d", modelIndex);
		return;
	}
	size_t written = 0;
	for(; *name != '\0' && written+1 < outSize; name++){
		char c = *name;
		if(c >= 'a' && c <= 'z')
			c = (char)(c-'a'+'A');
		if(!((c >= 'A' && c <= 'Z') ||
		     (c >= '0' && c <= '9') || c == '_' || c == '-'))
			c = '_';
		out[written++] = c;
	}
	out[written] = '\0';
	if(written == 0)
		snprintf(out, outSize, "MODEL_%d", modelIndex);
}

static int
FindCutsceneCameraAnchorProfile(const char *modelName, int modelIndex,
	bool create)
{
	for(int i = 0; i < gCutsceneCameraAnchorProfileCount; i++){
		CutsceneCameraAnchorProfile &profile =
			gCutsceneCameraAnchorProfiles[i];
		if(profile.used && strcmp(profile.modelName, modelName) == 0){
			profile.modelIndex = modelIndex;
			return i;
		}
	}
	if(!create || gCutsceneCameraAnchorProfileCount >=
	   CUTSCENE_CAMERA_ANCHOR_PROFILE_LIMIT)
		return -1;
	const int index = gCutsceneCameraAnchorProfileCount++;
	CutsceneCameraAnchorProfile &profile =
		gCutsceneCameraAnchorProfiles[index];
	memset(&profile, 0, sizeof(profile));
	profile.used = true;
	profile.modelIndex = modelIndex;
	snprintf(profile.modelName, sizeof(profile.modelName), "%s", modelName);
	return index;
}

// Quest calibration exported by the user on 2026-10-10. These values are
// compiled into the game so a fresh install gets the calibrated anchors even
// when no vr_cutscene_camera_anchors.cfg exists yet. A saved on-device profile
// is still read afterward and takes precedence, allowing further in-headset
// adjustments to remain persistent.
static void
SeedCutsceneCameraAnchorDefaults(void)
{
	if(gCutsceneCameraAnchorDefaultsSeeded)
		return;
	gCutsceneCameraAnchorDefaultsSeeded = true;
	struct BuiltInAnchor {
		const char *modelName;
		int modelIndex;
		float sideCm;
		float forwardCm;
		float heightCm;
	};
	static const BuiltInAnchor defaults[] = {
		{ "CSPLAY",  109, -1.278f,  9.788f,  2.942f },
		{ "PLAYER",    0, -3.232f,  6.593f, 16.020f },
		{ "PLAYER2",   0, -1.210f, 11.107f, 18.265f },
		{ "CSPLAY2", 109,  1.684f,  9.417f,  4.843f }
	};
	for(size_t i = 0; i < ARRAY_SIZE(defaults); i++){
		const BuiltInAnchor &value = defaults[i];
		const int index = FindCutsceneCameraAnchorProfile(
			value.modelName, value.modelIndex, true);
		if(index < 0){
			ALOGE("cutscene camera anchor default table is full for %s",
				value.modelName);
			continue;
		}
		CutsceneCameraAnchorProfile &profile =
			gCutsceneCameraAnchorProfiles[index];
		profile.sideCm = value.sideCm;
		profile.forwardCm = value.forwardCm;
		profile.heightCm = value.heightCm;
		ALOG("cutscene camera built-in anchor: model=%s index=%d side=%.3fcm forward=%.3fcm height=%.3fcm",
			profile.modelName, profile.modelIndex, profile.sideCm,
			profile.forwardCm, profile.heightCm);
	}
}

static void
LoadCutsceneCameraAnchorProfiles(void)
{
	if(gCutsceneCameraAnchorProfilesLoaded)
		return;
	SeedCutsceneCameraAnchorDefaults();
	char path[512];
	if(!GetCutsceneCameraAnchorPath(path, sizeof(path)))
		return; // storage root is not ready yet; retry on the next frame
	FILE *file = fopen(path, "rb");
	if(file != nil){
		char line[192];
		while(fgets(line, sizeof(line), file) != nil){
			char modelName[48];
			int modelIndex = -1;
			float sideCm = 0.0f, forwardCm = 0.0f, heightCm = 0.0f;
			if(sscanf(line, "%47s %d %f %f %f", modelName, &modelIndex,
			   &sideCm, &forwardCm, &heightCm) != 5)
				continue;
			const int index = FindCutsceneCameraAnchorProfile(
				modelName, modelIndex, true);
			if(index < 0)
				break;
			CutsceneCameraAnchorProfile &profile =
				gCutsceneCameraAnchorProfiles[index];
			profile.sideCm = clamp(sideCm, -50.0f, 50.0f);
			profile.forwardCm = clamp(forwardCm, -50.0f, 50.0f);
			profile.heightCm = clamp(heightCm, -50.0f, 50.0f);
		}
		fclose(file);
	}
	gCutsceneCameraAnchorProfilesLoaded = true;
	ALOG("cutscene camera anchors loaded: %d profile(s) from %s",
		gCutsceneCameraAnchorProfileCount, path);
}

static bool
SaveCutsceneCameraAnchorProfiles(void)
{
	char path[512];
	if(!GetCutsceneCameraAnchorPath(path, sizeof(path))){
		ALOGE("cutscene camera anchor save skipped: game-data path unavailable");
		return false;
	}
	FILE *file = fopen(path, "wb");
	if(file == nil){
		ALOGE("cannot write cutscene camera anchor profiles: %s", path);
		return false;
	}
	fprintf(file, "# model modelIndex sideCm forwardCm heightCm\n");
	for(int i = 0; i < gCutsceneCameraAnchorProfileCount; i++){
		const CutsceneCameraAnchorProfile &profile =
			gCutsceneCameraAnchorProfiles[i];
		if(!profile.used)
			continue;
		fprintf(file, "%s %d %.3f %.3f %.3f\n", profile.modelName,
			profile.modelIndex, profile.sideCm, profile.forwardCm,
			profile.heightCm);
	}
	const bool saved = fflush(file) == 0;
	const int closeResult = fclose(file);
	if(!saved || closeResult != 0){
		ALOGE("failed while writing cutscene camera anchor profiles: %s", path);
		return false;
	}
	ALOG("cutscene camera anchor profiles saved: %d profile(s) to %s",
		gCutsceneCameraAnchorProfileCount, path);
	return true;
}

static void
GetCutsceneCameraAnchorOffset(CEntity *actor, float *sideCm,
	float *forwardCm, float *heightCm)
{
	if(sideCm != nil) *sideCm = 0.0f;
	if(forwardCm != nil) *forwardCm = 0.0f;
	if(heightCm != nil) *heightCm = 0.0f;
	if(actor == nil)
		return;
	const int modelIndex = actor->GetModelIndex();
	if(modelIndex < 0)
		return;
	LoadCutsceneCameraAnchorProfiles();
	// Built-in profiles remain usable even if Quest app storage is not ready;
	// LoadCutsceneCameraAnchorProfiles will retry reading the saved file later.
	char modelName[48];
	GetCutsceneCameraModelKey(modelIndex, modelName, sizeof(modelName));
	int index = FindCutsceneCameraAnchorProfile(modelName,
		modelIndex, false);
	if(index < 0){
		// Unknown/replacement model names should inherit the calibration that
		// already fits their role instead of falling back to only the raw 4 cm
		// lift. Live-world player scenes use PLAYER; staged cutscene actors use
		// CSPLAY. Exact per-model profiles above still take priority.
		const bool isLivePlayer = actor == FindPlayerPed();
		const char *fallbackName = isLivePlayer ? "PLAYER" : "CSPLAY";
		// Look up the template without FindCutsceneCameraAnchorProfile(): that
		// routine updates modelIndex on a name match, which would corrupt the
		// canonical PLAYER/CSPLAY entry when it is reused by another model.
		for(int i = 0; i < gCutsceneCameraAnchorProfileCount; i++){
			const CutsceneCameraAnchorProfile &profile =
				gCutsceneCameraAnchorProfiles[i];
			if(profile.used && strcmp(profile.modelName, fallbackName) == 0){
				index = i;
				break;
			}
		}
	}
	if(index < 0)
		return;
	const CutsceneCameraAnchorProfile &profile =
		gCutsceneCameraAnchorProfiles[index];
	if(sideCm != nil) *sideCm = profile.sideCm;
	if(forwardCm != nil) *forwardCm = profile.forwardCm;
	if(heightCm != nil) *heightCm = profile.heightCm;
}

bool
androidgame::VrCutsceneCameraAnchorCalibrationActive(void)
{
	return gCutsceneCameraAnchorCalibrationActive;
}

bool
androidgame::VrStartCutsceneCameraAnchorCalibration(void)
{
	if(gCutsceneCameraAnchorCalibrationActive)
		return true;
	CEntity *actor = gCutsceneCameraActor;
	if(actor == nil){
		ALOG("cutscene camera calibration unavailable: camera is not using an animated actor head");
		return false;
	}
	LoadCutsceneCameraAnchorProfiles();
	if(!gCutsceneCameraAnchorProfilesLoaded){
		ALOG("cutscene camera calibration unavailable: Quest storage is not ready");
		return false;
	}
	const int modelIndex = actor->GetModelIndex();
	char modelName[48];
	GetCutsceneCameraModelKey(modelIndex, modelName, sizeof(modelName));
	const int index = FindCutsceneCameraAnchorProfile(modelName,
		modelIndex, true);
	if(index < 0){
		ALOGE("cutscene camera calibration profile table is full");
		return false;
	}
	CutsceneCameraAnchorProfile &profile =
		gCutsceneCameraAnchorProfiles[index];
	gCutsceneCameraAnchorCalibrationProfile = index;
	gCutsceneCameraAnchorCalibrationModel = modelIndex;
	snprintf(gCutsceneCameraAnchorCalibrationName,
		sizeof(gCutsceneCameraAnchorCalibrationName), "%s", modelName);
	gCutsceneCameraAnchorOriginalSideCm = profile.sideCm;
	gCutsceneCameraAnchorOriginalForwardCm = profile.forwardCm;
	gCutsceneCameraAnchorOriginalHeightCm = profile.heightCm;
	gCutsceneCameraAnchorCalibrationActive = true;
	ALOG("cutscene camera calibration started: model=%s index=%d offsets side=%.2fcm forward=%.2fcm height=%.2fcm",
		modelName, modelIndex, profile.sideCm, profile.forwardCm,
		profile.heightCm);
	return true;
}

void
androidgame::VrAdjustCutsceneCameraAnchor(float sideCm,
	float forwardCm, float heightCm)
{
	if(!gCutsceneCameraAnchorCalibrationActive ||
	   gCutsceneCameraAnchorCalibrationProfile < 0 ||
	   gCutsceneCameraAnchorCalibrationProfile >=
		gCutsceneCameraAnchorProfileCount)
		return;
	CutsceneCameraAnchorProfile &profile =
		gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile];
	profile.sideCm = clamp(profile.sideCm+sideCm, -50.0f, 50.0f);
	profile.forwardCm = clamp(profile.forwardCm+forwardCm, -50.0f, 50.0f);
	profile.heightCm = clamp(profile.heightCm+heightCm, -50.0f, 50.0f);
}

bool
androidgame::VrSaveCutsceneCameraAnchorCalibration(void)
{
	if(!gCutsceneCameraAnchorCalibrationActive)
		return false;
	if(!SaveCutsceneCameraAnchorProfiles())
		return false; // keep calibration open so the player can retry
	gCutsceneCameraAnchorCalibrationActive = false;
	ALOG("cutscene camera calibration saved: model=%s index=%d side=%.2fcm forward=%.2fcm height=%.2fcm",
		gCutsceneCameraAnchorCalibrationName,
		gCutsceneCameraAnchorCalibrationModel,
		gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile].sideCm,
		gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile].forwardCm,
		gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile].heightCm);
	return true;
}

void
androidgame::VrCancelCutsceneCameraAnchorCalibration(void)
{
	if(!gCutsceneCameraAnchorCalibrationActive)
		return;
	if(gCutsceneCameraAnchorCalibrationProfile >= 0 &&
	   gCutsceneCameraAnchorCalibrationProfile <
		gCutsceneCameraAnchorProfileCount){
		CutsceneCameraAnchorProfile &profile =
			gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile];
		profile.sideCm = gCutsceneCameraAnchorOriginalSideCm;
		profile.forwardCm = gCutsceneCameraAnchorOriginalForwardCm;
		profile.heightCm = gCutsceneCameraAnchorOriginalHeightCm;
	}
	ALOG("cutscene camera calibration cancelled: model=%s", gCutsceneCameraAnchorCalibrationName);
	gCutsceneCameraAnchorCalibrationActive = false;
}

void
androidgame::VrGetCutsceneCameraAnchorCalibrationStatus(char *modelName,
	int modelNameSize, float *sideCm, float *forwardCm, float *heightCm,
	int *modelIndex)
{
	if(modelName != nil && modelNameSize > 0)
		snprintf(modelName, modelNameSize, "%s",
			gCutsceneCameraAnchorCalibrationActive ?
			gCutsceneCameraAnchorCalibrationName : "NONE");
	if(sideCm != nil) *sideCm = 0.0f;
	if(forwardCm != nil) *forwardCm = 0.0f;
	if(heightCm != nil) *heightCm = 0.0f;
	if(modelIndex != nil) *modelIndex = -1;
	if(!gCutsceneCameraAnchorCalibrationActive ||
	   gCutsceneCameraAnchorCalibrationProfile < 0 ||
	   gCutsceneCameraAnchorCalibrationProfile >=
		gCutsceneCameraAnchorProfileCount)
		return;
	const CutsceneCameraAnchorProfile &profile =
		gCutsceneCameraAnchorProfiles[gCutsceneCameraAnchorCalibrationProfile];
	if(sideCm != nil) *sideCm = profile.sideCm;
	if(forwardCm != nil) *forwardCm = profile.forwardCm;
	if(heightCm != nil) *heightCm = profile.heightCm;
	if(modelIndex != nil) *modelIndex = gCutsceneCameraAnchorCalibrationModel;
}


// The view the eyes actually use, written into the RenderWare camera so
// everything that projects against it lands where the player is looking:
// coronas, headlights, the sky and every sprite. Gameplay and cinematic
// cutscenes both need it, so it lives here rather than inside either.
static void
SyncRenderWareCameraToVrView(void)
{
	rw::float32 vr[3], vu[3], va[3], vp[3];
	if(rw::vulkan::getFirstPersonViewFrame(vr, vu, va, vp)){
		RwMatrix *m = RwFrameGetMatrix(RwCameraGetFrame(Scene.camera));
		RwMatrixGetRight(m)->x = vr[0];
		RwMatrixGetRight(m)->y = vr[1];
		RwMatrixGetRight(m)->z = vr[2];
		RwMatrixGetUp(m)->x = vu[0];
		RwMatrixGetUp(m)->y = vu[1];
		RwMatrixGetUp(m)->z = vu[2];
		RwMatrixGetAt(m)->x = va[0];
		RwMatrixGetAt(m)->y = va[1];
		RwMatrixGetAt(m)->z = va[2];
		RwMatrixGetPos(m)->x = vp[0];
		RwMatrixGetPos(m)->y = vp[1];
		RwMatrixGetPos(m)->z = vp[2];
		RwMatrixUpdate(m);
		RwFrameUpdateObjects(RwCameraGetFrame(Scene.camera));
		RwFrameOrthoNormalize(RwCameraGetFrame(Scene.camera));
		const CVector viewPosition(vp[0], vp[1], vp[2]);
		// Put the game camera on the same frame. Position alone was not
		// enough: m_cameraMatrix is the inverse of this matrix and every
		// IsSphereVisible in the game tests against it, so with a stale
		// orientation the frustum belonged to the chase camera. That is
		// what cut holes in the sea for anyone looking off the nose of a
		// helicopter. CCamera::Process rebuilds this every frame from the
		// active cam, so writing it here only affects rendering.
		TheCamera.GetMatrix().GetRight() =
			CVector(-vr[0], -vr[1], -vr[2]);
		TheCamera.GetMatrix().GetForward() =
			CVector(va[0], va[1], va[2]);
		TheCamera.GetMatrix().GetUp() =
			CVector(vu[0], vu[1], vu[2]);
		TheCamera.GetMatrix().GetPosition() = viewPosition;
		CRenderer::SetVrViewCameraPosition(viewPosition);
		TheCamera.CalculateDerivedValues();
		TheCamera.m_viewMatrix.Update();
	}
}

static void
UpdateQuestVehicleSeatRecenter(CPlayerPed *player, bool seatReady, bool postPhysics)
{
	CVehicle *vehicle = player != nil && player->InVehicle() ?
		player->m_pMyVehicle : nil;
	int seat = -1;
	if(vehicle != nil){
		if(vehicle->pDriver == player)
			seat = 0;
		else
			for(int i = 0; i < (int)ARRAY_SIZE(vehicle->pPassengers); i++)
				if(vehicle->pPassengers[i] == player){
					seat = i+1;
					break;
				}
	}
	if(gVehicleSeatRecenter.Update(player, vehicle, seat, seatReady,
	   postPhysics, xrvk::hasTrackedGameplayHeadPose())){
		// A basis-mode change alone can latch a stale XR position and misses
		// seat changes that retain that mode. Relatch once at a completed seat
		// with fresh tracking, then apply the ordinary calibrated anchor below.
		// Subsequent leaning and wheel grabs keep their basis.
		androidgame::VrRecenterView();
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
		ALOG("vehicle seat recentered model=%d seat=%d", vehicle->GetModelIndex(), seat);
#endif
	}
}

// Decides whether this frame plays from inside the character's head and, if
// so, anchors the view there. Menus, cutscenes and widescreen sequences keep
// the regular camera anchor -- they are flat content and the cinema treatment
// comes with the full VR layer port.
//
// Called twice per frame: from CapturePad so the stick rotation has a fresh
// view yaw, and again right before the scene renders (after physics) so the
// anchor position is this frame's, not last frame's -- anchoring on the
// pre-physics position made the view trail a moving car into the seat back.
void
VrUpdateFirstPersonAnchor(bool postPhysics)
{
	// Cleared here rather than where it is set: every ped tests this
	// pointer in PreRender, and a scene that ends without clearing it
	// leaves whoever lands on that address walking around headless.
	gCutsceneCameraActor = nil;
	CPlayerPed *player = FindPlayerPed();
	const bool remoteMode =
		CWorld::Players[CWorld::PlayerInFocus].IsPlayerInRemoteMode();
	const bool remoteChase = VrRemoteChaseActive(remoteMode);
	// Entry and exit animations keep the reference frame on the ped, as the
	// desktop build does, so the view turns with Tommy. Third person is off
	// for the same window: riding the chase camera while the game slides it
	// between its vehicle and on-foot positions threw the view down from
	// above on every exit.
	const PedState playerVehicleState =
		player != nil ? player->GetPedState() : PED_NONE;
	const bool trainPassenger = OculusVR::IsQuestTrainPassenger();
	const bool trainCinematic = OculusVR::IsQuestTrainCinematic();
	const bool vehicleTransition = player != nil &&
		(playerVehicleState == PED_OPEN_DOOR ||
		 playerVehicleState == PED_CARJACK ||
		 playerVehicleState == PED_ENTER_CAR ||
		 playerVehicleState == PED_STEAL_CAR ||
		 playerVehicleState == PED_EXIT_CAR ||
		 playerVehicleState == PED_DRAG_FROM_CAR ||
		 playerVehicleState == PED_ENTER_TRAIN ||
		 playerVehicleState == PED_EXIT_TRAIN);
	VrBodyIK::SetVehicleTransition(vehicleTransition);

	// Body IK owns cached model-space torso/shoulder/arm references. Entering a
	// vehicle can replace/repose Claude without the on-foot PreRender path ever
	// running, so reset from this always-running VR state seam instead.
	// Reset once when vehicle ownership starts, and once again when Claude is
	// fully back on foot. Baked wrist calibration is restored by VrBodyIK on
	// the next on-foot frame.
	static CPlayerPed *ikVehicleStatePlayer;
	static bool ikVehicleStateValid;
	static bool ikVehicleOwned;
	if(ikVehicleStatePlayer != player){
		ikVehicleStatePlayer = player;
		ikVehicleStateValid = false;
	}
	const bool vehicleOwnsIkState =
		player != nil && player->InVehicle() && !vehicleTransition;
	if(!ikVehicleStateValid){
		ikVehicleOwned = vehicleOwnsIkState;
		ikVehicleStateValid = true;
	}else if(ikVehicleOwned != vehicleOwnsIkState){
		ikVehicleOwned = vehicleOwnsIkState;
		VrBodyIK::ResetVehicleTransition();
		ALOG("[IK] vehicle transition reset: %s",
			ikVehicleOwned ? "ENTER/VEHICLE" : "RETURN_ON_FOOT");
	}

	// THIRD PERSON vehicle view: leave the immersive seat entirely and let
	// the stock chase camera drive the stereo view, the same way the RC
	// missions already play. Everything downstream follows: the animated
	// Claude and the vehicle are drawn (the body is hidden only in first
	// person), IMMERSIVE/MOTION driving deactivates because it requires the
	// first-person environment, so the controls fall back to DEFAULT, and no
	// seat offset applies because there is no seat anchor.
#ifdef GTA_VR_WEAPONS
	const bool thirdPersonVehicle = player != nil && player->InVehicle() &&
		player->m_pMyVehicle != nil && !vehicleTransition &&
		OculusVR::IsQuestVehicleThirdPerson();
#else
	const bool thirdPersonVehicle = false;
#endif
	const bool wantFirstPerson =
		gGameState == GS_PLAYING_GAME &&
		!trainCinematic &&
		player != nil &&
		!remoteMode &&
		!FrontEndMenuManager.m_bMenuActive &&
		!CGame::playingIntro &&
		!CCutsceneMgr::IsCutsceneProcessing() &&
		!CCutsceneMgr::IsRunning() &&
		(!TheCamera.m_WideScreenOn || trainPassenger ||
		 (ModelSets::IsModernActive() && PlayerKnockedDown(player)));
	const bool xboxSkinnedPlayer = wantFirstPerson && !thirdPersonVehicle &&
		ModelSets::IsModernActive() && player->m_rwObject && IsClumpSkinned(player->GetClump());
	const bool xboxKnockdown = xboxSkinnedPlayer && PlayerKnockedDown(player);
	const bool xboxCarEntry = xboxSkinnedPlayer &&
		(playerVehicleState==PED_OPEN_DOOR || playerVehicleState==PED_CARJACK ||
		 playerVehicleState==PED_ENTER_CAR || playerVehicleState==PED_STEAL_CAR);
	static CPlayerPed *entryCameraPlayer;
	static bool entryCameraActive;
	if(xboxCarEntry && (!entryCameraActive || entryCameraPlayer!=player)){
		// Relatch current physical facing once. The next native bone anchor
		// starts looking along the animation even if entry began turned around.
		rw::vulkan::setFirstPersonAnchor(nil,0.0f,0,0);
	}
	entryCameraPlayer=player;entryCameraActive=xboxCarEntry;
	rw::vulkan::setFirstPersonPositionLocked(remoteChase || (wantFirstPerson &&
		((trainPassenger && (player->InVehicle() ||
		  (ModelSets::IsModernActive() && playerVehicleState==PED_EXIT_TRAIN))) ||
		 xboxCarEntry || (xboxKnockdown && androidgame::VrXboxKnockdownLockEnabled()))));
	// Height locking is strictly for dedicated button crouch (on both Classic
	// and Original Xbox rigs) so physically crouching while button-crouched
	// cannot stack additional downward camera/body movement. Never lock HMD
	// height during physical IRL crouch or standing back up drags the world
	// along with the player and traps the crouch state.
	rw::vulkan::setFirstPersonHeightLocked(wantFirstPerson && !thirdPersonVehicle &&
		!player->InVehicle() &&
		player->bIsDucking && androidgame::VrButtonCrouchActive() && !xboxKnockdown);

	// A cinematic cutscene is rendered in stereo from the director camera.
	// It has to go through the same first-person machinery as gameplay:
	// coronas, headlights and the sky all project against the RenderWare
	// camera, and with that camera left on the director's frame while the
	// eyes moved with the head, they slid across the view in 2D.
	const bool cinematicCutscene = !wantFirstPerson &&
		(trainCinematic || androidgame::VrCutsceneMode() != 0) &&
		gGameState == GS_PLAYING_GAME && player != nil &&
		!FrontEndMenuManager.m_bMenuActive &&
		!FrontEndMenuManager.m_bGameNotLoaded &&
		!CGame::playingIntro &&
		(trainCinematic || CCutsceneMgr::IsRunning() ||
		 CCutsceneMgr::IsCutsceneProcessing() ||
		 TheCamera.m_WideScreenOn);
	gVrFirstPersonActive = wantFirstPerson || cinematicCutscene;
	static CPlayerPed *knockdownPlayer;
	static CVector knockdownRoot(0,0,0);
	static bool knockdownHeadingLatched;
	static bool knockdownHeadingValid;
	static bool knockdownFrameValid;
	static uint32 knockdownFrame;
	static float knockdownBaseYaw, lastOnFootYaw;
	const bool knockdownContext = wantFirstPerson && !player->InVehicle() &&
		player->m_rwObject && !player->DyingOrDead() && !vehicleTransition;
	if(!knockdownContext || knockdownPlayer != player ||
	   (player->GetPosition()-knockdownRoot).MagnitudeSqr() > 25.0f)
	{
		gKnockdownView.Reset();
		gCrouchView.Reset();
		knockdownHeadingLatched = false;
		knockdownHeadingValid = false;
		knockdownFrameValid = false;
	}
	knockdownPlayer = player;
	if(player) knockdownRoot = player->GetPosition();
	gVrPlayerEntity = (CEntity*)player;
	gVrInVehicle = wantFirstPerson && player->InVehicle() &&
		!vehicleTransition &&
		player->m_pMyVehicle != nil &&
		!thirdPersonVehicle;
	{
		float cabinOcc = 0.0f;
		if(gVrInVehicle && player->m_pMyVehicle != nil &&
		   !player->m_pMyVehicle->IsBoat() && !player->m_pMyVehicle->IsBike()){
			CVehicle *veh = player->m_pMyVehicle;
			const int model = veh->GetModelIndex();
			const bool openTop =
				model == MI_BANSHEE || model == MI_BFINJECT ||
				model == MI_STALLION || model == MI_DODO ||
				(veh->pHandling != nil && (veh->pHandling->Flags & HANDLING_NO_DOORS) != 0);
			int missingDoors = 0;
			int ajarDoors = 0;
			bool windscreenBroken = false;
			if(veh->IsCar()){
				CAutomobile *car = static_cast<CAutomobile *>(veh);
				const eDoors checkDoors[4] = {
					DOOR_FRONT_LEFT, DOOR_FRONT_RIGHT, DOOR_REAR_LEFT, DOOR_REAR_RIGHT
				};
				const eCarNodes doorNodes[4] = {
					CAR_DOOR_LF, CAR_DOOR_RF, CAR_DOOR_LR, CAR_DOOR_RR
				};
				for(int d = 0; d < 4; ++d){
					if(d >= 2 && car->m_aCarNodes[doorNodes[d]] == nil)
						continue;
					const int32 status = car->Damage.GetDoorStatus(checkDoors[d]);
					if(status == DOOR_STATUS_MISSING){
						++missingDoors;
					}else if(status == DOOR_STATUS_SWINGING ||
					         car->Doors[checkDoors[d]].GetAngleOpenRatio() > 0.12f){
						++ajarDoors;
					}
				}
				windscreenBroken =
					car->Damage.GetPanelStatus(VEHPANEL_WINDSCREEN) != PANEL_STATUS_OK;
			}
			cabinOcc = QuestAudioDsp::ComputeVehicleCabinOcclusion(
				!openTop, missingDoors, ajarDoors, windscreenBroken);
		}
		QuestAudio::SetCabinOcclusionAmount(cabinOcc);
	}
	UpdateQuestVehicleSeatRecenter(player,
		gVrInVehicle && !trainPassenger && !vehicleTransition && playerVehicleState == PED_DRIVING &&
		!FrontEndMenuManager.m_bGameNotLoaded && !FrontEndMenuManager.m_bWantToRestart &&
		!FrontEndMenuManager.m_bWantToLoad && !androidgame::VrMenuConsumesInput() &&
		player->m_rwObject != nil && !player->DyingOrDead() &&
		player->m_pFrames[PED_HEAD] != nil, postPhysics);
	// Match the desktop policy: DEFAULT driving uses the original animated
	// vehicle occupant, while on-foot VR and IMMERSIVE/MOTION driving replace
	// Claude with tracked hands.  CRenderer and CPed both consume this flag, so
	// decide it once here instead of letting their early Vulkan exits hide the
	// DEFAULT occupant unconditionally.
// Dying is the one moment on foot when the camera leaves the head and
// looks back at Claude. Hiding him then plays the shot over empty
// pavement, so he is drawn from the blow that kills him.
	gVrCameraInsidePlayerHead =
		wantFirstPerson && !thirdPersonVehicle &&
		player != nil && player->m_rwObject != nil &&
		!player->DyingOrDead() && QuestPlayerRig::HasCameraPose(player);
#ifdef GTA_VR_WEAPONS
	// Disabling VR hands also hides Claude during first-person gameplay,
	// regardless of body IK or driving mode. Native vehicle transitions own the
	// animated body. Train passengers retain their body in both camera modes.
	// Cutscenes, death and third-person views are outside the head. Other gameplay retains the
	// on-foot and vehicle body IK policies when hands are enabled.
	const bool vehicleBodyIK =
		gVrInVehicle && androidgame::VrVehicleBodyIKEnabled();
	gVrHidePlayerBody = !trainPassenger && gVrCameraInsidePlayerHead &&
		!vehicleTransition &&
		(!OculusVR::AreTrackedHandsEnabled() ||
		 (!gVrInVehicle && !androidgame::VrBodyIKEnabled() &&
		  !androidgame::VrKnockdownPresentationActive()) ||
		 (gVrInVehicle && OculusVR::IsImmersiveDrivingActive() && !vehicleBodyIK));
#else
	gVrHidePlayerBody = gVrCameraInsidePlayerHead;
#endif

	static CPlayerPed *trainAnchorPlayer;
	static CVehicle *trainAnchorVehicle;
	static bool trainAnchorLatched;
	static CVector trainEyeLocal, trainForwardLocal;
	static uint32 trainTurnFrame;
	static bool trainTurnFrameValid;
	static float trainTurnStartYaw, trainTurnElapsed;
	CVehicle *passengerCarriage = trainPassenger ? player->m_pMyVehicle : nil;
	if(trainAnchorPlayer != player || trainAnchorVehicle != passengerCarriage ||
	   !trainPassenger || playerVehicleState == PED_EXIT_TRAIN ||
	   FrontEndMenuManager.m_bWantToRestart || FrontEndMenuManager.m_bWantToLoad ||
	   FrontEndMenuManager.m_bGameNotLoaded){
		trainAnchorPlayer = player;
		trainAnchorVehicle = passengerCarriage;
		trainAnchorLatched = false;
		trainTurnFrameValid = false;
	}

	// Verbatim port of the desktop VR base camera (RenderVrStereoFrame in
	// main.cpp): the anchor is the player's HEAD BONE -- animated, seated in
	// vehicles by the sitting animation, updated after physics -- nudged
	// 0.12m forward, oriented by the ped's own basis. The desktop's numbers,
	// nothing reinvented. During death/respawn, or when the clump is gone,
	// the regular game camera takes over, exactly as the desktop does.
	if(wantFirstPerson && player->m_rwObject != nil &&
	   !player->DyingOrDead() && QuestPlayerRig::HasCameraPose(player)){
		CVector animatedTransitionHead;
		CVector animatedTransitionForward;
		const bool animatedTransitionPose = !gVrInVehicle &&
			vehicleTransition && GetAnimatedPedHeadPose(
				player, &animatedTransitionHead,
				&animatedTransitionForward);
		CVector forward = animatedTransitionPose ?
			animatedTransitionForward : player->GetForward();
		forward.Normalise();
		// Keep the controller/head-relative movement modes active even during
		// vehicle entry/exit so the OpenXR play-space anchor yaw never snaps
		// when Claude turns toward the car door.
		const bool headModeOnFoot = !gVrInVehicle && !thirdPersonVehicle &&
			(androidgame::VrUsesHeadRelativeMovement() ||
			 androidgame::VrUsesExperimentalHeadTurning());
		if(headModeOnFoot){
			CVector cameraUp = player->GetUp();
			cameraUp.Normalise();
			CVector cameraForward =
				TheCamera.Cams[TheCamera.ActiveCam].Front;
			cameraForward -= cameraUp*DotProduct(cameraForward, cameraUp);
			if(cameraForward.MagnitudeSqr() > 0.000001f){
				cameraForward.Normalise();
				forward = cameraForward;
			}
		}
		CVector horizontalForward = forward;
		horizontalForward.z = 0.0f;
		if(horizontalForward.MagnitudeSqr() > 0.0001f){
			horizontalForward.Normalise();

			// PlayerControlZelda derives on-foot movement from
			// TheCamera.Orientation.  With the frame welded to the body the
			// stock chase-camera heading is the wrong reference (it turns
			// "forward" by 90 degrees), so it is replaced here. In the head
			// modes above the frame IS the gameplay camera, so the stock
			// value is the correct reference and must be left alone -- the
			// desktop build never writes it either.
			// Renderer anchor keeps its standard atan2(y, x) convention;
			// the game camera uses atan2(x, y).
			if(!gVrInVehicle && !headModeOnFoot)
				TheCamera.Orientation =
					Atan2(horizontalForward.x, horizontalForward.y);
		}

		CVector head(0.0f, 0.0f, 0.0f);
		if(!gVrInVehicle){
			if(animatedTransitionPose){
				// Door opening, carjacking and entering use the original authored
				// head/neck motion. Anchor to that live skinned head, not the stable
				// standing neck latch, which intentionally suppresses animation bob.
				head = animatedTransitionHead + CVector(0.0f, 0.0f, 0.040f);
			}else{
				CVector up = player->GetUp();
				up.Normalise();
				CVector baseRoot = player->GetPosition();
				if(vehicleTransition){
					RwFrame *waistFrame = QuestPlayerRig::RigidTransitionWaist(player);
					if(waistFrame != nil){
						const RwV3d &waistLocal = RwFrameGetMatrix(waistFrame)->pos;
						baseRoot = player->GetMatrix() * CVector(waistLocal.x, waistLocal.y, waistLocal.z);
					}
				}
				if(player->bIsDucking && !OculusVR::AreTrackedHandsEnabled()){
					head = baseRoot + up * 0.32f;
				}else{
					head = baseRoot + up * 0.68f;
				}
				const float seatedHeightOffset =
					(androidgame::VrSeatedModeEnabled() ? 0.35f : 0.0f) +
					androidgame::VrSeatedHeightOffsetMeters();
				if(seatedHeightOffset != 0.0f)
					head += up * seatedHeightOffset;
			}
		}else{
			player->m_pedIK.GetComponentPosition(head, PED_HEAD);
		}
		if(gVrInVehicle && player->m_pMyVehicle->IsBike()){
			static CVehicle *seatVehicle;
			static CVector seatLocal;
			static bool seatLatched;
			static bool seatBodyIKMode;
			CVehicle *bike = player->m_pMyVehicle;

#ifdef GTA_VR_WEAPONS
			const bool bikeBodyIK = VrBodyIK::VehicleEnabled();
#else
			const bool bikeBodyIK = false;
#endif

			if(seatVehicle != bike || seatBodyIKMode != bikeBodyIK){
				seatVehicle = bike;
				seatBodyIKMode = bikeBodyIK;
				seatLatched = false;
			}

			if(bikeBodyIK){
				// TRUE attachment: ask Body IK for the exact neck anchor it
				// derived from the same transformed skeleton the renderer uses.
				// No second local-space reconstruction exists in camera code.
				CVector stableNeck;
				if(VrBodyIK::GetVehicleNeckWorld(player, &stableNeck)){
					head = stableNeck+
						bike->GetForward()*0.060f+
						bike->GetUp()*0.180f;
				}else{
					// First-frame fallback before the body solver has published
					// its motorcycle neck. Never add lateral correction.
					head = ((player->GetNodePosition(PED_TORSO) + player->GetNodePosition(PED_HEAD)) * 0.5f)+
						bike->GetForward()*0.060f+
						bike->GetUp()*0.180f;
				}
			}else{
				// Historical non-IK motorcycle path: latch PED_HEAD directly
				// in motorcycle space.
				const CVector delta = head-bike->GetPosition();
				const CVector candidate(
					DotProduct(delta, bike->GetRight()),
					DotProduct(delta, bike->GetForward()),
					DotProduct(delta, bike->GetUp()));

				if(!seatLatched && Abs(candidate.x) < 1.2f &&
				   Abs(candidate.y) < 2.5f &&
				   candidate.z > -0.5f && candidate.z < 2.5f){
					seatLocal = candidate;
					seatLatched = true;
				}

				if(seatLatched)
					head =
						bike->GetPosition()+
						bike->GetRight()*seatLocal.x+
						bike->GetForward()*seatLocal.y+
						bike->GetUp()*seatLocal.z;
			}
		}
		CVector nudge = forward;
		if(headModeOnFoot || (!gVrInVehicle && androidgame::VrBodyIKEnabled())){
			// In the head modes or when Body IK aligns the upper torso to the HMD,
			// follow the headset's horizontal view direction for the 0.12m eye nudge
			// so turning the ped or pitching the head down does not pull the eye into the neck.
			float vrForward[3];
			if(androidgame::VrGetViewBasis(nil, nil, nil, vrForward)){
				CVector horizVrForward(vrForward[0], vrForward[1], 0.0f);
				if(horizVrForward.MagnitudeSqr() > 0.0001f){
					horizVrForward.Normalise();
					nudge = horizVrForward;
				}else{
					nudge = CVector(vrForward[0], vrForward[1], vrForward[2]);
				}
			}
		}
		if(!gVrInVehicle){
			head += nudge * 0.12f;
		}else{
#ifdef GTA_VR_WEAPONS
			const bool exactBikeNeckCamera =
				player->m_pMyVehicle != nil &&
				player->m_pMyVehicle->IsBike() &&
				VrBodyIK::VehicleEnabled();
#else
			const bool exactBikeNeckCamera = false;
#endif
			// Motorcycle Sitting Body IK already places the eye directly from
			// the same transformed neck used by the visible body. Do not apply
			// the old generic 12 cm vehicle nudge afterward; depending on the
			// current view basis it was pushing the camera sideways/back away
			// from the neck.
			if(!exactBikeNeckCamera)
				head += nudge * 0.12f;
		}
		if(thirdPersonVehicle){
			// Ride the stock chase camera instead of a seat: its position
			// and heading, but through the first-person machinery, so the
			// basis stays yaw-only (level horizon), the eye field of view is
			// applied, and everything projecting against the game camera --
			// coronas, headlights, sprites -- lands where the world is.
			CVector chaseForward = TheCamera.Cams[TheCamera.ActiveCam].Front;
			chaseForward.z = 0.0f;
			if(chaseForward.MagnitudeSqr() > 0.0001f){
				chaseForward.Normalise();
				forward = chaseForward;
			}
			head = TheCamera.GetPosition();
		}
#ifdef GTA_VR_WEAPONS
		if(gVrInVehicle){
			const bool lockedBikeBodyCamera =
				player->m_pMyVehicle != nil &&
				player->m_pMyVehicle->IsBike() &&
				VrBodyIK::VehicleEnabled();

			// The motorcycle Body IK camera is already built directly from the
			// visible neck in the bike frame. Do NOT run the generic vehicle
			// seat calibration afterward; it can vertically/fore-aft shift the
			// eye away from that visible neck again.
			if(!lockedBikeBodyCamera){
				CMatrix vehicleView = player->GetMatrix();
				vehicleView.GetPosition() = head;
				OculusVR::ApplyQuestVehicleViewOffset(&vehicleView);
				head = vehicleView.GetPosition();
			}
		}
#endif

		if(trainPassenger && gVrInVehicle){
			CVehicle *train = player->m_pMyVehicle;
			if(!trainAnchorLatched){
				// The entry callback enables occupancy before the next native
				// lineup. The marker is already inside: the native -1.5m root
				// offset is compensated by its train animation, not by the camera.
				CVehicleModelInfo *model = (CVehicleModelInfo*)CModelInfo::GetModelInfo(train->GetModelIndex());
				int slot = TRAIN_POS_LEFT_ENTRY;
				for(int i = TRAIN_POS_LEFT_ENTRY; i <= TRAIN_POS_RIGHT_ENTRY; ++i)
					if(train->pPassengers[i] == player) slot = i;
				trainEyeLocal = model->m_positions[slot];
				trainEyeLocal.z += 0.88f;
				const CMatrix inverse = Invert(train->GetMatrix());
				trainForwardLocal = Multiply3x3(inverse, player->GetForward());
				trainTurnStartYaw = Atan2(trainForwardLocal.y, trainForwardLocal.x);
				trainTurnElapsed = 0.0f;
				// Commit after simulation has lined the ped up in the carriage.
				trainAnchorLatched = postPhysics;
			}
			// Follow the posed neck, including the train animation's root offset.
			// A carriage marker is only a fallback while the skeleton streams in.
			CVector neck, neckForward;
			if(GetAnimatedPedHeadPose(player, &neck, &neckForward))
				trainEyeLocal = Invert(train->GetMatrix()) * neck;
			// Settle toward the boarding-side windows once over 300 ms.
			// Headset rotation remains additive; sticks never steer this anchor.
			if(postPhysics && (!trainTurnFrameValid || trainTurnFrame != CTimer::GetFrameCounter())){
				trainTurnFrame = CTimer::GetFrameCounter();
				trainTurnFrameValid = true;
				const float dt = CTimer::GetIsPaused() ? 0.0f : CTimer::GetTimeStep()/50.0f;
				trainTurnElapsed = clamp(trainTurnElapsed+dt, 0.0f, 0.3f);
				const float t = trainTurnElapsed/0.3f;
				const float blend = t*t*(3.0f-2.0f*t);
				const float outsideYaw = trainEyeLocal.x < 0.0f ? 3.14159265f : 0.0f;
				const float yaw = trainTurnStartYaw +
					VrKnockdownView::Wrap(outsideYaw-trainTurnStartYaw)*blend;
				trainForwardLocal = CVector(Cos(yaw), Sin(yaw), 0.0f);
			}
			if(ModelSets::IsModernActive() && player->m_rwObject && IsClumpSkinned(player->GetClump())){
				// The skinned entry animation already performed the window turn.
				// Continue its final heading instead of starting a second turn.
				trainForwardLocal=CVector(trainEyeLocal.x<0.0f ? -1.0f : 1.0f,0,0);
			}
			head = train->GetMatrix() * trainEyeLocal;
			forward = Multiply3x3(train->GetMatrix(), trainForwardLocal);
			forward.Normalise();
			const CVector eyeRight = CrossProduct(forward, train->GetUp());
			head += train->GetUp()*0.04f + forward*0.07f + eyeRight*0.02f;
		}

		// Visible hands/body opt into following the authored crouch head. Keep the
		// ordinary standing anchor underneath the easing so stand-up/jump/move
		// recovery cannot introduce a second fixed-height camera jump.
		const bool followCrouch = knockdownContext &&
			OculusVR::AreTrackedHandsEnabled() &&
			!PlayerKnockedDown(player) && !gKnockdownView.active;
		CVector crouchHead, crouchForward;
		bool crouchPosed = followCrouch && player->bIsDucking &&
			GetAnimatedPedHeadPose(player, &crouchHead, &crouchForward);
		if(followCrouch && player->bIsDucking && !crouchPosed){
			player->m_pedIK.GetComponentPosition(crouchHead, PED_HEAD);
			crouchPosed = true;
		}
		const CVector crouchOffset = crouchPosed ?
			CVector(0.0f, 0.0f, crouchHead.z + 0.08f - head.z) : CVector(0,0,0);
		head += gCrouchView.Update(followCrouch,
			player->bIsDucking && !androidgame::VrPhysicalCrouchActive(),
			crouchPosed, postPhysics, CTimer::GetFrameCounter(),
			CTimer::GetIsPaused() ? 0.0f : CTimer::GetTimeStep()/50.0f,
			crouchOffset);

		bool knockdownBasis = false;
		if(knockdownContext){
			CVector animatedHead, animatedForward;
			const bool down = PlayerKnockedDown(player);
			const bool gettingUp = player->GetPedState() == PED_GETUP;
			bool posed = down && GetAnimatedPedHeadPose(player,
				&animatedHead, &animatedForward);
			if(down && !posed && player->m_pFrames[PED_HEAD]){
				player->m_pedIK.GetComponentPosition(animatedHead, PED_HEAD);
				animatedForward = player->GetForward();
				animatedForward.z = 0.0f;
				if(animatedForward.MagnitudeSqr() > 0.0001f){
					animatedForward.Normalise();
					posed = true;
				}
			}
			const bool tilt = androidgame::VrKnockdownTiltEnabled() || PlayerUsingFallView(player);
			const float normalYaw = Atan2(forward.y, forward.x);
			if(!knockdownHeadingValid){
				lastOnFootYaw = normalYaw;
				knockdownHeadingValid = true;
			}
			if(down && !knockdownHeadingLatched){
				knockdownBaseYaw = lastOnFootYaw;
				knockdownHeadingLatched = true;
			}
			if(!down && !gKnockdownView.active){
				lastOnFootYaw = normalYaw;
				knockdownHeadingLatched = false;
			}
			if(posed){
				// PreRender collapses the head basis to hide its skin. Read the
				// uncollapsed torso for facing; a face-up/down torso can have a
				// vertical forward axis, in which case retain our current yaw.
				RpHAnimHierarchy *hier = GetPosedHeadHierarchy(player);
				const int torso = hier ? RpHAnimIDGetIndex(hier, BONE_torso) : -1;
				if(torso >= 0){
					const RwV3d &axis = RpHAnimHierarchyGetMatrixArray(hier)[torso].up;
					animatedForward = CVector(axis.x, axis.y, 0);
					if(animatedForward.MagnitudeSqr() < 0.04f){
						const float yaw = knockdownBaseYaw+gKnockdownView.yaw;
						animatedForward = CVector(Cos(yaw), Sin(yaw), 0);
					}else animatedForward.Normalise();
				}
			}
			CVector targetOffset(0,0,0);
			float targetYaw = VrKnockdownView::Wrap(normalYaw-knockdownBaseYaw);
			float targetPitch = 0.0f, targetRoll = 0.0f;
			if(posed){
				// The authored skeleton owns the fall, independently of Body IK.
				// A small eye lift avoids sitting exactly on the head surface.
				targetOffset = animatedHead+CVector(0,0,0.08f)+animatedForward*0.04f-head;
				targetYaw = VrKnockdownView::Limit(VrKnockdownView::Wrap(
					Atan2(animatedForward.y, animatedForward.x)-
					knockdownBaseYaw), -1.04719755f, 1.04719755f);
				if(tilt){
					CVector bodyUp = animatedHead-player->GetNodePosition(PED_MID);
					if(bodyUp.MagnitudeSqr() > 0.0001f){
						bodyUp.Normalise();
						CVector side = CrossProduct(animatedForward, CVector(0,0,1));
						targetPitch = VrKnockdownView::Limit(-asinf(VrKnockdownView::Limit(
							DotProduct(bodyUp, animatedForward), -1.0f, 1.0f)), -0.43633231f, 0.43633231f);
						targetRoll = VrKnockdownView::Limit(asinf(VrKnockdownView::Limit(
							DotProduct(bodyUp, side), -1.0f, 1.0f)), -0.34906585f, 0.34906585f);
					}
				}
			}
			// Return heading while the authored get-up still owns the skeleton,
			// instead of waiting until the player can already turn and walk.
			if(gettingUp)
				targetYaw = VrKnockdownView::Wrap(normalYaw-knockdownBaseYaw);
			if(postPhysics && (!knockdownFrameValid ||
			   knockdownFrame != CTimer::GetFrameCounter())){
				knockdownFrame = CTimer::GetFrameCounter();
				knockdownFrameValid = true;
				gKnockdownView.Update(down && posed,
					CTimer::GetIsPaused() ? 0.0f : CTimer::GetTimeStep()/50.0f,
					targetOffset, targetYaw, targetPitch, targetRoll, gettingUp);
			}
			if(gKnockdownView.active){
				head += gKnockdownView.offset;
				const float yaw = knockdownBaseYaw+gKnockdownView.yaw;
				forward = CVector(Cos(yaw), Sin(yaw), 0);
				// Protect the anchor both from the floor and from surfaces between
				// the animated neck and the smoothed eye. Never collide with Claude.
				bool found = false;
				const float ground = CWorld::FindGroundZFor3DCoord(head.x, head.y, head.z+0.3f, &found);
				if(found && head.z < ground+0.12f) head.z = ground+0.12f;
				CColPoint contact;
				CEntity *hit = nil, *savedIgnore = CWorld::pIgnoreEntity;
				CWorld::pIgnoreEntity = player;
				CVector neck = posed ? animatedHead+CVector(0,0,0.12f) : head;
				if(CWorld::ProcessLineOfSight(neck, head, contact, hit,
				   true, true, false, true, true, false, false))
					head = contact.point+contact.normal*0.12f;
				CWorld::pIgnoreEntity = savedIgnore;
				// Continue the basis until its tilt has eased out, even if the
				// player switches the option off during recovery.
				if(tilt || fabsf(gKnockdownView.pitch)+fabsf(gKnockdownView.roll) > 0.0001f){
					CVector side = CrossProduct(forward, CVector(0,0,1));
					CVector tiltedForward = forward*Cos(gKnockdownView.pitch)+
						CVector(0,0,1)*Sin(gKnockdownView.pitch);
					CVector up = CrossProduct(side, tiltedForward);
					CVector tiltedSide = side*Cos(gKnockdownView.roll)+up*Sin(gKnockdownView.roll);
					up = CrossProduct(tiltedSide, tiltedForward);
					rw::vulkan::setFirstPersonAnchorBasis(&head.x, &tiltedSide.x,
						&up.x, &tiltedForward.x, yaw, 1, true);
					knockdownBasis = true;
				}
			}
		}
		bool fullVehicleBasis = knockdownBasis;
		CVector boneHead, boneRight, boneUp, boneForward;
		const bool exactBoneCamera = !thirdPersonVehicle &&
			VrBodyIK::GetCameraHeadPose(player, &boneHead, &boneRight,
				&boneUp, &boneForward, postPhysics);
		if(exactBoneCamera){
			static QuestHeadAttachment::ComfortAnchor comfortableHead;
			const bool xboxPhysicalCrouchCam = player->bIsDucking &&
				androidgame::VrPhysicalCrouchActive() &&
				!gVrInVehicle && !vehicleTransition && !PlayerKnockedDown(player);
			const bool xboxButtonCrouchCam = player->bIsDucking &&
				!androidgame::VrPhysicalCrouchActive() &&
				!gVrInVehicle && !vehicleTransition && !PlayerKnockedDown(player);
			const bool routineHeadMotion = !vehicleTransition &&
				!PlayerKnockedDown(player) && !xboxButtonCrouchCam && !xboxPhysicalCrouchCam &&
				playerVehicleState != PED_JUMP && (!gVrInVehicle || trainPassenger);
			head = trainPassenger && gVrInVehicle ? boneHead : comfortableHead.Position(player, player->GetClump(),
				player->InVehicle() ? player->m_pMyVehicle : nil,
				player->GetMatrix(), boneHead, androidgame::VrHeadBobbingEnabled(),
				routineHeadMotion, postPhysics,
				xboxButtonCrouchCam,
				playerVehicleState == PED_JUMP && !gVrInVehicle && !vehicleTransition && !PlayerKnockedDown(player),
				xboxPhysicalCrouchCam);
			// Animation head roll/nods/look-arounds never steer the HMD.
			// Use the locomotion/carrier frame; the headset owns head rotation.
			// Preserve the train's carriage-relative boarding-side window turn.
			// Passenger entity forward need not match the skinned standing pose.
			CVector heading = trainPassenger && gVrInVehicle ? forward : player->GetForward(), vertical(0,0,1);
			if(trainPassenger && playerVehicleState==PED_ENTER_TRAIN){
				// Follow the authored boarding turn once, with a level horizon.
				heading=boneForward;
			}else if(trainPassenger && playerVehicleState==PED_EXIT_TRAIN && player->m_pMyVehicle!=nil){
				// Exit clears the riding flag before the animation completes.
				// Keep facing away from the carriage on the occupied side;
				// entity/gameplay forward can face inward during this lineup.
				CVehicle *train=player->m_pMyVehicle;
				const CVector right=train->GetRight();
				heading=right*(DotProduct(boneHead-train->GetPosition(),right)<0.0f ? -1.0f : 1.0f);
				vertical=train->GetUp();
			}else if(gVrInVehicle && player->m_pMyVehicle != nil){
				CVehicle *carrier = player->m_pMyVehicle;
				if(!trainPassenger) heading = carrier->GetForward();
				vertical = carrier->GetUp();
				if(carrier->IsBike() && OculusVR::IsQuestBikeHorizonLocked())
					vertical = CVector(0,0,1);
			}else if(headModeOnFoot){
				heading = TheCamera.Cams[TheCamera.ActiveCam].Front;
			}
			const bool animatedCarEntry=vehicleTransition && !trainPassenger &&
				(playerVehicleState==PED_OPEN_DOOR || playerVehicleState==PED_CARJACK ||
				 playerVehicleState==PED_ENTER_CAR || playerVehicleState==PED_STEAL_CAR);
			// Entry follows the authored head until driving owns the camera.
			// Routine gait still cannot steer the HMD.
			if(!animatedCarEntry && (!PlayerKnockedDown(player) ||
			   (!androidgame::VrXboxKnockdownBoneViewEnabled() && !PlayerUsingFallView(player))))
				QuestHeadAttachment::ViewBasis(heading, vertical,
					boneRight, boneUp, boneForward);
			float eyeForward, eyeHeight, eyeSide;
			CVector eyeRight = boneRight, eyeForwardBasis = boneForward;
			if(!gVrInVehicle && !vehicleTransition && !PlayerKnockedDown(player)){
				float localYaw = 0.0f;
				rw::vulkan::getFirstPersonLocalHeadYaw(&localYaw);
				head = QuestHeadAttachment::FacingPosition(player->GetMatrix(), head,
					boneRight, boneUp, boneForward, localYaw, eyeRight, eyeForwardBasis);
			}
			// Publish the camera's pre-eye-fit anatomical target for the body
			// solver. Its solved/rendered head must never feed this value back.
			gVrOnFootSkeletonHead=head;
			androidgame::VrGetXboxHeadOffset(&eyeForward,&eyeHeight,&eyeSide);
			head += eyeForwardBasis*eyeForward + boneUp*eyeHeight + eyeRight*eyeSide;
			forward = boneForward;
			gCrouchView.Reset();
			gKnockdownView.Reset();
			rw::vulkan::setFirstPersonAnchorBasis(&head.x, &boneRight.x,
				&boneUp.x, &boneForward.x,
				Atan2(boneForward.y, boneForward.x), 1, true);
			fullVehicleBasis = true;
		}
#ifdef GTA_VR_WEAPONS
		CVehicle *viewVehicle =
			gVrInVehicle ? player->m_pMyVehicle : nil;
		if(viewVehicle && !exactBoneCamera){
			CVector vehicleForward = trainPassenger ? forward : viewVehicle->GetForward();
			// Unlocked vehicles inherit the complete authored vehicle basis.
			// Bike horizon lock preserves the bike's forward vector (including
			// pitch over hills/wheelies) and replaces only its rolled up vector
			// with world-up. Feeding both through the same basis API also keeps
			// controller/hand conversion consistent with the rendered eyes.
			const bool bikeBodyCamera =
				viewVehicle->IsBike() && VrBodyIK::VehicleEnabled();
			const bool levelBikeView =
				viewVehicle->IsBike() && !bikeBodyCamera &&
				!OculusVR::IsQuestBikeViewFollowingTilt();
			CVector vehicleUp =
				viewVehicle->IsBike() && !bikeBodyCamera &&
			 (levelBikeView || OculusVR::IsQuestBikeHorizonLocked()) ?
				CVector(0.0f, 0.0f, 1.0f) :
				viewVehicle->GetUp();
			if(levelBikeView){
				// Horizon lock takes the roll out and leaves the pitch, which
				// is most of what a jump throws at the player. Flattening the
				// forward as well leaves the seat turning with the bike and
				// nothing else.
				vehicleForward.z = 0.0f;
				if(vehicleForward.MagnitudeSqr() < 0.0001f)
					vehicleForward = viewVehicle->GetForward();
			}
			if(vehicleForward.MagnitudeSqr() > 0.0001f &&
			   vehicleUp.MagnitudeSqr() > 0.0001f){
				vehicleForward.Normalise();
				vehicleUp.Normalise();
				CVector vehicleRight =
					CrossProduct(vehicleForward, vehicleUp);
				if(vehicleRight.MagnitudeSqr() > 0.0001f){
					vehicleRight.Normalise();
					vehicleUp = CrossProduct(
						vehicleRight, vehicleForward);
					vehicleUp.Normalise();
					rw::vulkan::setFirstPersonAnchorBasis(
						&head.x, &vehicleRight.x,
						&vehicleUp.x, &vehicleForward.x,
						Atan2(vehicleForward.y,
						      vehicleForward.x), 1, trainPassenger);
					fullVehicleBasis = true;
				}
			}
		}
#endif
		if(!gVrInVehicle){
			gVrOnFootBodyAnchor = head;
			gVrOnFootBodyAnchorValid = true;
			gVrOnFootSkeletonHeadValid=exactBoneCamera;
		}else{
			gVrOnFootBodyAnchorValid = false;
			gVrOnFootSkeletonHeadValid=false;
		}
		if(!fullVehicleBasis){
			rw::vulkan::setFirstPersonAnchor(&head.x,
				Atan2(forward.y, forward.x), 1, 1, knockdownContext || trainPassenger);
		}

#ifdef GTA_VR_WEAPONS
		// CapturePad converts controller poses before physics so interactions
		// are evaluated once per game step. The anchor above is the post-
		// physics player/vehicle position used for this rendered frame. Rebase
		// only the visual hand matrices now, otherwise they trail a running
		// player or moving vehicle by one simulation step.
		if(postPhysics)
			OculusVR::RefreshQuestTrackedHandWorldPosesForRender();
#endif

		// Write the actual view into the RenderWare camera frame, as the
		// desktop BeginEye does. Everything that projects against the game
		// camera -- corona placement, vehicle interior visibility angles,
		// sprite screen mathematics -- then sees where the player really
		// looks instead of the chase camera.
		if(postPhysics){
			SyncRenderWareCameraToVrView();
		}
	}else if(remoteChase){
		// Keep the stock chase camera's pitch and position. The tracked
		// view must also reach the CPU projection used by world effects.
		const CVector &position = TheCamera.GetPosition();
		const CVector &forward = TheCamera.GetForward();
		const CVector &up = TheCamera.GetUp();
		const CVector right = CrossProduct(forward, up);
		rw::vulkan::setFirstPersonAnchorBasis(&position.x, &right.x,
			&up.x, &forward.x, Atan2(forward.y, forward.x), 1);
		gVrOnFootBodyAnchorValid = false;
		if(postPhysics)
			SyncRenderWareCameraToVrView();
	}else if(cinematicCutscene){
		CVector forward = TheCamera.Cams[TheCamera.ActiveCam].Front;
		forward.z = 0.0f;
		if(forward.MagnitudeSqr() < 0.0001f)
			forward = CVector(0.0f, 1.0f, 0.0f);
		forward.Normalise();
		CVector head = TheCamera.GetPosition();
		CVector actorHead(0.0f, 0.0f, 0.0f), actorForward;
		// Honor the camera R3 selects and L3 remembers, including the director.
		const bool usingSelectedActorHead = !trainCinematic && GetCutsceneActorHead(
			androidgame::VrCutsceneCamera(), &actorHead, &actorForward);
		if(usingSelectedActorHead){
			// Exact model profiles win. Unknown model names inherit the existing
			// PLAYER or CSPLAY configuration according to actor role, so future
			// replacements keep the calibrated framing instead of using only 4 cm.
			float sideCm = 0.0f, forwardCm = 0.0f, heightCm = 0.0f;
			GetCutsceneCameraAnchorOffset(gCutsceneCameraActor,
				&sideCm, &forwardCm, &heightCm);
			const CVector right(actorForward.y, -actorForward.x, 0.0f);
			head = actorHead + CVector(0.0f, 0.0f,
				0.040f + heightCm*0.01f) +
				right*(sideCm*0.01f) +
				actorForward*(forwardCm*0.01f);
			forward = actorForward;
		}
		rw::vulkan::setFirstPersonAnchor(&head.x,
			Atan2(forward.y, forward.x), 1, 1);
		if(postPhysics)
			SyncRenderWareCameraToVrView();
	}else{
		gVrOnFootBodyAnchorValid = false;
		rw::vulkan::setFirstPersonAnchor(nil, 0.0f, 0, 0);
	}
}

static QuestAudio::Listener gAudioListener;
static CVector gAudioListenerPosition;

void
QuestAudio::UpdateListener()
{
	// Audio is serviced after simulation but before render camera setup.
	// Refresh the anchor only: do not replace TheCamera's simulation matrix,
	// rebase render hands, or run the post-physics rendering side effects here.
	VrUpdateFirstPersonAnchor(false);
	float left[3], up[3], forward[3], position[3];
	if(!rw::vulkan::getFirstPersonViewFrame(left, up, forward, position)){
		// Theater/third-person fallback follows the game view. Derive LEFT
		// from the view axes rather than relying on the historical GetRight
		// naming or on a matrix previously overwritten by render setup.
		const CVector &f = TheCamera.GetForward();
		const CVector &u = TheCamera.GetUp();
		CVector l = CrossProduct(u, f);
		l.Normalise();
		const CVector &p = TheCamera.GetPosition();
		left[0] = l.x; left[1] = l.y; left[2] = l.z;
		forward[0] = f.x; forward[1] = f.y; forward[2] = f.z;
		up[0] = u.x; up[1] = u.y; up[2] = u.z;
		position[0] = p.x; position[1] = p.y; position[2] = p.z;
	}
	memcpy(gAudioListener.left, left, sizeof(left));
	memcpy(gAudioListener.forward, forward, sizeof(forward));
	memcpy(gAudioListener.up, up, sizeof(up));
	memcpy(gAudioListener.position, position, sizeof(position));
	gAudioListenerPosition = CVector(position[0], position[1], position[2]);
	QuestAudio::MarkListenerBaseOrientation();
}

const CVector &
QuestAudio::ListenerPosition()
{
	return gAudioListenerPosition;
}

void
QuestAudio::TranslateEntity(const CVector &world, CVector &local)
{
	const float position[3] = {world.x, world.y, world.z};
	float translated[3];
	gAudioListener.Translate(position, translated);
	local = CVector(translated[0], translated[1], translated[2]);
}

// XINPUT is off on this platform, so CPad routes through CapturePad. This is
// the same seam the desktop build uses to inject tracked-controller state.
static bool gQuestSnapTurnStickLatched;
static int gQuestFrontendVerticalDirection;
static int gQuestFrontendHorizontalDirection;

static int
UpdateQuestFrontendAxisDirection(float axis, int &latchedDirection)
{
	const float engage = 0.68f;
	const float release = 0.34f;
	if(latchedDirection == 0){
		if(axis >= engage)
			latchedDirection = 1;
		else if(axis <= -engage)
			latchedDirection = -1;
	}else if(Abs(axis) <= release){
		latchedDirection = 0;
	}else if(axis >= engage){
		latchedDirection = 1;
	}else if(axis <= -engage){
		latchedDirection = -1;
	}
	return latchedDirection;
}

static void
ApplyQuestSnapTurn(float stickX)
{
	if(!androidgame::VrUsesSnapTurn() || FindPlayerVehicle() ||
	   CWorld::Players[CWorld::PlayerInFocus].IsPlayerInRemoteMode() ||
	   gGameState != GS_PLAYING_GAME ||
	   FrontEndMenuManager.m_bGameNotLoaded ||
	   CGame::playingIntro ||
	   CCutsceneMgr::IsRunning() ||
	   CCutsceneMgr::IsCutsceneProcessing() ||
	   TheCamera.m_WideScreenOn){
		gQuestSnapTurnStickLatched = fabsf(stickX) >= 0.35f;
		return;
	}
	if(fabsf(stickX) <= 0.35f){
		gQuestSnapTurnStickLatched = false;
		return;
	}
	if(gQuestSnapTurnStickLatched || fabsf(stickX) < 0.70f)
		return;

	gQuestSnapTurnStickLatched = true;
	const float delta = -copysignf(
		DEGTORAD((float)androidgame::VrSnapTurnAngleDegrees()), stickX);
	CCam &cam = TheCamera.Cams[TheCamera.ActiveCam];
	cam.Beta += delta;
	cam.m_fTrueBeta += delta;
	cam.m_fTargetBeta += delta;
	while(cam.Beta >= PI) cam.Beta -= TWOPI;
	while(cam.Beta < -PI) cam.Beta += TWOPI;
	while(cam.m_fTrueBeta >= PI) cam.m_fTrueBeta -= TWOPI;
	while(cam.m_fTrueBeta < -PI) cam.m_fTrueBeta += TWOPI;
	while(cam.m_fTargetBeta >= PI) cam.m_fTargetBeta -= TWOPI;
	while(cam.m_fTargetBeta < -PI) cam.m_fTargetBeta += TWOPI;

	CPlayerPed *player = FindPlayerPed();
	if(player){
		player->m_fRotationCur += delta;
		player->m_fRotationDest += delta;
		player->SetHeading(player->m_fRotationCur);
	}
}

// Runs once before the game simulation, so collision sectors and AI targeting
// agree with roomscale movement. Small head leans stay within the body capsule.
static bool UpdateQuestRoomscale()
{
	CPlayerPed *player=FindPlayerPed();
	if(!gVrFirstPersonActive || !player ||
	   player->InVehicle() || !player->IsPedInControl() || PlayerKnockedDown(player) ||
	   player->bIsInTheAir || !player->bIsStanding || !player->bUsesCollision ||
	   CTimer::GetIsPaused() || androidgame::VrMenuConsumesInput() ||
	   CPad::GetPad(0)->ArePlayerControlsDisabled()) return false;
	static CPlayerPed *lastPlayer;
	static unsigned lastFrame;
	static bool sampled;
	const unsigned frame=CTimer::GetFrameCounter();
	if(sampled && lastPlayer==player && lastFrame==frame) return false;
	sampled=true;lastPlayer=player;lastFrame=frame;
	float eye[3],anchor[3];
	if(!androidgame::VrGetViewBasis(eye,nil,nil,nil) ||
	   !androidgame::VrGetOnFootBodyAnchor(anchor)) return false;
	CVector delta(eye[0]-anchor[0],eye[1]-anchor[1],0);
	const float distance=delta.Magnitude();
	if(!isfinite(distance) || distance<=0.10f || distance>2.0f) return false;
	delta*=Min(distance-0.10f,0.25f)/distance;
	const CVector original=player->GetPosition();
	CVector position=original;
	CColPoint floor;CEntity *ground=nil;
	if(!CWorld::ProcessVerticalLine(position+CVector(0,0,.3f),position.z-1.6f,
	   floor,ground,true,false,false,false,false,false,nil)) return false;
	const float clearance=position.z-floor.point.z;
	if(clearance<.4f || clearance>1.5f) return false;
	const int steps=Max(1,(int)ceilf(delta.Magnitude()/0.04f));
	const CVector increment=delta/float(steps);
	for(int step=0;step<steps;++step){
		CVector next=position+increment;
		if(!CWorld::ProcessVerticalLine(next+CVector(0,0,.3f),next.z-1.6f,
		   floor,ground,true,false,false,false,false,false,nil)) break;
		const float height=floor.point.z+clearance;
		if(height-position.z>.25f || height-position.z<-.4f || floor.normal.z<.65f) break;
		next.z=height;
		bool blocked=false;
		for(int sphere=0;sphere<3;++sphere)
			if(CWorld::TestSphereAgainstWorld(next+CVector(0,0,-.5f+sphere*.4f),
			   .3f,player,true,true,true,true,true,false)){blocked=true;break;}
		if(blocked) break;
		position=next;
	}
	if((position-original).MagnitudeSqr()<1.0e-8f) return false;
	CWorld::Remove(player);
	player->SetPosition(position);
	player->GetMatrix().UpdateRW();player->UpdateRwFrame();
	if(player->m_rwObject && IsClumpSkinned(player->GetClump()))
		player->UpdateRpHAnim();
	player->m_collPoly.valid=false;
	CWorld::Add(player);
	// Consume only horizontal displacement. Terrain steps should still raise
	// the view, and native velocity/animations remain owned by game physics.
	const CVector consumed(position.x-original.x,position.y-original.y,0);
	rw::vulkan::consumeFirstPersonRoomscale(&consumed.x);
	return true;
}

void
CapturePad(RwInt32 padID)
{
	if(padID != 0)
		return;

	VrUpdateFirstPersonAnchor(false);
	if(UpdateQuestRoomscale()) VrUpdateFirstPersonAnchor(false);

	CControllerState &state = CPad::GetPad(0)->PCTempJoyState;
	state.Clear();

	const androidgame::PadInput &in = gPadInput;
	if(androidgame::VrMenuConsumesInput())
		return;

	// Thumbstick Y is up-positive on OpenXR and down-positive in the game.
	//
	// Full deflection is 128, not the int16 range: the game divides these by
	// 128 to get a fraction. Scaling to 32767 made every axis read 256 times
	// too far, which spun the camera a full turn per frame and threw the pitch
	// past vertical -- the world appeared to tumble and the player to walk up
	// walls. The 0.3 deadzone and the leave-alone-when-inside behaviour match
	// the desktop skeletons in glfw.cpp and win.cpp.
	// Configurable radial deadzone with smooth [0,1] rescaling and optional
	// expo curve removes the legacy 0 -> 38/128 slow-walk jump at the deadzone
	// edge. Southpaw mode swaps movement and turning/look sticks.
	const float stickDeadzone = androidgame::VrStickDeadzone();
	const float stickCurve = androidgame::VrStickResponseCurve();
	const bool southpaw = androidgame::VrSouthpawEnabled();
	const float rawMoveX = southpaw ? in.rightStickX : in.leftStickX;
	const float rawMoveY = southpaw ? in.rightStickY : in.leftStickY;
	const float rawTurnX = southpaw ? in.leftStickX  : in.rightStickX;
	const float rawTurnY = southpaw ? in.leftStickY  : in.rightStickY;
	float rightStickX = VrStickResponse::ApplyAxisResponse(rawTurnX, stickDeadzone, stickCurve);
	const bool remoteMode =
		CWorld::Players[CWorld::PlayerInFocus].IsPlayerInRemoteMode();
	ApplyQuestSnapTurn(clamp(rawTurnX, -1.0f, 1.0f));
	const bool onFootGameplay =
		gGameState == GS_PLAYING_GAME &&
		!FrontEndMenuManager.m_bGameNotLoaded &&
		!FrontEndMenuManager.m_bMenuActive &&
		!CGame::playingIntro &&
		!FindPlayerVehicle() &&
		!remoteMode &&
		!CCutsceneMgr::IsRunning() &&
		!CCutsceneMgr::IsCutsceneProcessing() &&
		!TheCamera.m_WideScreenOn;
	float localHeadYaw = 0.0f;
	const bool localHeadYawValid =
		onFootGameplay &&
		rw::vulkan::getFirstPersonLocalHeadYaw(&localHeadYaw);
	if(onFootGameplay){
		if(androidgame::VrUsesSnapTurn())
			rightStickX = 0.0f;
		else
			rightStickX = clamp(
				rightStickX*androidgame::VrSmoothTurnScale(),
				-1.0f, 1.0f);
		if(localHeadYawValid &&
		   androidgame::VrUsesExperimentalHeadTurning()){
			const float moveMagnitudeSqr =
				rawMoveX*rawMoveX+
				rawMoveY*rawMoveY;
			if(moveMagnitudeSqr >= 0.20f*0.20f){
				const float deadZone = DEGTORAD(10.0f);
				const float fullSpeedAngle = DEGTORAD(55.0f);
				const float absoluteYaw = fabsf(localHeadYaw);
				if(absoluteYaw > deadZone){
					float axis = clamp(
						(absoluteYaw-deadZone)/
						(fullSpeedAngle-deadZone),
						0.0f, 1.0f);
					axis = axis*axis*(3.0f-2.0f*axis);
					axis = copysignf(axis, -localHeadYaw);
					rightStickX = clamp(
						rightStickX+
						axis*androidgame::VrHeadTurnScale(),
						-1.0f, 1.0f);
				}
			}
		}
	}
	float moveStickX = 0.0f, moveStickY = 0.0f;
	VrStickResponse::ApplyRadialResponse(rawMoveX, rawMoveY, stickDeadzone, stickCurve,
	                                     &moveStickX, &moveStickY);
#if defined(GTA_VR_WEAPONS)
	if(VrTeleportLocomotion::Update(androidgame::VrTeleportLocomotionEnabled(),
	                                onFootGameplay, rawMoveX, rawMoveY)){
		moveStickX = 0.0f;
		moveStickY = 0.0f;
	}
#endif
	if(localHeadYawValid && androidgame::VrUsesHeadRelativeMovement()){
		// Rotate by local HMD yaw (or selected controller hand yaw when hand-oriented
		// movement is enabled). Pitch/roll never alter locomotion.
		float moveYaw = localHeadYaw;
		const int moveHand = androidgame::VrMovementOrientationHand();
		if(moveHand >= 0 && moveHand < 2 && in.aimPose[moveHand].valid){
			float hr[3], hu[3], hf[3], hp[3];
			float cr[3], cu[3], cf[3], cp[3];
			if(rw::vulkan::playPoseToFirstPersonWorld(
			      in.aimPose[moveHand].position, in.aimPose[moveHand].orientation,
			      hr, hu, hf, hp) &&
			   rw::vulkan::getFirstPersonViewFrame(cr, cu, cf, cp)){
				const float hLen = sqrtf(hf[0]*hf[0] + hf[1]*hf[1]);
				const float cLen = sqrtf(cf[0]*cf[0] + cf[1]*cf[1]);
				if(hLen > 0.15f && cLen > 0.15f){
					const float cross = (cf[0]*hf[1] - cf[1]*hf[0]) / (cLen * hLen);
					const float dot = (cf[0]*hf[0] + cf[1]*hf[1]) / (cLen * hLen);
					moveYaw = localHeadYaw + atan2f(cross, dot);
				}
			}
		}
		const float cosine = cosf(moveYaw);
		const float sine = sinf(moveYaw);
		const float headX = moveStickX*cosine-moveStickY*sine;
		const float headY = moveStickY*cosine+moveStickX*sine;
		moveStickX = headX;
		moveStickY = headY;
	}
	// The stock frontend listens to both analogue-stick edges and D-pad edges.
	// Feeding the same Touch stick through both paths makes one slow deflection
	// cross two thresholds on different frames and skip a menu row. While the
	// frontend is open, give it only the debounced D-pad path below.
	const bool frontendConsumesStick = FrontEndMenuManager.m_bMenuActive ||
		FrontEndMenuManager.m_bGameNotLoaded;
	const float moveMagnitude =
		sqrtf(moveStickX*moveStickX+moveStickY*moveStickY);
	gQuestOnFootAnimationAvailable = onFootGameplay;
	if(onFootGameplay)
		gQuestOnFootAnimationAngle = QuestMovementDirection::UpdateAngle(
			gQuestOnFootAnimationAngle, rawMoveX, rawMoveY, stickDeadzone);
	else
		gQuestOnFootAnimationAngle = 0.0f;
	if(!frontendConsumesStick && moveMagnitude > 0.0f){
		state.LeftStickX = (int16)(moveStickX*128.0f);
		state.LeftStickY = (int16)(-moveStickY*128.0f);
	}

	const float rightStickY = VrStickResponse::ApplyAxisResponse(-rawTurnY, stickDeadzone, stickCurve);
	if(rightStickX != 0.0f)
		state.RightStickX = (int16)(rightStickX * 128.0f);
	if(rightStickY != 0.0f)
		state.RightStickY = (int16)(rightStickY * 128.0f);

	// Left movement and vertical camera input remain the classic pad mapping.
	// Horizontal turn is the same configurable smooth/snap path as desktop.

	const int padMode = CPad::GetPad(0)->GetMode();
	// Remote-control missions keep A for the stock vehicle-fire action (the
	// demolition helicopter drops its bomb through that path). The accelerator
	// stays on R2, so A must not also reach its own binding here.
	androidgame::PadInput bound = in;
	if(remoteMode)
		bound.a = false;
	CVehicle *vehicle = FindPlayerVehicle();
	if(vehicle && vehicle->IsCar() && vehicle->pDriver == FindPlayerPed() &&
	   !vehicle->IsRealHeli() &&
	   gVrFirstPersonActive){
		// Driving interactions use the raw grips. Keep them out of the legacy
		// shoulder inputs before merging any independent desktop gamepad.
		bound.leftGrip = 0.0f;
		bound.rightGrip = 0.0f;
	}
	// Update IRL physical crouch from raw physical HMD play-space eye height
	// (immune to anchor crouch offsets, height locks, stairs, and slopes).
	// Suppress physical crouch while dedicated button crouch is active so
	// button crouch cannot stack with additional physical crouching.
	{
		CPlayerPed *crouchPlayer = FindPlayerPed();
		if(!onFootGameplay || !crouchPlayer || !crouchPlayer->bIsDucking)
			gButtonCrouchActive = false;
		float rawHeadPos[3];
		if(onFootGameplay &&
		   rw::vulkan::getHeadPosePosition(rawHeadPos)){
			gPhysicalCrouch.Update(
				rawHeadPos[1],
				androidgame::VrPhysicalCrouchEnabled() && !gButtonCrouchActive,
				androidgame::VrSeatedModeEnabled(),
				vehicle != nil);
		}else{
			gPhysicalCrouch.Update(0.0f, false, androidgame::VrSeatedModeEnabled(), vehicle != nil);
		}
	}
	// Update radial comfort tunneling vignette driven by locomotion, smooth turning,
	// and vehicle cornering / lateral acceleration.
	{
		const uint32 nowMs = CTimer::GetTimeInMillisecondsNonClipped();
		const float dt = (gComfortVignetteLastMs != 0 && nowMs > gComfortVignetteLastMs) ?
			(float)(nowMs - gComfortVignetteLastMs) * 0.001f : 0.0138f;
		gComfortVignetteLastMs = nowMs;
		const bool gameplayActive = gVrFirstPersonActive && !frontendConsumesStick &&
			!CTimer::GetIsPaused() && !androidgame::VrMenuConsumesInput();
		float walkNorm = 0.0f;
		float turnNorm = 0.0f;
		float latNorm = 0.0f;
		if(gameplayActive){
			if(vehicle){
				const CVector fwd = vehicle->GetForward();
				const float curYaw = atan2f(fwd.y, fwd.x);
				float yawRate = 0.0f;
				if(gComfortVignetteLastYawValid && dt > 0.001f){
					float dYaw = curYaw - gComfortVignetteLastYaw;
					while(dYaw > PI) dYaw -= TWOPI;
					while(dYaw < -PI) dYaw += TWOPI;
					yawRate = fabsf(dYaw) / dt;
				}
				gComfortVignetteLastYaw = curYaw;
				gComfortVignetteLastYawValid = true;
				const float speed = vehicle->GetMoveSpeed().Magnitude();
				// Lateral acceleration ~ speed * yawRate (normalized for city cornering).
				latNorm = clamp((speed * yawRate) / 0.65f, 0.0f, 1.0f);
				turnNorm = clamp(yawRate / 2.2f, 0.0f, 1.0f);
			}else{
				gComfortVignetteLastYawValid = false;
				walkNorm = clamp(moveMagnitude, 0.0f, 1.0f);
				turnNorm = androidgame::VrUsesSnapTurn() ? 0.0f : clamp(fabsf(rightStickX), 0.0f, 1.0f);
			}
		}else{
			gComfortVignetteLastYawValid = false;
		}
		const float targetVig = gameplayActive ?
			VrComfortVignette::ComputeTarget(
				androidgame::VrComfortVignetteEnabled(),
				androidgame::VrComfortVignetteStrengthPercent(),
				walkNorm, turnNorm, latNorm, vehicle != nil) : 0.0f;
		gComfortVignetteCurrent = VrComfortVignette::SmoothStep(gComfortVignetteCurrent, targetVig, dt);
		rw::vulkan::setComfortVignette(gComfortVignetteCurrent);
		// Stereo L/R localized, frequency-modulated <120 Hz sub-bass / explosion audio-haptics.
		float bassL = 0.0f, bassR = 0.0f, bassFreq = 75.0f;
		QuestAudio::ConsumeSubBassHapticStereo(&bassL, &bassR, &bassFreq);
		if(gameplayActive){
			const float freq = clamp(bassFreq, 55.0f, 115.0f);
			if(bassL > 0.08f){
				const float ampL = clamp(0.06f + bassL * 0.24f, 0.06f, 0.30f);
				androidgame::TriggerHapticPulse(0, ampL, freq, 36.0f);
			}
			if(bassR > 0.08f){
				const float ampR = clamp(0.06f + bassR * 0.24f, 0.06f, 0.30f);
				androidgame::TriggerHapticPulse(1, ampR, freq, 36.0f);
			}
		}
	}
	// Every mapped button goes through the binding table, so the CONTROLS page
	// can move it on foot. Trigger and grip routing is the desktop VR layer's
	// default: the right trigger is the accelerator (Cross), the left is
	// brake/reverse (Square), and the grips are analogue shoulder buttons on a
	// 0..255 scale. QuestWeaponVR rebuilds the same buttons on foot without the
	// triggers, which belong to the weapon there.
	androidgame::VrApplyPadBindings(&state, bound, true);
	if(frontendConsumesStick){
		// Menu navigation uses physical A/B regardless of gameplay remapping.
		// Match Frontend.cpp's GetBackJustDown/GetBackJustUp button selection.
		state.Cross = in.a ? 255 : 0;
		state.Circle = state.Square = state.Triangle = 0;
#if defined(TRIANGLE_BACK_BUTTON)
		state.Triangle = in.b ? 255 : 0;
#elif defined(CIRCLE_BACK_BUTTON)
		state.Circle = in.b ? 255 : 0;
#else
		state.Square = in.b ? 255 : 0;
#endif
#ifdef MENU_MAP
		if(FrontEndMenuManager.m_bMenuActive &&
		   FrontEndMenuManager.m_nCurrScreen == MENUPAGE_MAP){
			state.RightShoulder1 = (in.rightTrigger > 0.5f || in.rightGrip > 0.5f) ? 255 : 0;
			state.RightShoulder2 = (in.leftTrigger > 0.5f || in.leftGrip > 0.5f) ? 255 : 0;
		}
#endif
	}
	state.Start = in.menu ? 255 : 0;
	if(remoteMode && in.a){
		if(padMode == 3)
			state.RightShoulder1 = 255;
		else
			state.Circle = 255;
	}

	// The frontend walks its menus on the D-pad. Use hysteresis there so small
	// controller noise cannot release and re-press the same direction. Gameplay
	// keeps the historical direct mirror because scripts use D-pad edges too.
	if(frontendConsumesStick){
		const int horizontal = UpdateQuestFrontendAxisDirection(
			rawMoveX, gQuestFrontendHorizontalDirection);
		const int vertical = UpdateQuestFrontendAxisDirection(
			rawMoveY, gQuestFrontendVerticalDirection);
		state.DPadLeft  = horizontal < 0 ? 255 : 0;
		state.DPadRight = horizontal > 0 ? 255 : 0;
		state.DPadUp    = vertical > 0 ? 255 : 0;
		state.DPadDown  = vertical < 0 ? 255 : 0;
	}else{
		gQuestFrontendHorizontalDirection = 0;
		gQuestFrontendVerticalDirection = 0;
		// Mirror the same vector the analogue axes carry, not the raw stick.
		// GetPedWalkLeftRight/UpDown take the larger of the analogue axis and
		// the D-pad per axis, so a D-pad built from the physical stick while
		// the axes are built from the head-rotated one hands the game a
		// direction neither of them asked for. Facing forward the two are the
		// same vector and nothing changes; after a physical quarter turn the
		// raw mirror was still reporting "up" while the axes had moved the
		// motion onto X.
		//
		// That same comparison is why the mirror only fires at the rim. A
		// pressed D-pad direction counts as 127 out of the 128 a fully
		// deflected axis is worth, so any lower threshold replaced the
		// analogue value with a full press: half a stick forward walked at
		// running speed and there was no speed control left between the
		// deadzone and the rim. Scripts and the in-car camera still see the
		// D-pad, they now need the stick pushed all the way to get it.
		const float mirror = 127.0f/128.0f;
		state.DPadLeft  = moveStickX <= -mirror ? 255 : 0;
		state.DPadRight = moveStickX >=  mirror ? 255 : 0;
		state.DPadUp    = moveStickY >=  mirror ? 255 : 0;
		state.DPadDown  = moveStickY <= -mirror ? 255 : 0;
	}
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
    Desktop::MergeGamepad(&state);
#endif
}

// GetLocalTime_CP comes from src/skel/crossplatform.cpp, which is already in
// the build for every non-Windows target.

void
InitialiseLanguage(void)
{
	// The headset has no reliable per-title locale, and the shipped TEXT set is
	// American. Anything else can be selected from the in-game menu.
	CGame::nastyGame = true;
	CGame::frenchGame = false;
	CGame::germanGame = false;
	CGame::noProstitutes = false;
	FrontEndMenuManager.m_PrefsLanguage = CMenuManager::LANGUAGE_AMERICAN;
	TheText.Unload();
	TheText.Load();
}

RwBool
psInitialize(void)
{
	RsGlobal.ps = &PsGlobal;

	PsGlobal.fullScreen = TRUE;
	PsGlobal.lastMousePos.x = PsGlobal.lastMousePos.y = 0.0f;
	PsGlobal.mouseWheel = 0.0;
	PsGlobal.cursorIsInWindow = FALSE;
	PsGlobal.joy1id = -1;
	PsGlobal.joy2id = -1;

#ifdef _WIN32
    MEMORYSTATUSEX memory{}; memory.dwLength=sizeof(memory); GlobalMemoryStatusEx(&memory);
    size_t physical=size_t(memory.ullTotalPhys);
#else
	const long pages = sysconf(_SC_PHYS_PAGES);
	const long pageSize = sysconf(_SC_PAGESIZE);
	size_t physical = pages > 0 && pageSize > 0 ?
		(size_t)pages * (size_t)pageSize : (size_t)2048 * 1024 * 1024;
#endif
	// 2.5GB: full-map residency (ISLAND_LOADING_HIGH) needs the streaming
	// budget headroom, or the streamer starts evicting models in plain
	// sight — hydrants and poles blinking out right in front of the player.
	const size_t cap = (size_t)2560 * 1024 * 1024;
	_dwMemAvailPhys = physical < cap ? physical : cap;
	ALOG("physical memory %zu MB, reporting %zu MB to the streamer",
	     physical / (1024*1024), _dwMemAvailPhys / (1024*1024));

	CFileMgr::Initialise();
#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
    Desktop::InitializeGameInput();
#endif
	InitialiseLanguage();
	// Every other skeleton reads the saved options here (win.cpp and
	// glfw.cpp both call it from psInitialize); this one never did, so the
	// game started on the constructor defaults and the first SaveSettings
	// of the session wrote them back over the player's file. Language and
	// subtitles came back every launch for that reason. It runs after
	// InitialiseLanguage on purpose: that sets American unconditionally,
	// and LoadSettings reloads the text set when the saved language is a
	// different one.
	FrontEndMenuManager.LoadSettings();
	return TRUE;
}

void
psTerminate(void)
{
}

// ---------------------------------------------------------------------------
// Game lifecycle driven by the OpenXR application layer
// ---------------------------------------------------------------------------

namespace androidgame {

bool
Initialise(const VulkanContext &context, bool *renderTargetStartupFailure)
{
	if(renderTargetStartupFailure != nil)
		*renderTargetStartupFailure = false;
	RsGlobal.appName = "Liberty City VR";
	RsGlobal.maximumWidth = (RwInt32)context.width;
	RsGlobal.maximumHeight = (RwInt32)context.height;
	RsGlobal.width = (RwInt32)context.width;
	RsGlobal.height = (RwInt32)context.height;
	RsGlobal.quit = FALSE;
	RsGlobal.maxFPS = 90;

	// The game addresses its data with relative paths throughout, right down
	// to statvfs("models/gta3.img") in CdStreamInit. Rather than rewrite every
	// call site, make the staged data directory the working directory; re3's
	// existing POSIX casepath/fcaseopen then absorbs the DATA\\GTA_VC.DAT
	// spelling against a case-sensitive filesystem.
	const char *dataRoot = platform::gameDataRoot();
	if(dataRoot == nil || dataRoot[0] == '\0' || chdir(dataRoot) != 0){
		ALOGE("cannot enter game data directory '%s'",
		      dataRoot != nil ? dataRoot : "(null)");
		return false;
	}
	ALOG("working directory: %s", dataRoot);

	// Select the base/optional overlay before RenderWare or streaming opens any
	// asset. Category changes are next-launch requests by design.
	if(!QuestUpstate::Initialize(dataRoot)){
		ALOGE("Upstate package changed after engine selection; startup stopped");
		return false;
	}
	ModelSets::InitializeStartup(dataRoot);
	if(!ModelSets::ContentRoot()[0] || chdir(ModelSets::ContentRoot()) != 0){
		ALOGE("PC/Xbox base not installed or incomplete. Install a variant using the manager.");
		return false;
	}

#if defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)
	try {
		const auto prefix = desktopsave::Prepare(platform::storageRoot(),
		    ModelSets::ContentRoot(), QuestUpstate::Active());
		strcpy(DefaultPCSaveFileName, prefix.c_str());
	} catch(const std::exception &error) {
		ALOGE("Cannot prepare persistent desktop saves: %s", error.what());
		return false;
	}
#endif

	if(RsEventHandler(rsINITIALIZE, nil) == rsEVENTERROR){
		ALOGE("rsINITIALIZE failed");
		return false;
	}

	// RsRwInitialize takes a raw void* and wraps it in RwEngineOpenParams
	// itself, and RwEngineOpen then does
	//   openParams = *(rw::EngineOpenParams*)initParams->displayID;
	// on every non-D3D platform. So the rsRWINITIALIZE parameter is the
	// backend struct directly -- wrapping it here as well would leave the
	// backend reading the struct one indirection off. It must outlive the call.
	static rw::EngineOpenParams backendParams;
	backendParams.instance = context.instance;
	backendParams.physicalDevice = context.physicalDevice;
	backendParams.device = context.device;
	backendParams.fragmentStoresAndAtomicsEnabled =
		context.fragmentStoresAndAtomicsEnabled;
	backendParams.fragmentDensityMapEnabled =
		context.fragmentDensityMapEnabled ? 1 : 0;
	backendParams.fragmentShadingRateEnabled =
		context.fragmentShadingRateEnabled ? 1 : 0;
	backendParams.vrsLayered = context.vrsLayered ? 1 : 0;
	backendParams.vrsTexelWidth = context.vrsTexelWidth;
	backendParams.vrsTexelHeight = context.vrsTexelHeight;
	backendParams.bindlessTexturesEnabled =
		context.bindlessTexturesEnabled ? 1 : 0;
	backendParams.hasEnabledFeatures = 1;
	backendParams.enabledFeatures = context.enabledFeatures;
	backendParams.maxSamplerAnisotropy = context.maxSamplerAnisotropy;
	backendParams.queue = context.queue;
	backendParams.queueFamilyIndex = context.queueFamilyIndex;
	backendParams.transferQueue = context.transferQueue;
	backendParams.transferQueueFamilyIndex = context.transferQueueFamilyIndex;
	backendParams.hasDedicatedTransferQueue = context.hasDedicatedTransferQueue ? 1 : 0;
	backendParams.width = context.width;
	backendParams.height = context.height;
	backendParams.renderScaleEffectivePercent =
		context.renderScaleEffectivePercent;
	const int requestedTemporalMode = GetPrivateProfileIntA("VR", "Sgsr2Mode",
		(int)rw::vulkan::SGSR_OFF, ".\\vr_settings.ini");
	// Temporal reconstruction is currently disabled on Quest: headset tests
	// showed per-eye micro-motion even when the image was otherwise stationary.
	// Keep the implementation for research, but never expose an unsafe startup
	// mode. Multisampling is available again and does what it always
	// did: geometry edges. It never touched the masks, and the attempt
	// to make it do so through alpha to coverage only dithered them.
	// What settled the foliage was giving it a mip chain to sample.
	const int requestedMsaa = GetPrivateProfileIntA("VR", "MsaaSamples", 1,
	                                               ".\\vr_settings.ini");
	if(requestedTemporalMode != rw::vulkan::SGSR_OFF){
		WritePrivateProfileStringA("VR", "Sgsr2Mode", "0",
		                           ".\\vr_settings.ini");
		ALOG("disabled unstable temporal mode %d",
		     requestedTemporalMode);
	}
	const int msaaSamples = requestedMsaa >= 4 ? 4 :
		requestedMsaa >= 2 ? 2 : 1;
	if(msaaSamples != requestedMsaa){
		char text[8];
		snprintf(text, sizeof(text), "%d", msaaSamples);
		WritePrivateProfileStringA("VR", "MsaaSamples", text,
			".\\vr_settings.ini");
	}
	backendParams.sgsrMode = rw::vulkan::SGSR_OFF;
	backendParams.sceneSampleCount = msaaSamples;
	// The reflection reads a reduced copy of the previous frame; how far
	// reduced is the player-s, because the right answer depends on the
	// render scale it is paired with. One reads the frame itself.
	backendParams.sceneReflectionDivisor =
		GetPrivateProfileIntA("VR", "CarReflectionScale", 1,
			".\\vr_settings.ini");
	backendParams.sceneWidth = context.width;
	backendParams.sceneHeight = context.height;
	backendParams.viewCount = context.viewCount;
	backendParams.colourFormat = context.colourFormat;
	// Push startup-time rendering preferences before DEVICEOPEN creates the
	// main scene colour/depth attachments and initial texture samplers.
	const bool startupHdrBloom = GetPrivateProfileIntA("VR", "HdrBloom", 0,
		".\\vr_settings.ini") != 0;
	rw::vulkan::setHdrBloomEnabled(startupHdrBloom ? 1 : 0);
#ifdef __ANDROID__
	const int startupAniso = GetPrivateProfileIntA("VR", "MaxAnisotropy", 4,
		".\\vr_settings.ini");
#else
	const int startupAniso = GetPrivateProfileIntA("VR", "MaxAnisotropy", 16,
		".\\vr_settings.ini");
#endif
	rw::vulkan::setMaxAnisotropy((rw::float32)startupAniso);
	const bool startupSpaceWarp = GetPrivateProfileIntA("VR", "SpaceWarp", 0,
		".\\vr_settings.ini") != 0;
	const bool startupWorldOcclusion = GetPrivateProfileIntA("VR",
		"WorldOcclusion", 1, ".\\vr_settings.ini") != 0;
	const bool startupDepthLayer = GetPrivateProfileIntA("VR",
		"DepthLayerSubmit", 0, ".\\vr_settings.ini") != 0;
	rw::vulkan::setDepthSamplingRequested(
		(startupSpaceWarp || startupWorldOcclusion || startupDepthLayer) ? 1 : 0);
	ALOG("stable native scene=%ux%u output=%ux%u temporal=off "
	     "msaa=%dx",
	     backendParams.sceneWidth, backendParams.sceneHeight,
	     context.width, context.height, msaaSamples);

	if(RsEventHandler(rsRWINITIALIZE, &backendParams) == rsEVENTERROR){
		if(renderTargetStartupFailure != nil)
			*renderTargetStartupFailure =
				rw::vulkan::didLastDeviceOpenFailForRenderTarget() != 0;
		ALOGE("rsRWINITIALIZE failed");
		RsEventHandler(rsTERMINATE, nil);
		return false;
	}
	gRwInitialised = true;
	// Before anything streams. The per-frame push below exists so the
	// menu switch takes effect on what loads next, but by the time the
	// first frame runs the world's textures already exist: pushed only
	// from there, the setting missed almost every texture it was meant
	// to cover.
	rw::vulkan::setGenerateMipmaps(androidgame::VrGenerateMipmaps());
	rw::vulkan::setRenderDiagnostics(androidgame::VrRenderDiagnostics());

	RwRect r;
	r.x = 0;
	r.y = 0;
	r.w = RsGlobal.maximumWidth;
	r.h = RsGlobal.maximumHeight;
	RsEventHandler(rsCAMERASIZE, &r);

	ALOG("game initialised at %ux%u, %u view(s)",
	     context.width, context.height, context.viewCount);
	return true;
}

bool
PrepareFrontendBeforeFrames(void)
{
	if(!gForegroundApp || !gRwInitialised)
		return false;

	// This is deliberately done before setFrameRenderer/renderFrame.  The
	// original state machine performed InitialiseOnceAfterRW from Step, after
	// xrBeginFrame and rw::vulkan::beginFrame.  On Quest that one call has been
	// measured at 357 ms, during which the runtime can only keep reprojecting
	// the previous startup image.  LoadingScreen remains useful for loading its
	// splash texture; with no open librw frame all draw submissions fail open
	// as no-ops, just like the existing non-rendering Step path below.
	if(gGameState == GS_START_UP)
		gGameState = GS_INIT_ONCE;

	if(gGameState == GS_INIT_ONCE){
		ALOG("pre-frame GS_INIT_ONCE: loading screen");
		LoadingScreen(nil, nil, "loadsc0");
		ALOG("pre-frame GS_INIT_ONCE: InitialiseOnceAfterRW");
		if(!CGame::InitialiseOnceAfterRW()){
			ALOGE("pre-frame InitialiseOnceAfterRW failed");
			RsGlobal.quit = TRUE;
			return false;
		}
		ALOG("pre-frame GS_INIT_ONCE: done");
		gGameState = GS_INIT_FRONTEND;
	}

	if(gGameState == GS_INIT_FRONTEND){
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
		if(QuestQuickTestStartEnabled()){
			ALOG("quick test start: bypassing frontend and starting a new game");
			LoadingScreen(nil, nil, "loadsc0");
			InitialiseGame();
			FrontEndMenuManager.m_bGameNotLoaded = false;
			FrontEndMenuManager.m_bMenuActive = false;
			FrontEndMenuManager.m_bStartUpFrontEndRequested = false;
			FrontEndMenuManager.m_bWantToRestart = false;
			FrontEndMenuManager.m_bWantToLoad = false;
			gGameState = GS_PLAYING_GAME;
			// Keep the one-shot skipper armed through the complete stock intro
			// chain. It disarms only after genuine gameplay control is stable.
			gQuestQuickStartSkipFrames = 3600;
			gQuestQuickStartPlayableFrames = 0;
			gQuestQuickStartCutsceneSkipIssued = false;
			gQuestQuickStartTimeScaleOwned = false;
			return true;
		}
#endif
		LoadingScreen(nil, nil, "loadsc0");
		FrontEndMenuManager.m_bGameNotLoaded = true;
		FrontEndMenuManager.m_bStartUpFrontEndRequested = true;
		gGameState = GS_FRONTEND;
	}

	return gGameState == GS_FRONTEND;
}

// The streamer measures its budget in archive bytes, but this device cannot
// sample DXT, so every texture is resident as full RGBA and costs four to eight
// times what it was billed. Its eviction threshold therefore sits at a figure
// the process cannot reach alive, and memory climbs until Android kills it --
// the crash reported after a few minutes at a high render scale with the larger
// model sets.
//
// Until textures reach the GPU in a format it can sample, this is the floor
// under that: watch what the rasters hold and give the streamer's own recycler
// enough work to stay under a real ceiling. Below the limit it does nothing.
static void
EnforceQuestTextureBudget(void)
{
	static size_t budget;
	if(budget == 0){
		const int megabytes = Max(256, GetPrivateProfileIntA("VR",
			"TextureMemoryBudgetMB", 1024, ".\\vr_settings.ini"));
		budget = (size_t)megabytes*1024*1024;
		ALOG("texture memory ceiling %d MB", megabytes);
	}
	if(rw::vulkan::getTextureMemoryUsed() <= budget)
		return;

	// Bounded per frame: releasing a whole overshoot in one step costs a
	// visible hitch, and the ceiling is not a cliff.
	int removed = 0;
	while(removed < 8 && rw::vulkan::getTextureMemoryUsed() > budget &&
	      CStreaming::RemoveLeastUsedModel())
		removed++;
	static uint32 reportAt;
	if(CTimer::GetTimeInMilliseconds() >= reportAt){
		reportAt = CTimer::GetTimeInMilliseconds()+5000;
		ALOG("texture memory %zu MB over the %zu MB ceiling, released %d",
		     rw::vulkan::getTextureMemoryUsed()/(1024*1024),
		     budget/(1024*1024), removed);
	}
}

void
Step(void)
{
	if(!gForegroundApp || !gRwInitialised)
		return;

	// Auto-pause active gameplay when the headset is removed (XR_EXT_user_presence)
	// or loses OpenXR input focus (system overlay / dashboard).
	{
		static bool gAutoPausedByPresence = false;
		const bool gameplayActive = (gGameState == GS_PLAYING_GAME) &&
			!FrontEndMenuManager.m_bMenuActive && !TheCamera.m_WideScreenOn;
		const bool shouldPauseForAbsence =
			gameplayActive && (!xrvk::isUserPresent() || !xrvk::isSessionFocused());
		if(shouldPauseForAbsence){
			if(!CTimer::GetIsCodePaused()){
				CTimer::SetCodePause(true);
				gAutoPausedByPresence = true;
			}
		}else if(gAutoPausedByPresence){
			CTimer::SetCodePause(false);
			gAutoPausedByPresence = false;
		}
	}

	EnforceQuestTextureBudget();
	// Whatever the mip worker finished since the last frame.
	rw::vulkan::uploadFinishedMips();
	{
		static uint32 reportAt;
		if(CTimer::GetTimeInMilliseconds() >= reportAt){
			reportAt = CTimer::GetTimeInMilliseconds()+10000;
			rw::vulkan::reportGeneratedMips();
		}
	}
	// Hand the backend the time cycle planes the desktop renderer takes from
	// the RenderWare camera. Without them the world ends at the far clip with
	// a hard edge, which is plain to see from anything that can gain height.
	if(gGameState == GS_PLAYING_GAME){
		rw::vulkan::setFogParams(
			androidgame::VrDistanceFogEnabled() ?
				CTimeCycle::GetFogStart() : 0.0f,
			androidgame::VrDistanceFogEnabled() ?
				CTimeCycle::GetFarClip() : 0.0f);
		rw::vulkan::setPlayerInVehicle(FindPlayerVehicle() != nil ? 1 : 0);
	}else
		rw::vulkan::setPlayerInVehicle(0);

	static RwUInt32 reportedState = 0xFFFFFFFF;
	if(gGameState != reportedState){
		ALOG("gGameState -> %u", gGameState);
		reportedState = gGameState;
	}

	// Keeps the stall watchdog honest: without this the checkpoint stops
	// moving whenever the game is somewhere that has none, and an idle-but-
	// healthy frontend looks identical to a hang.
	RE3_CHECKPOINT("game/Step running");

	if(!gPdaGameTransition.active && !FrontEndMenuManager.m_bWantToRestart) {
		bool isLoad = false;
		int slot = 0;
		if(QuestPda::ConsumePendingGameTransition(isLoad, slot)) {
			char probeName[sizeof(LoadFileName)] = {};
			if(!isLoad || CheckDataNotCorrupt(slot, probeName)) {
				gPdaGameTransition = { true, isLoad, slot, false };
			}
		}
	}
	if(gPdaGameTransition.active) {
		if(!gPdaGameTransition.splashPresented) {
			gPdaGameTransition.splashPresented = true;
			DMAudio.SetEffectsFadeVol(0);
			DMAudio.SetMusicFadeVol(0);
			DMAudio.ResetTimers(CTimer::GetTimeInMilliseconds());
			LoadingScreen(gPdaGameTransition.isLoad ? "Loading the Game" : "Starting Game", nil, "loadsc0");
			return;
		}
		const bool isLoad = gPdaGameTransition.isLoad;
		const int slot = gPdaGameTransition.slot;
		gPdaGameTransition.active = false;
		LoadingScreen(isLoad ? "Loading the Game" : "Starting Game", nil, "loadsc0");
		if(isLoad) {
			if(CheckSlotDataValid(slot)) {
				FrontEndMenuManager.m_nCurrSaveSlot = slot;
				FrontEndMenuManager.m_bWantToLoad = true;
				b_FoundRecentSavedGameWantToLoad = true;
				FrontEndMenuManager.m_bWantToRestart = true;
			}
		} else {
			FrontEndMenuManager.DoSettingsBeforeStartingAGame();
			FrontEndMenuManager.m_bWantToLoad = false;
			FrontEndMenuManager.m_bFirstTime = false;
			FrontEndMenuManager.m_bWantToRestart = true;
		}
	}

	// Starting a new game or loading a save asks for a restart rather than
	// continuing the current state machine. Mirrors the desktop skeleton's
	// handling of the same flag.
	if(FrontEndMenuManager.m_bWantToRestart){
		gVehicleSeatRecenter.Reset();
		ALOG("restart requested (load=%d, firstTime=%d)",
		     (int)FrontEndMenuManager.m_bWantToLoad,
		     (int)FrontEndMenuManager.m_bFirstTime);

		CPad::ResetCheats();
		CPad::StopPadsShaking();
		DMAudio.ChangeMusicMode(MUSICMODE_DISABLE);
		CTimer::Stop();

		if(FrontEndMenuManager.m_bWantToLoad){
			// The desktop frontend constructs a normal game world before it
			// enters the restart/load path.  The Android frame loop used to
			// service m_bWantToRestart first, while we were still in
			// GS_INIT_PLAYING_GAME, so ShutDownForRestart tried to clear pools
			// which had never been created (first the replay vehicle pool, then
			// the temporary-object pool).  Prime the same baseline world here
			// and only then run the ordinary restart/load sequence.
			if(gGameState != GS_PLAYING_GAME){
				ALOG("initialising baseline world before frontend save load (state=%u)",
				     gGameState);
				InitialiseGame();
				FrontEndMenuManager.m_bGameNotLoaded = false;
				gGameState = GS_PLAYING_GAME;
			}
			CGame::ShutDownForRestart();
			CGame::InitialiseWhenRestarting();
			DMAudio.ChangeMusicMode(MUSICMODE_GAME);
			LoadSplash(GetLevelSplashScreen(CGame::currLevel));
			FrontEndMenuManager.m_bWantToLoad = false;
		}else{
			if(gGameState == GS_PLAYING_GAME)
				CGame::ShutDown();
			CTimer::Stop();
			gGameState = FrontEndMenuManager.m_bFirstTime ?
				GS_INIT_FRONTEND : GS_INIT_PLAYING_GAME;
		}

		FrontEndMenuManager.m_bFirstTime = false;
		FrontEndMenuManager.m_bWantToRestart = false;
		return;
	}

	// Heartbeat: distinguishes "one call never returned" from "the frame loop
	// is spinning and calling Step over and over".
	static unsigned int steps = 0;
	static unsigned int reportedSteps = 0;
	if(++steps - reportedSteps >= 200){
		reportedSteps = steps;
		ALOG("Step heartbeat: %u calls, gGameState=%u", steps, gGameState);
	}

	// Mirrors the desktop skeleton's gGameState machine, minus the startup
	// movies: there is no 2D window to play them into, and the VR build shows
	// its own world-locked theatre instead.
	switch(gGameState){
	case GS_START_UP:
		gGameState = GS_INIT_ONCE;
		break;

	case GS_INIT_ONCE:
		ALOG("GS_INIT_ONCE: loading screen");
		LoadingScreen(nil, nil, "loadsc0");
		ALOG("GS_INIT_ONCE: InitialiseOnceAfterRW");
		if(!CGame::InitialiseOnceAfterRW()){
			ALOGE("InitialiseOnceAfterRW failed");
			RsGlobal.quit = TRUE;
			break;
		}
		ALOG("GS_INIT_ONCE: done");
		gGameState = GS_INIT_FRONTEND;
		break;

	case GS_INIT_FRONTEND:
		LoadingScreen(nil, nil, "loadsc0");
		FrontEndMenuManager.m_bGameNotLoaded = true;
		FrontEndMenuManager.m_bStartUpFrontEndRequested = true;
		gGameState = GS_FRONTEND;
		break;

	case GS_FRONTEND:
		RsEventHandler(rsFRONTENDIDLE, nil);
		if(!FrontEndMenuManager.m_bMenuActive ||
		   FrontEndMenuManager.m_bWantToLoad)
			gGameState = GS_INIT_PLAYING_GAME;
		break;

	case GS_INIT_PLAYING_GAME:
		InitialiseGame();
		FrontEndMenuManager.m_bGameNotLoaded = false;
		gGameState = GS_PLAYING_GAME;
		break;

	case GS_PLAYING_GAME:
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
		SkipQuestQuickStartCutsceneIfNeeded();
#endif
		// No frame limiter: xrWaitFrame already paces the application to the
		// headset's refresh rate, and a second limiter on top of it only adds
		// judder.
		RsEventHandler(rsIDLE, (void*)TRUE);
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
		// The script may have created the cutscene inside this very idle step.
		// Mark it skipped before the following submitted frame can present it.
		SkipQuestQuickStartCutsceneIfNeeded();
		AdvanceQuestQuickStartIntroSkip();
#endif
		// Rendering ran on the eye fov; game logic keeps the original.
		::VrRestoreFov();
		break;

	default:
		break;
	}
}

bool
WantsToQuit(void)
{
	// m_bWantToRestart is not a request to quit. It means "tear the session
	// down and come back", which is what the frontend sets when a new game is
	// started or a save is loaded. Treating it as quit ran the full CGame
	// shutdown instead -- the log showed REMOVE frontend and CPedStats
	// shutting down the instant New Game was picked, ending in a double
	// pthread_mutex_destroy. Restarting is handled in Step.
	return RsGlobal.quit;
}

void
Shutdown(void)
{
	if(gRwInitialised){
		RsEventHandler(rsRWTERMINATE, nil);
		gRwInitialised = false;
	}
	RsEventHandler(rsTERMINATE, nil);
}

} // namespace androidgame
