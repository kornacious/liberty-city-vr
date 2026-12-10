#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestPda.h"
#include "QuestPdaLayout.h"
#include "QuestPdaUi.h"
#include "QuestPdaMesh.h"
#include "QuestRadio.h"
#include "QuestPortableAudio.h"
#include "QuestNativeSettings.h"
#include "QuestSettingsMenu.h"
#include "android.h"
#include "platform_android.h"
#include "OculusVR.h"
#include "Camera.h"
#include "Clock.h"
#include "main.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "Pad.h"
#include "Pools.h"
#include "Script.h"
#include "Vehicle.h"
#include "Frontend.h"
#include "CutsceneMgr.h"
#include "DMAudio.h"
#include "GameRenderCommand.h"
#include "GenericGameStorage.h"
#include "PCSave.h"
#include "Messages.h"
#include "Stats.h"
#include "Radar.h"
#include "Text.h"
#include "TxdStore.h"
#include "FileMgr.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "VrHapticProfiles.h"
#include "Zones.h"
#include "World.h"
#include "vulkan/rwvk.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

extern bool gVrFirstPersonActive;
extern CVehicle *FindPlayerVehicle(void);

namespace QuestPda {
namespace {

using namespace QuestPdaLayout;
static_assert(static_cast<int>(QuestPdaLayout::PageControllerDiagram) == static_cast<int>(VR_MENU_PAGE_CONTROLLER_DIAGRAM),
              "PageControllerDiagram must match VR_MENU_PAGE_CONTROLLER_DIAGRAM");

struct Plane {
	CVector origin, right, up, normal;
	float width = DefaultWidth;
};

struct GrabState {
	bool active = false;
	bool resizing = false;
	bool viaRay = false;
	bool twoHandResize = false;
	int hand = -1;
	float rayDist = 0.0f;
	float startWidth = DefaultWidth;
	float startTwoHandDist = 0.0f;
	float localOffsetRight = 0.0f;
	float localOffsetUp = 0.0f;
	float localOffsetNormal = 0.0f;
};

enum ModalKind {
	ModalNone = 0,
	ModalNewGame = 1,
	ModalLoadSlot = 2,
	ModalDeleteSlot = 3,
	ModalDeleteInputProfile = 4,
	ModalSaveSlot = 5,
};

struct GameEntry {
	enum Action {
		ActionNone = 0,
		ActionNewGame = 1,
		ActionSpacer = 2,
		ActionLoadAutosave = 3,
		ActionLoadSlot = 4,
		ActionDeleteSlot = 5,
		ActionSaveSlot = 6,
	};
	Action action = ActionNone;
	int slot = 0; // AUTOSAVE_SLOT (-1) or 0..7
	std::string label;
	std::string value;
	bool available = true;
};

constexpr float kPi = 3.14159265f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kPinnedMaxDistanceM = 15.0f;
constexpr float kHandheldWidthM = 0.24f;
constexpr float kHolsteredWidthM = 0.14f;
constexpr float kMapSpanPxAt1x = 350.0f;
constexpr float kMapWorldSize = 4000.0f;

bool gLoaded = false;
int gTheme = ThemeClassicGreenLcd;
bool gScreenAntiAliasing = true;
int gHolsterSlot = HolsterLeftChest;
bool gHolsterVisible = true;
int gHolsterGrabDist = GrabClose;
int gCamAspect = Aspect16x9;
AnchorConfig gAnchor;
Plane gPinnedPlane;
bool gHasPinnedPlane = false;
bool gNeedsRecenter = true;

struct HandheldCalib {
	int pdaXmm = 34;
	int pdaYmm = 135;
	int pdaZmm = -7;
	int pdaPitchDeg = 28;
	int pdaYawDeg = 14;
	int pdaRollDeg = 0;
	int holdHandPitchDeg = 0;
	int holdHandYawDeg = 0;
	int holdHandRollDeg = 0;
	int pointHandPitchDeg = 0;
	int pointHandYawDeg = 0;
	int pointHandRollDeg = 0;
	void Reset() { *this = HandheldCalib{}; }
};
HandheldCalib gCalib;

int gHeldHand = -1;
bool gHeldGripLatched = false;

// LoveOS 3.1 Multi-App State
int gActiveApp = AppHome;
int gHomeFocus = 0;
bool gLockMode = false;

// Handheld last-screen persistence (holstered/handheld variant only)
int gHandheldSavedApp = AppHome;
int gHandheldSavedSettingsPage = PageGraphics;
int gHandheldSavedTopTab = 0;
int gHandheldSavedSubTab = 0;

// Deferred New Game / Load Game transition executed safely in androidgame::Step()
int gPendingTransitionKind = 0; // 0 = none, 1 = new game, 2 = load slot
int gPendingTransitionSlot = 0;

// Settings state
int gActiveTopTab = 0;
int gActiveSubTab = 0;
int gScrollOffset = 0;
int gLastPage = -1;

// Game app state
int gGameTab = 0; // 0 = NEW / LOAD, 1 = SAVE, 2 = DELETE
int gGameScroll = 0;
int gGameSelection = 0;
bool gGameLastCanQuickSave = false;
std::vector<GameEntry> gGameEntries;

// Modal confirmation dialog
ModalKind gModal = ModalNone;
int gModalSlot = 0;
int gModalFocus = 0;

// Map app state
float gMapCenterX = 0.0f;
float gMapCenterY = 0.0f;
float gMapZoom = 1.6f;
bool gMapNeedsCenter = true;
bool gMapHasCenteredOnce = false;
bool gMapTracking = false;
bool gMapMarkMode = false;
bool gMapSuppressDragUntilLift = false;
int gMapTxdSlot = -1;
bool gMapTxdAttempted = false;
RwTexture *gMapTiles[9] = {};

// Music app state
int gMusicTab = 0; // 0 = RADIO, 1 = MP3
int gMusicRadioSelection = 0;
int gMusicMp3Scroll = 0;
int gMusicMp3Selection = 0;
double gLastVisUpload = 0.0;

// Camera app state
float gCamZoom = 1.0f;
bool gCamFront = false;
float gCamFlash = 0.0f;
std::string gCamToast;
double gCamToastUntil = 0.0;
bool gCamChordDown = false;
std::thread gCamSaveThread;
std::atomic<bool> gCamSaveDone{true};
std::string gCamSavedFilename;
bool gCamSavedSuccess = false;
bool gCamSaveResultPending = false;

// Logs app state
int gLogsTab = 0; // 0 = STATS, 1 = BRIEF
int gLogsScroll = 0;
int gLogsSelection = 0;
std::string gLogsHeader;
std::vector<QuestPdaUi::RowView> gLogsRows;

// Interaction & Collision State
bool gInteracting = false;
unsigned gInteractingHands = 0;
unsigned gPointingHands = 0;
bool gLaserBtnDown = false;
double gLaserBtnSince = 0.0;
bool gConsumedOnFootA = false;
bool gTriggerDown[2] = { true, true };
bool gGripDown[2] = { false, false };
Touch gTouch[2];
bool gWasTouching[2] = { false, false };
bool gFingerApproachedFront[2] = { false, false };
GrabState gGrab;

// Laser drag tracking
HitTarget::Kind gLaserDragKind = HitTarget::None;
int gLaserDragHand = -1;
float gLaserLastPx = 0.0f;
float gLaserLastPy = 0.0f;

// Lock-mode controller edge latches
bool gLockUnlockComboDown = false;
bool gLockADown = false;
bool gLockBDown = false;
bool gLockXDown = false;
bool gLockYDown = false;
bool gLockLtDown = false;
bool gLockRtDown = false;
double gLockNavRepeatAtX = 0.0;
double gLockNavRepeatAtY = 0.0;
int gLockNavDirX = 0;
int gLockNavDirY = 0;
double gLockLastNowMs = 0.0;

void ResetLockNavState() {
	gLockNavRepeatAtX = 0.0;
	gLockNavRepeatAtY = 0.0;
	gLockNavDirX = 0;
	gLockNavDirY = 0;
	gLockLastNowMs = 0.0;
}

void SaveHandheldScreenState() {
	if(gHeldHand < 0) return;
	gHandheldSavedApp = ClampApp(gActiveApp);
	if(gHandheldSavedApp == AppSettings) {
		gHandheldSavedSettingsPage = androidgame::VrGetMenuPage();
		gHandheldSavedTopTab = gActiveTopTab;
		gHandheldSavedSubTab = gActiveSubTab;
	}
}

HitTarget gHover;
bool gHasPointer = false;
float gPointerX = 0.0f;
float gPointerY = 0.0f;
bool gLaserActive = false;

char gNotice[96] = "LOVEPAD 2001 | TOUCH GLASS OR HOLD A (CAR: X) + TRIGGER";

uint8_t gPixels[Width * Height * 4];
RwRaster *gRaster = nil;
RwTexture *gTexture = nil;
uint64_t gLastContentHash = 0;
bool gTextureDirty = true;
double gLastUpdateTime = 0.0;

double Now() {
	return std::chrono::duration<double>(
		std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string SettingsPath() {
	return ".\\vr_settings.ini";
}

bool IsGripLockEnabled() {
	return GetPrivateProfileIntA("VR", "GripLock", 0, SettingsPath().c_str()) != 0;
}

void LoadSettings() {
	if(gLoaded) return;
	gLoaded = true;
	const std::string path = SettingsPath();
	gTheme = ClampTheme((int)GetPrivateProfileIntA("LovePad", "Theme", ThemeClassicGreenLcd, path.c_str()));
	gScreenAntiAliasing = GetPrivateProfileIntA("LovePad", "ScreenAA", 1, path.c_str()) != 0;
	gHolsterSlot = ClampHolsterSlot((int)GetPrivateProfileIntA("LovePad", "HolsterSlot", HolsterLeftChest, path.c_str()));
	gHolsterVisible = GetPrivateProfileIntA("LovePad", "HolsterVisible", 1, path.c_str()) != 0;
	gHolsterGrabDist = ClampGrabDistance((int)GetPrivateProfileIntA("LovePad", "HolsterGrabDist", GrabClose, path.c_str()));
	gCamAspect = ClampCameraAspect((int)GetPrivateProfileIntA("LovePad", "CameraAspect", Aspect16x9, path.c_str()));
	gAnchor.right = (float)(int)GetPrivateProfileIntA("LovePad", "RightMm", 0, path.c_str()) * 0.001f;
	gAnchor.forward = (float)(int)GetPrivateProfileIntA("LovePad", "ForwardMm", 560, path.c_str()) * 0.001f;
	gAnchor.up = (float)(int)GetPrivateProfileIntA("LovePad", "UpMm", -80, path.c_str()) * 0.001f;
	gAnchor.yawDeg = (float)(int)GetPrivateProfileIntA("LovePad", "YawDeg", 0, path.c_str());
	gAnchor.pitchDeg = (float)(int)GetPrivateProfileIntA("LovePad", "PitchDeg", -8, path.c_str());
	gAnchor.width = (float)(int)GetPrivateProfileIntA("LovePad", "WidthMm", (int)(DefaultWidth * 1000.0f), path.c_str()) * 0.001f;
	gAnchor.ClampValues();

	gCalib.pdaXmm = std::clamp((int)GetPrivateProfileIntA("LovePad", "HeldXmm", 34, path.c_str()), -150, 150);
	gCalib.pdaYmm = std::clamp((int)GetPrivateProfileIntA("LovePad", "HeldYmm", 135, path.c_str()), -150, 150);
	gCalib.pdaZmm = std::clamp((int)GetPrivateProfileIntA("LovePad", "HeldZmm", -7, path.c_str()), -150, 150);
	gCalib.pdaPitchDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "HeldPitchDeg", 28, path.c_str()), -180, 180);
	gCalib.pdaYawDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "HeldYawDeg", 14, path.c_str()), -180, 180);
	gCalib.pdaRollDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "HeldRollDeg", 0, path.c_str()), -180, 180);
	gCalib.holdHandPitchDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "HoldHandPitchDeg", 0, path.c_str()), -180, 180);
	gCalib.holdHandYawDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "HoldHandYawDeg", 0, path.c_str()), -180, 180);
	gCalib.holdHandRollDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "HoldHandRollDeg", 0, path.c_str()), -180, 180);
	gCalib.pointHandPitchDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "PointHandPitchDeg", 0, path.c_str()), -180, 180);
	gCalib.pointHandYawDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "PointHandYawDeg", 0, path.c_str()), -180, 180);
	gCalib.pointHandRollDeg = std::clamp((int)GetPrivateProfileIntA("LovePad", "PointHandRollDeg", 0, path.c_str()), -180, 180);
}

void SaveSettings() {
	const std::string path = SettingsPath();
	auto writeInt = [&](const char *key, int val) {
		char buf[32];
		std::snprintf(buf, sizeof(buf), "%d", val);
		WritePrivateProfileStringA("LovePad", key, buf, path.c_str());
	};
	writeInt("Theme", gTheme);
	writeInt("ScreenAA", gScreenAntiAliasing ? 1 : 0);
	writeInt("HolsterSlot", gHolsterSlot);
	writeInt("HolsterVisible", gHolsterVisible ? 1 : 0);
	writeInt("HolsterGrabDist", gHolsterGrabDist);
	writeInt("CameraAspect", gCamAspect);
	writeInt("RightMm", (int)std::round(gAnchor.right * 1000.0f));
	writeInt("ForwardMm", (int)std::round(gAnchor.forward * 1000.0f));
	writeInt("UpMm", (int)std::round(gAnchor.up * 1000.0f));
	writeInt("YawDeg", (int)std::round(gAnchor.yawDeg));
	writeInt("PitchDeg", (int)std::round(gAnchor.pitchDeg));
	writeInt("WidthMm", (int)std::round(gAnchor.width * 1000.0f));
	writeInt("HeldXmm", gCalib.pdaXmm);
	writeInt("HeldYmm", gCalib.pdaYmm);
	writeInt("HeldZmm", gCalib.pdaZmm);
	writeInt("HeldPitchDeg", gCalib.pdaPitchDeg);
	writeInt("HeldYawDeg", gCalib.pdaYawDeg);
	writeInt("HeldRollDeg", gCalib.pdaRollDeg);
	writeInt("HoldHandPitchDeg", gCalib.holdHandPitchDeg);
	writeInt("HoldHandYawDeg", gCalib.holdHandYawDeg);
	writeInt("HoldHandRollDeg", gCalib.holdHandRollDeg);
	writeInt("PointHandPitchDeg", gCalib.pointHandPitchDeg);
	writeInt("PointHandYawDeg", gCalib.pointHandYawDeg);
	writeInt("PointHandRollDeg", gCalib.pointHandRollDeg);
}

bool CanUseWorldVr() {
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) return false;
	if(androidgame::VrShouldUseTheaterMode()) return false;
	if(!gVrFirstPersonActive && !FindPlayerVehicle()) return false;
	if(CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
	   androidgame::VrCutsceneCameraActor() != nil || TheCamera.m_WideScreenOn)
		return false;
	return true;
}

bool CanShowWorldPda() {
	if(!androidgame::VrIsMenuVisible()) return false;
	if(androidgame::VrIsMenuFromFrontend()) return false;
	if(androidgame::VrIsWelcomeFirstRunActive()) return false;
	return CanUseWorldVr();
}

bool HandsUnavailableForPda() {
	if(!OculusVR::AreTrackedHandsEnabled()) return true;
	if(androidgame::VrKnockdownPresentationActive()) return true;
	if(CPlayerPed *ped = FindPlayerPed()) {
		if(ped->DyingOrDead() || ped->bIsInWater) return true;
	}
	const auto &in = androidgame::GetPadInput();
	if(!in.aimPose[0].valid && !in.aimPose[1].valid &&
	   !in.gripPose[0].valid && !in.gripPose[1].valid)
		return true;
	return false;
}

bool GetBodyFrame(CVector &eyePos, CVector &bodyRight, CVector &bodyForward, CVector &bodyUp) {
	eyePos = TheCamera.GetPosition();
	if(CVehicle *v = FindPlayerVehicle()) {
		bodyRight = v->GetRight();
		bodyForward = v->GetForward();
		bodyUp = v->GetUp();
		return true;
	}
	CVector fwd(0.0f, 1.0f, 0.0f);
	if(CPlayerPed *ped = FindPlayerPed()) {
		fwd = ped->GetForward();
	} else {
		fwd = TheCamera.GetForward();
	}
	fwd.z = 0.0f;
	const float len = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y);
	if(len < 0.001f) {
		fwd = TheCamera.GetForward();
		fwd.z = 0.0f;
		const float camLen = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y);
		if(camLen > 0.001f) fwd *= (1.0f / camLen);
		else fwd = CVector(0.0f, 1.0f, 0.0f);
	} else {
		fwd *= (1.0f / len);
	}
	bodyForward = fwd;
	bodyUp = CVector(0.0f, 0.0f, 1.0f);
	bodyRight = CVector(bodyForward.y, -bodyForward.x, 0.0f);
	return true;
}

bool GetHandBasis(int hand, bool useGrip, CVector &originOut,
                  CVector &rightOut, CVector &upOut, CVector &forwardOut) {
	const auto &input = androidgame::GetPadInput();
	const auto &pose = useGrip ? input.gripPose[hand] : input.aimPose[hand];
	if(!pose.valid) return false;
	float r[3], u[3], f[3], o[3];
	if(!rw::vulkan::playPoseToFirstPersonWorld(pose.position, pose.orientation, r, u, f, o))
		return false;
	originOut = CVector(o[0], o[1], o[2]);
	rightOut = CVector(r[0], r[1], r[2]);
	upOut = CVector(u[0], u[1], u[2]);
	forwardOut = CVector(f[0], f[1], f[2]);
	return true;
}

bool GetHandWorldPose(int hand, bool useGrip, CVector &originOut, CVector &forwardOut) {
	CVector r, u;
	return GetHandBasis(hand, useGrip, originOut, r, u, forwardOut);
}

bool BuildHolsterPlane(Plane &p) {
	LoadSettings();
	if(gHolsterSlot == HolsterOff) return false;
	if(!CanUseWorldVr()) return false;
	if(CPlayerPed *ped = FindPlayerPed()) {
		if(ped->DyingOrDead()) return false;
	}
	CVector origin, bodyRight, bodyUp, bodyForward;
	if(!OculusVR::GetQuestHolsterBodyFrame(&origin, &bodyRight, &bodyUp, &bodyForward)) {
		if(!GetBodyFrame(origin, bodyRight, bodyForward, bodyUp)) return false;
	}

	float ox = -0.12f, oy = 0.16f, oz = -0.28f;
	float yawDeg = 18.0f;
	switch(gHolsterSlot) {
	case HolsterLeftChest:   ox = -0.12f; oy = 0.09f; oz = -0.28f; yawDeg = 18.0f; break;
	case HolsterCenterChest: ox =  0.00f; oy = 0.06f; oz = -0.24f; yawDeg =  0.0f; break;
	case HolsterRightChest:  ox =  0.12f; oy = 0.09f; oz = -0.28f; yawDeg = -18.0f; break;
	case HolsterLeftWaist:   ox = -0.21f; oy = 0.05f; oz = -0.54f; yawDeg = 72.0f; break;
	case HolsterRightWaist:  ox =  0.21f; oy = 0.05f; oz = -0.54f; yawDeg = -72.0f; break;
	default: return false;
	}

	p.origin = origin + bodyRight * ox + bodyForward * oy + bodyUp * oz;
	const float rad = yawDeg * kDegToRad;
	const float cy = std::cos(rad), sy = std::sin(rad);
	const CVector outRight = bodyRight * cy - bodyForward * sy;
	const CVector outNormal = bodyForward * cy + bodyRight * sy;
	p.right = bodyUp * (-1.0f);
	p.up = outRight;
	p.normal = outNormal;
	p.width = kHolsteredWidthM;
	return true;
}

bool BuildHeldPlane(int hand, Plane &p) {
	if(hand < 0 || hand > 1) return false;
	CVector handOrigin, handRight, handUp, handFwd;
	if(!GetHandBasis(hand, true, handOrigin, handRight, handUp, handFwd))
		return false;

	const float sideSign = (hand == 0) ? 1.0f : -1.0f;
	const float tilt = (float)gCalib.pdaPitchDeg * kDegToRad;
	const float ct = std::cos(tilt), st = std::sin(tilt);
	const CVector baseNormal = handUp * ct + handFwd * st;
	const CVector baseUp = handFwd * ct - handUp * st;
	const CVector baseRight = handRight;

	const float yawIn = (float)gCalib.pdaYawDeg * sideSign * kDegToRad;
	const float cy = std::cos(yawIn), sy = std::sin(yawIn);

	CVector yawRight = baseRight * cy + baseNormal * sy;
	CVector yawNormal = baseNormal * cy - baseRight * sy;
	CVector yawUp = baseUp;

	const float roll = (float)gCalib.pdaRollDeg * sideSign * kDegToRad;
	const float cr = std::cos(roll), sr = std::sin(roll);
	p.right = yawRight * cr + yawUp * sr;
	p.up = yawUp * cr - yawRight * sr;
	p.normal = yawNormal;
	p.width = kHandheldWidthM;

	p.origin = handOrigin
	           + p.right * ((p.width * 0.50f + (float)gCalib.pdaXmm * 0.001f) * sideSign)
	           + p.up * ((float)gCalib.pdaYmm * 0.001f)
	           + p.normal * ((float)gCalib.pdaZmm * 0.001f);
	return true;
}

void RecenterToHead() {
	CVector eyePos, bodyRight, bodyForward, bodyUp;
	if(!GetBodyFrame(eyePos, bodyRight, bodyForward, bodyUp)) return;
	CVector headFwd = TheCamera.GetForward();
	const float rightComp = DotProduct(headFwd, bodyRight);
	const float fwdComp = DotProduct(headFwd, bodyForward);
	float yawDelta = 0.0f;
	if(rightComp * rightComp + fwdComp * fwdComp > 0.0001f) {
		yawDelta = std::atan2(rightComp, fwdComp) * kRadToDeg;
	}
	const float dist = std::clamp(std::sqrt(gAnchor.right * gAnchor.right + gAnchor.forward * gAnchor.forward), 0.35f, 1.10f);
	const float rad = yawDelta * kDegToRad;
	gAnchor.right = std::sin(rad) * dist;
	gAnchor.forward = std::cos(rad) * dist;
	gAnchor.yawDeg = yawDelta;
	gAnchor.pinned = false;
	gHasPinnedPlane = false;
	gAnchor.ClampValues();
	gNeedsRecenter = false;
}

bool BuildPlane(Plane &p) {
	LoadSettings();
	if(!CanShowWorldPda()) return false;

	if(gHeldHand >= 0) {
		if(BuildHeldPlane(gHeldHand, p))
			return true;
	}

	if(gNeedsRecenter) {
		RecenterToHead();
	}

	if(gAnchor.pinned && gHasPinnedPlane) {
		p = gPinnedPlane;
		p.width = gAnchor.width;
		return true;
	}

	CVector eyePos, bodyRight, bodyForward, bodyUp;
	if(!GetBodyFrame(eyePos, bodyRight, bodyForward, bodyUp)) return false;

	p.origin = eyePos + bodyRight * gAnchor.right + bodyForward * gAnchor.forward + bodyUp * gAnchor.up;

	const float yaw = gAnchor.yawDeg * kDegToRad;
	const float pitch = gAnchor.pitchDeg * kDegToRad;
	const float cy = std::cos(yaw), sy = std::sin(yaw);
	const float cp = std::cos(pitch), sp = std::sin(pitch);

	CVector yawFwd = bodyForward * cy + bodyRight * sy;
	CVector yawRight = bodyRight * cy - bodyForward * sy;

	p.right = yawRight;
	p.normal = (yawFwd * (-cp)) + (bodyUp * (-sp));
	p.up = (bodyUp * cp) + (yawFwd * (-sp));
	p.width = gAnchor.width;
	return true;
}

// --- Helpers for GTA III strings, Save Slots, Map, Logs, Camera ---

std::string WideToCleanAscii(const wchar *w, bool stripColorMarkers = true) {
	if(!w) return {};
	std::string out;
	while(*w) {
		const uint16 ch = (uint16)(*w++);
		if(stripColorMarkers && ch == '~') {
			if(*w) ++w;
			if(*w == '~') ++w;
			continue;
		}
		if(ch == '\n' || ch == '\r' || ch == '\t') {
			out.push_back(' ');
		} else if(ch >= 32 && ch < 127) {
			out.push_back((char)ch);
		} else if(ch >= 0xC0 && ch <= 0xFF) {
			// Basic Latin-1 accented ASCII fold so 5x7 glyphs display cleanly
			out.push_back('?');
		}
	}
	while(!out.empty() && out.back() == ' ') out.pop_back();
	return out;
}

void RefreshGameEntries() {
	PcSaveHelper.PopulateSlotInfo();
	gGameEntries.clear();

	if(gGameTab == 0) {
		// NEW / LOAD tab: New Game, blank spacer, Autosave, then Slots 1..8
		gGameEntries.push_back({ GameEntry::ActionNewGame, 0, "NEW GAME", "START", true });
		gGameEntries.push_back({ GameEntry::ActionSpacer, 0, "", "", false });

		// Probe autosave header without mutating streaming
		std::string autoMission = "EMPTY";
		std::string autoDate;
		bool autoValid = false;
		char autoPath[300] = {};
		if(GetSaveFileName(AUTOSAVE_SLOT, autoPath, sizeof(autoPath))) {
			int f = CFileMgr::OpenFile(autoPath, "rb");
			if(f != 0) {
				struct SaveDateTimeHdr {
					uint16_t wYear;
					uint16_t wMonth;
					uint16_t wDayOfWeek;
					uint16_t wDay;
					uint16_t wHour;
					uint16_t wMinute;
					uint16_t wSecond;
					uint16_t wMilliseconds;
				};
				static_assert(sizeof(SaveDateTimeHdr) == 16, "SaveDateTimeHdr must match SYSTEMTIME layout");
				struct {
					int32_t size;
					wchar FileName[24];
					SaveDateTimeHdr SaveDateTime;
				} hdr{};
				if(CFileMgr::Read(f, (char*)&hdr, sizeof(hdr)) == sizeof(hdr)) {
					hdr.FileName[23] = 0;
					std::string name = WideToCleanAscii(hdr.FileName);
					if(!name.empty()) {
						autoMission = name;
						autoValid = true;
						static const char *const kMonthKeys[12] = {
							"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
							"JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
						};
						std::string monthStr;
						if(hdr.SaveDateTime.wMonth >= 1 && hdr.SaveDateTime.wMonth <= 12) {
							monthStr = WideToCleanAscii(TheText.Get(kMonthKeys[hdr.SaveDateTime.wMonth - 1]));
						}
						char dbuf[40];
						if(!monthStr.empty()) {
							std::snprintf(dbuf, sizeof(dbuf), "%02d %s %04d %02d:%02d:%02d",
							              (int)hdr.SaveDateTime.wDay, monthStr.c_str(),
							              (int)hdr.SaveDateTime.wYear, (int)hdr.SaveDateTime.wHour,
							              (int)hdr.SaveDateTime.wMinute, (int)hdr.SaveDateTime.wSecond);
						} else {
							std::snprintf(dbuf, sizeof(dbuf), "%02d/%02d/%04d %02d:%02d:%02d",
							              (int)hdr.SaveDateTime.wDay, (int)hdr.SaveDateTime.wMonth,
							              (int)hdr.SaveDateTime.wYear, (int)hdr.SaveDateTime.wHour,
							              (int)hdr.SaveDateTime.wMinute, (int)hdr.SaveDateTime.wSecond);
						}
						autoDate = dbuf;
					}
				}
				CFileMgr::CloseFile(f);
			}
		}
		gGameEntries.push_back({
			GameEntry::ActionLoadAutosave, AUTOSAVE_SLOT,
			autoValid ? ("AUTOSAVE: " + autoMission) : "AUTOSAVE (EMPTY)",
			autoDate, autoValid
		});

		for(int s = 0; s < SLOT_COUNT; ++s) {
			const int status = Slots[s + 1];
			std::string title;
			std::string date;
			bool ok = (status == SLOT_OK);
			if(status == SLOT_EMPTY) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (EMPTY)", s + 1);
				title = buf;
			} else if(status == SLOT_INCOMPATIBLE) {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) title = "INCOMPATIBLE SAVE";
			} else if(status == SLOT_CORRUPTED) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (CORRUPT)", s + 1);
				title = buf;
			} else {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) {
					char buf[32];
					std::snprintf(buf, sizeof(buf), "SAVE SLOT %d", s + 1);
					title = buf;
				}
				date = WideToCleanAscii(GetSavedGameDateAndTime(s));
			}
			gGameEntries.push_back({ GameEntry::ActionLoadSlot, s, title, date, ok });
		}
	} else if(gGameTab == 1) {
		// SAVE tab: quick-save anywhere (except on a mission / unavailable states)
		const bool canSave = CanQuickSaveGame();
		gGameLastCanQuickSave = canSave;
		if(!canSave) {
			const char *reason = CTheScripts::IsPlayerOnAMission()
				? "SAVE UNAVAILABLE DURING MISSION"
				: (CPad::bMissionCheatUsed ? "SAVE DISABLED (MISSION CHEAT)" : "SAVE CURRENTLY UNAVAILABLE");
			gGameEntries.push_back({ GameEntry::ActionNone, 0, reason, "", false });
			gGameEntries.push_back({ GameEntry::ActionSpacer, 0, "", "", false });
		}
		for(int s = 0; s < SLOT_COUNT; ++s) {
			const int status = Slots[s + 1];
			std::string title;
			std::string date;
			if(status == SLOT_EMPTY) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (EMPTY)", s + 1);
				title = buf;
				if(canSave) date = "SAVE";
			} else if(status == SLOT_INCOMPATIBLE) {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) title = "INCOMPATIBLE SAVE";
				if(canSave) date = "OVERWRITE";
			} else if(status == SLOT_CORRUPTED) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (CORRUPT)", s + 1);
				title = buf;
				if(canSave) date = "OVERWRITE";
			} else {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) {
					char buf[32];
					std::snprintf(buf, sizeof(buf), "SAVE SLOT %d", s + 1);
					title = buf;
				}
				date = WideToCleanAscii(GetSavedGameDateAndTime(s));
				if(date.empty() && canSave) date = "OVERWRITE";
			}
			gGameEntries.push_back({ GameEntry::ActionSaveSlot, s, title, date, canSave });
		}
	} else {
		// DELETE tab: manual save slots 1..8 only (no New Game, no Autosave)
		for(int s = 0; s < SLOT_COUNT; ++s) {
			const int status = Slots[s + 1];
			bool present = (status != SLOT_EMPTY);
			std::string title;
			std::string date;
			if(!present) {
				char buf[32];
				std::snprintf(buf, sizeof(buf), "SLOT %d (EMPTY)", s + 1);
				title = buf;
			} else {
				title = WideToCleanAscii(GetNameOfSavedGame(s));
				if(title.empty()) {
					char buf[32];
					std::snprintf(buf, sizeof(buf), "SAVE SLOT %d", s + 1);
					title = buf;
				}
				date = WideToCleanAscii(GetSavedGameDateAndTime(s));
			}
			gGameEntries.push_back({ GameEntry::ActionDeleteSlot, s, title, date, present });
		}
	}
	gGameSelection = std::clamp(gGameSelection, 0, std::max(0, (int)gGameEntries.size() - 1));
	gGameScroll = std::clamp(gGameScroll, 0, std::max(0, (int)gGameEntries.size() - AppRowsVisible));
}

void RefreshLogsRows() {
	gLogsRows.clear();
	gLogsHeader.clear();
	if(gLogsTab == 0) {
		std::string rating = WideToCleanAscii(CStats::FindCriminalRatingString());
		char hdr[96];
		std::snprintf(hdr, sizeof(hdr), "CRIMINAL RATING: %s (%d)",
		              rating.empty() ? "NONE" : rating.c_str(),
		              (int)CStats::FindCriminalRatingNumber());
		gLogsHeader = hdr;

		const int totalStats = FrontEndMenuManager.ConstructStatLine(99999);
		for(int r = 0; r < totalStats; ++r) {
			FrontEndMenuManager.ConstructStatLine(r);
			std::string left = WideToCleanAscii(gUString);
			std::string right = WideToCleanAscii(gUString2);
			if(left.empty() && right.empty()) continue;
			QuestPdaUi::RowView rv;
			rv.label = left;
			rv.value = right;
			rv.available = true;
			gLogsRows.push_back(std::move(rv));
		}
	} else {
		for(int i = NUMPREVIOUSBRIEFS - 1; i >= 0; --i) {
			const tPreviousBrief &brief = CMessages::PreviousBriefs[i];
			if(!brief.m_pText) continue;
			CMessages::InsertNumberInString(brief.m_pText,
				brief.m_nNumber[0], brief.m_nNumber[1], brief.m_nNumber[2],
				brief.m_nNumber[3], brief.m_nNumber[4], brief.m_nNumber[5], gUString);
			CMessages::InsertStringInString(gUString, brief.m_pString);
			CMessages::InsertPlayerControlKeysInString(gUString);
			std::string text = WideToCleanAscii(gUString, true);
			if(text.empty()) continue;
			// Word-wrap to ~54 chars per line so scale 2 fits cleanly
			size_t pos = 0;
			bool firstLine = true;
			while(pos < text.size()) {
				size_t take = std::min<size_t>(54, text.size() - pos);
				if(pos + take < text.size()) {
					size_t sp = text.rfind(' ', pos + take);
					if(sp != std::string::npos && sp > pos) {
						take = sp - pos;
					}
				}
				std::string line = text.substr(pos, take);
				while(!line.empty() && line.front() == ' ') line.erase(line.begin());
				if(!line.empty()) {
					QuestPdaUi::RowView rv;
					rv.label = firstLine ? ("* " + line) : ("  " + line);
					rv.available = true;
					gLogsRows.push_back(std::move(rv));
					firstLine = false;
				}
				pos += take;
				while(pos < text.size() && text[pos] == ' ') ++pos;
			}
			gLogsRows.push_back({ "", "", false, false, false, -1.0f });
		}
		if(gLogsRows.empty()) {
			gLogsRows.push_back({ "NO RECENT BRIEF MESSAGES", "", false, false, false, -1.0f });
		}
	}
	const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
	gLogsSelection = std::clamp(gLogsSelection, 0, std::max(0, (int)gLogsRows.size() - 1));
	gLogsScroll = std::clamp(gLogsScroll, 0, std::max(0, (int)gLogsRows.size() - visCap));
}

void EnsureMapTextures() {
	if(gMapTxdAttempted) return;
	gMapTxdAttempted = true;
	const char *kTiles[9][2] = {
		{"mapTop01", "mapTop01A"}, {"mapTop02", "mapTop02A"}, {"mapTop03", "mapTop03A"},
		{"mapMid01", "mapMid01A"}, {"mapMid02", "mapMid02A"}, {"mapMid03", "mapMid03A"},
		{"mapBot01", "mapBot01A"}, {"mapBot02", "mapBot02A"}, {"mapBot03", "mapBot03A"},
	};
	gMapTxdSlot = CTxdStore::FindTxdSlot("pda_map");
	if(gMapTxdSlot == -1) gMapTxdSlot = CTxdStore::AddTxdSlot("pda_map");
	if(gMapTxdSlot == -1) return;

	bool loaded = false;
	const char *hdMapPath =
#ifdef __ANDROID__
		QuestUpstate::Active() ? "models/menu_map_upstate_quest.txd" : "models/menu_map_quest.txd";
#else
		QuestUpstate::Active() ? "models/menu_map_upstate_pcvr.txd" : "models/menu_map_pcvr.txd";
#endif
	char resolvedHdMapPath[1024];
	const char *openHdMapPath = ModelSets::ResolveAssetPath(hdMapPath, resolvedHdMapPath, sizeof(resolvedHdMapPath));
	RwStream *hdMapStream = RwStreamOpen(rwSTREAMFILENAME, rwSTREAMREAD, openHdMapPath);
	if(hdMapStream == nil && openHdMapPath != hdMapPath)
		hdMapStream = RwStreamOpen(rwSTREAMFILENAME, rwSTREAMREAD, hdMapPath);
	if(hdMapStream != nil) {
		loaded = CTxdStore::LoadTxd(gMapTxdSlot, hdMapStream);
		RwStreamClose(hdMapStream, nil);
	}
	if(!loaded && !CTxdStore::LoadTxd(gMapTxdSlot, "MODELS/MENU.TXD")) {
		return;
	}
	CTxdStore::AddRef(gMapTxdSlot);
	CTxdStore::PushCurrentTxd();
	CTxdStore::SetCurrentTxd(gMapTxdSlot);
	for(int i = 0; i < 9; ++i) {
		gMapTiles[i] = RwTextureRead(kTiles[i][0], kTiles[i][1]);
		if(gMapTiles[i]) RwTextureSetAddressing(gMapTiles[i], rwTEXTUREADDRESSCLAMP);
	}
	CTxdStore::PopCurrentTxd();
}

void ReleaseMapTextures() {
	for(int i = 0; i < 9; ++i) {
		if(gMapTiles[i]) {
			RwTextureDestroy(gMapTiles[i]);
			gMapTiles[i] = nil;
		}
	}
	if(gMapTxdSlot != -1) {
		CTxdStore::RemoveRef(gMapTxdSlot);
		gMapTxdSlot = -1;
	}
	gMapTxdAttempted = false;
}

void RecenterMapOnPlayer() {
	const CVector pos = FindPlayerCoors();
	gMapCenterX = std::clamp(pos.x, -2000.0f, 2000.0f);
	gMapCenterY = std::clamp(pos.y, -2000.0f, 2000.0f);
}

bool HasMapWaypoint() {
#ifdef MENU_MAP
	return CRadar::TargetMarkerId != -1;
#else
	return false;
#endif
}

void ClearMapWaypoint() {
#ifdef MENU_MAP
	if(CRadar::TargetMarkerId != -1) {
		CRadar::ToggleTargetMarker(0.0f, 0.0f);
	}
#endif
}

void PlaceMapWaypoint(float wx, float wy) {
#ifdef MENU_MAP
	wx = std::clamp(wx, -2000.0f, 2000.0f);
	wy = std::clamp(wy, -2000.0f, 2000.0f);
	if(CRadar::TargetMarkerId != -1) {
		CRadar::ToggleTargetMarker(0.0f, 0.0f);
	}
	CRadar::ToggleTargetMarker(wx, wy);
#else
	(void)wx;
	(void)wy;
#endif
}

void MapPixelToWorld(float px, float py, float &wxOut, float &wyOut) {
	const Rect &vp = MapViewportRect;
	const float vpCx = (vp.left + vp.right) * 0.5f;
	const float vpCy = (vp.top + vp.bottom) * 0.5f;
	const float worldPerPx = kMapWorldSize / (kMapSpanPxAt1x * gMapZoom);
	wxOut = std::clamp(gMapCenterX + (px - vpCx) * worldPerPx, -2000.0f, 2000.0f);
	wyOut = std::clamp(gMapCenterY - (py - vpCy) * worldPerPx, -2000.0f, 2000.0f);
}

void StepMapZoom(int direction) {
	const float nextNorm = MapZoomToNormalized(gMapZoom) + (float)direction * (1.0f / 12.0f);
	gMapZoom = MapZoomFromNormalized(nextNorm);
}

void ToggleMapTrackAction() {
	gMapTracking = !gMapTracking;
	if(gMapTracking) {
		gMapMarkMode = false;
		RecenterMapOnPlayer();
		std::snprintf(gNotice, sizeof(gNotice), "MAP TRACKING ON");
	} else {
		std::snprintf(gNotice, sizeof(gNotice), "MAP TRACKING OFF");
	}
}

void ToggleMapMarkAction() {
	if(gMapMarkMode) {
		gMapMarkMode = false;
		std::snprintf(gNotice, sizeof(gNotice), "WAYPOINT PLACEMENT CANCELLED");
	} else if(HasMapWaypoint()) {
		ClearMapWaypoint();
		std::snprintf(gNotice, sizeof(gNotice), "WAYPOINT CLEARED | PRESS X AGAIN TO MARK");
	} else {
		gMapMarkMode = true;
		gMapTracking = false;
		std::snprintf(gNotice, sizeof(gNotice), "MARK MODE | TAP MAP TO PLACE WAYPOINT");
	}
}

void SwitchApp(int newApp) {
	newApp = ClampApp(newApp);
	gModal = ModalNone;
	gMapMarkMode = false;
	gMapSuppressDragUntilLift = false;
	gActiveApp = newApp;
	gScrollOffset = 0;
	if(newApp == AppGame) {
		RefreshGameEntries();
	} else if(newApp == AppMap) {
		EnsureMapTextures();
		if(gMapTracking || gMapNeedsCenter) {
			RecenterMapOnPlayer();
			gMapNeedsCenter = false;
			gMapHasCenteredOnce = true;
		}
	} else if(newApp == AppMusic) {
		QuestPortableAudio::RefreshTracks();
	} else if(newApp == AppLogs) {
		RefreshLogsRows();
	}
	gTextureDirty = true;
}

void TriggerCameraCapture() {
	int32 sceneW = 1920, sceneH = 1080;
	rw::vulkan::getSceneResolution(&sceneW, &sceneH);
	const int32 capH = std::clamp(std::max(sceneH, (int32)1080), (int32)1080, (int32)2160);
	int32 capW = ((int32)std::round((float)capH * CameraAspectRatio(gCamAspect)) + 1) & ~1;
	capW = std::clamp(capW, (int32)64, (int32)2560);
	if(rw::vulkan::requestPdaCameraCapture(capW, capH)) {
		gCamFlash = 1.0f;
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gCamToast = "CAPTURING PHOTO...";
		gCamToastUntil = Now() + 2.0;
		gTextureDirty = true;
	}
}

void PollCameraCapture() {
	if(gCamSaveResultPending && gCamSaveDone.load()) {
		if(gCamSaveThread.joinable()) gCamSaveThread.join();
		gCamSaveResultPending = false;
		if(gCamSavedSuccess) {
			gCamToast = "SAVED: " + gCamSavedFilename;
		} else {
			gCamToast = "CAPTURE SAVE FAILED";
		}
		gCamToastUntil = Now() + 3.0;
		gTextureDirty = true;
	}

	uint8 *rgba = nil;
	int32 w = 0, h = 0;
	if(rw::vulkan::pollPdaCameraCapture(&rgba, &w, &h)) {
		if(gCamSaveThread.joinable()) gCamSaveThread.join();

		const char *root = platform::storageRoot();
		if(!root || !root[0]) root = platform::gameDataRoot();
#ifdef _WIN32
		std::filesystem::path dir = std::filesystem::u8path(root ? root : ".") / "captures";
#else
		std::filesystem::path dir = std::filesystem::path(root ? root : ".") / "captures";
#endif
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);

		std::time_t t = std::time(nullptr);
		std::tm tmBuf{};
#ifdef _WIN32
		localtime_s(&tmBuf, &t);
#else
		localtime_r(&t, &tmBuf);
#endif
		char stamp[32];
		std::snprintf(stamp, sizeof(stamp), "capture-%04d%02d%02d-%02d%02d%02d",
		              tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
		              tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
		std::string filename = std::string(stamp) + ".png";
		std::filesystem::path fullPath = dir / filename;
		for(int n = 1; std::filesystem::exists(fullPath, ec) && n < 100; ++n) {
			filename = std::string(stamp) + "-" + std::to_string(n) + ".png";
			fullPath = dir / filename;
		}

		gCamSavedFilename = filename;
		gCamSaveDone.store(false);
		gCamSaveResultPending = true;
#ifdef _WIN32
		const std::string pathStr = fullPath.u8string();
#else
		const std::string pathStr = fullPath.string();
#endif
		gCamSaveThread = std::thread([rgba, w, h, pathStr]() {
			const bool ok = rw::vulkan::writeRgbaPng(pathStr.c_str(), rgba, w, h) != 0;
			rw::vulkan::releasePdaCameraCapture(rgba);
			gCamSavedSuccess = ok;
			gCamSaveDone.store(true);
		});
	}
}

void ExecuteModalOk() {
	const ModalKind kind = gModal;
	const int slot = gModalSlot;
	gModal = ModalNone;
	gTextureDirty = true;

	if(kind == ModalNewGame) {
		QuestPortableAudio::Stop();
		androidgame::VrClosePdaMenu();
		OnMenuClosed();
		gPendingTransitionKind = 1;
		gPendingTransitionSlot = 0;
	} else if(kind == ModalLoadSlot) {
		char probeName[sizeof(LoadFileName)] = {};
		if(CheckDataNotCorrupt(slot, probeName)) {
			QuestPortableAudio::Stop();
			androidgame::VrClosePdaMenu();
			OnMenuClosed();
			gPendingTransitionKind = 2;
			gPendingTransitionSlot = slot;
		} else {
			std::snprintf(gNotice, sizeof(gNotice), "SAVE SLOT CORRUPT OR INVALID");
		}
	} else if(kind == ModalSaveSlot) {
		if(!CanQuickSaveGame()) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_FAIL, 0);
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "SAVE UNAVAILABLE RIGHT NOW");
		} else if(QuickSaveToSlot(slot)) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_SETTING_CHANGE, 0);
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "SAVED TO SLOT %d", slot + 1);
		} else {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_FAIL, 0);
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "SAVE GAME FAILED");
		}
	} else if(kind == ModalDeleteSlot) {
		if(PcSaveHelper.DeleteSlot(slot)) {
			RefreshGameEntries();
			std::snprintf(gNotice, sizeof(gNotice), "DELETED SAVE SLOT %d", slot + 1);
		} else {
			std::snprintf(gNotice, sizeof(gNotice), "DELETE SAVE FAILED");
		}
	} else if(kind == ModalDeleteInputProfile) {
		if(androidgame::VrControlsDeleteActiveProfileConfirmed()) {
			std::snprintf(gNotice, sizeof(gNotice), "INPUT PROFILE DELETED");
		}
	}
}

bool IsBackRowLabel(const std::string &label) {
	std::string up;
	up.reserve(label.size());
	for(unsigned char ch : label) up.push_back((char)std::toupper(ch));
	if(up == "BACK" || up == "RETURN" || up == "CLOSE") return true;
	if(up.compare(0, 8, "BACK TO ") == 0) return true;
	return false;
}

void SyncTabsWithMenuPage() {
	if(gActiveApp != AppSettings) return;
	const int page = androidgame::VrGetMenuPage();
	if(page == PageSettings) {
		const auto &tabs = GetTopTabs();
		const int target = tabs[gActiveTopTab].subTabs[gActiveSubTab].page;
		androidgame::VrSelectPdaPage(target);
		gLastPage = target;
		gScrollOffset = 0;
		return;
	}
	if(page != gLastPage) {
		int t = gActiveTopTab, s = gActiveSubTab;
		if(FindTabForPage(page, t, s)) {
			gActiveTopTab = t;
			gActiveSubTab = s;
		}
		gLastPage = page;
		gScrollOffset = 0;
	}
}

void BuildRowViews(const QuestNativeSettings::Page &page,
                   std::vector<QuestPdaUi::RowView> &rowsOut,
                   std::vector<int> &sourceIndicesOut,
                   bool stepperFlags[RowsVisible]) {
	rowsOut.clear();
	sourceIndicesOut.clear();

	if(page.rows.empty()) {
		if(!page.subtitle.empty()) {
			rowsOut.push_back({ page.subtitle, "", false, true, false, -1.0f });
			sourceIndicesOut.push_back(-1);
		}
		for(const auto &note : page.notes) {
			if(note.empty()) continue;
			if(note.find("PRESS ANY BUTTON") != std::string::npos) continue;
			rowsOut.push_back({ note, "", false, true, false, -1.0f });
			sourceIndicesOut.push_back(-1);
		}
	} else {
		rowsOut.reserve(page.rows.size());
		sourceIndicesOut.reserve(page.rows.size());
		for(size_t i = 0; i < page.rows.size(); ++i) {
			const auto &r = page.rows[i];
			if(IsBackRowLabel(r.label)) continue;
			QuestPdaUi::RowView v;
			v.label = r.label;
			v.value = r.value;
			v.selected = r.selected;
			v.available = r.available;
			v.sliderProgress = r.sliderProgress;
			v.hasStepper = r.available && !r.value.empty() && r.value != "OPEN";
			rowsOut.push_back(std::move(v));
			sourceIndicesOut.push_back((int)i);
		}
	}

	const int total = (int)rowsOut.size();
	const int maxScroll = std::max(0, total - RowsVisible);
	if(gLockMode) {
		for(int i = 0; i < total; ++i) {
			if(rowsOut[i].selected) {
				if(i < gScrollOffset) gScrollOffset = i;
				else if(i >= gScrollOffset + RowsVisible) gScrollOffset = i - RowsVisible + 1;
				break;
			}
		}
	}
	gScrollOffset = std::clamp(gScrollOffset, 0, maxScroll);

	for(int i = 0; i < RowsVisible; ++i) {
		const int idx = gScrollOffset + i;
		stepperFlags[i] = (idx < total) ? rowsOut[idx].hasStepper : false;
	}
}

void StartMoveGrab(int hand, bool viaRay, float rayDist, const CVector &grabPoint, const Plane &plane) {
	gGrab = {};
	gGrab.active = true;
	gGrab.resizing = false;
	gGrab.viaRay = viaRay;
	gGrab.hand = hand;
	gGrab.rayDist = rayDist;
	const CVector delta = grabPoint - plane.origin;
	gGrab.localOffsetRight = DotProduct(delta, plane.right);
	gGrab.localOffsetUp = DotProduct(delta, plane.up);
	gGrab.localOffsetNormal = DotProduct(delta, plane.normal);
}

void StartResizeGrab(int hand, bool viaRay, const Plane &plane) {
	gGrab = {};
	gGrab.active = true;
	gGrab.resizing = true;
	gGrab.viaRay = viaRay;
	gGrab.hand = hand;
	gGrab.startWidth = plane.width;
}

void HandleBackAction() {
	DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
	if(gModal != ModalNone) {
		gModal = ModalNone;
		gTextureDirty = true;
		return;
	}
	if(gActiveApp == AppHome) {
		SaveHandheldScreenState();
		androidgame::VrClosePdaMenu();
		OnMenuClosed();
		return;
	}
	if(gActiveApp == AppSettings) {
		if(!androidgame::VrPdaNavigateBack()) {
			SwitchApp(AppHome);
		} else {
			gScrollOffset = 0;
		}
		gTextureDirty = true;
		return;
	}
	SwitchApp(AppHome);
}

void HandlePageCycle(int direction, int settingsTotalRows) {
	DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
	if(gActiveApp == AppSettings) {
		if(androidgame::VrPdaCyclePage(direction)) {
			gScrollOffset = 0;
		} else if(settingsTotalRows > RowsVisible) {
			const int maxScroll = std::max(0, settingsTotalRows - RowsVisible);
			gScrollOffset = std::clamp(gScrollOffset + direction * RowsVisible, 0, maxScroll);
		}
	} else if(gActiveApp == AppGame) {
		const int maxScroll = std::max(0, (int)gGameEntries.size() - AppRowsVisible);
		gGameScroll = std::clamp(gGameScroll + direction * AppRowsVisible, 0, maxScroll);
	} else if(gActiveApp == AppLogs) {
		const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
		const int maxScroll = std::max(0, (int)gLogsRows.size() - visCap);
		gLogsScroll = std::clamp(gLogsScroll + direction * visCap, 0, maxScroll);
	} else if(gActiveApp == AppMusic && gMusicTab == 1) {
		const int maxScroll = std::max(0, (int)QuestPortableAudio::Tracks().size() - Mp3RowsVisible);
		gMusicMp3Scroll = std::clamp(gMusicMp3Scroll + direction * Mp3RowsVisible, 0, maxScroll);
	} else if(gActiveApp == AppCamera) {
		gCamAspect = (gCamAspect + AspectCount + direction) % AspectCount;
		SaveSettings();
	} else if(gActiveApp == AppMap) {
		StepMapZoom(direction);
	}
	gTextureDirty = true;
}

void ToggleLockMode() {
	gLockMode = !gLockMode;
	ResetLockNavState();
	DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
	std::snprintf(gNotice, sizeof(gNotice), "%s",
	              gLockMode ? "LOCK MODE ON | STICK NAVIGATES, L3+R3 UNLOCKS"
	                        : "LOCK MODE OFF | HAND / LASER INPUT RESTORED");
	gTextureDirty = true;
}

void ApplyDragAction(HitTarget::Kind kind, float px, float py, float dx, float dy) {
	if(gActiveApp == AppMap) {
		if(kind == HitTarget::MapViewport) {
			if(!gMapSuppressDragUntilLift && !gMapMarkMode &&
			   (std::fabs(dx) > 0.15f || std::fabs(dy) > 0.15f)) {
				const float worldPerPx = kMapWorldSize / (kMapSpanPxAt1x * gMapZoom);
				gMapCenterX = std::clamp(gMapCenterX - dx * worldPerPx, -2000.0f, 2000.0f);
				gMapCenterY = std::clamp(gMapCenterY + dy * worldPerPx, -2000.0f, 2000.0f);
				gMapTracking = false;
				gTextureDirty = true;
			}
		} else if(kind == HitTarget::MapZoomSlider) {
			gMapZoom = MapZoomFromNormalized(RatioX(px, MapZoomSliderRect));
			gTextureDirty = true;
		}
	} else if(gActiveApp == AppMusic && kind == HitTarget::MusicVolSlider) {
		const Rect &sr = (gMusicTab == 0) ? RadioVolSliderRect : Mp3VolSliderRect;
		QuestPortableAudio::SetVolume((int)std::round(RatioX(px, sr) * 100.0f));
		gTextureDirty = true;
	} else if(gActiveApp == AppCamera && kind == HitTarget::CamZoomSlider) {
		gCamZoom = 1.0f + RatioX(px, CamZoomSliderRect) * 3.0f;
		gTextureDirty = true;
	} else if(kind == HitTarget::ScrollTrack) {
		if(gActiveApp == AppGame) {
			const int maxScroll = std::max(0, (int)gGameEntries.size() - AppRowsVisible);
			gGameScroll = std::clamp((int)std::round(RatioY(py, AppScrollTrackRect) * (float)maxScroll), 0, maxScroll);
		} else if(gActiveApp == AppLogs) {
			const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
			const int maxScroll = std::max(0, (int)gLogsRows.size() - visCap);
			gLogsScroll = std::clamp((int)std::round(RatioY(py, AppScrollTrackRect) * (float)maxScroll), 0, maxScroll);
		} else if(gActiveApp == AppMusic && gMusicTab == 1) {
			const int maxScroll = std::max(0, (int)QuestPortableAudio::Tracks().size() - Mp3RowsVisible);
			gMusicMp3Scroll = std::clamp((int)std::round(RatioY(py, Mp3ScrollTrackRect) * (float)maxScroll), 0, maxScroll);
		}
		gTextureDirty = true;
	}
}

void ActivateHit(const HitTarget &hit, float hitPx, float hitPy, const std::vector<int> &sourceIndices) {
	if(hit.kind == HitTarget::None || hit.kind == HitTarget::BezelMove || hit.kind == HitTarget::BezelResize)
		return;

	const int totalRows = (int)sourceIndices.size();
	const int maxScroll = std::max(0, totalRows - RowsVisible);

	switch(hit.kind) {
	case HitTarget::Close:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
		SaveHandheldScreenState();
		androidgame::VrClosePdaMenu();
		OnMenuClosed();
		break;
	case HitTarget::Back:
	case HitTarget::BezelBack:
		HandleBackAction();
		break;
	case HitTarget::BezelHome:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		SwitchApp(AppHome);
		break;
	case HitTarget::BezelPrevPage:
		HandlePageCycle(-1, totalRows);
		break;
	case HitTarget::BezelNextPage:
		HandlePageCycle(1, totalRows);
		break;
	case HitTarget::Lock:
	case HitTarget::BezelLock:
		ToggleLockMode();
		break;
	case HitTarget::Pin: {
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		Plane p;
		if(gHeldHand >= 0 && BuildPlane(p)) {
			gHeldHand = -1;
			gHeldGripLatched = false;
			gPinnedPlane = p;
			gAnchor.width = DefaultWidth;
			gPinnedPlane.width = gAnchor.width;
			gHasPinnedPlane = true;
			gAnchor.pinned = true;
			std::snprintf(gNotice, sizeof(gNotice), "DETACHED & PINNED IN WORLD SPACE (15M RANGE)");
		} else if(!gAnchor.pinned && BuildPlane(p)) {
			gPinnedPlane = p;
			gHasPinnedPlane = true;
			gAnchor.pinned = true;
			std::snprintf(gNotice, sizeof(gNotice), "LOVEPAD PINNED IN WORLD SPACE (AUTO-CLOSES AT 15M)");
		} else {
			gAnchor.pinned = false;
			gHasPinnedPlane = false;
			std::snprintf(gNotice, sizeof(gNotice), "LOVEPAD FOLLOWING PLAYER");
		}
		break;
	}
	case HitTarget::Recenter:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gHeldHand = -1;
		gHeldGripLatched = false;
		RecenterToHead();
		SaveSettings();
		std::snprintf(gNotice, sizeof(gNotice), "LOVEPAD RECENTERED");
		break;

	case HitTarget::HomeTile: {
		static const int kTileApps[HomeTileCount] = {
			AppGame, AppMap, AppMusic, AppCamera, AppLogs, AppSettings
		};
		if(hit.index >= 0 && hit.index < HomeTileCount) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gHomeFocus = hit.index;
			SwitchApp(kTileApps[hit.index]);
		}
		break;
	}

	case HitTarget::DialogOk:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		ExecuteModalOk();
		break;
	case HitTarget::DialogCancel:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
		gModal = ModalNone;
		break;

	case HitTarget::AppTab:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(gActiveApp == AppGame) {
			gGameTab = std::clamp(hit.index, 0, GameTabCount - 1);
			gGameScroll = 0;
			gGameSelection = 0;
			RefreshGameEntries();
		} else if(gActiveApp == AppMusic) {
			gMusicTab = hit.index ? 1 : 0;
			if(gMusicTab == 1) QuestPortableAudio::RefreshTracks();
		} else if(gActiveApp == AppLogs) {
			gLogsTab = hit.index ? 1 : 0;
			gLogsScroll = 0;
			gLogsSelection = 0;
			RefreshLogsRows();
		}
		break;

	// Map controls
	case HitTarget::MapZoomOut:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		StepMapZoom(-1);
		break;
	case HitTarget::MapZoomIn:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		StepMapZoom(1);
		break;
	case HitTarget::MapZoomSlider:
		gMapZoom = MapZoomFromNormalized(RatioX(hitPx, MapZoomSliderRect));
		break;
	case HitTarget::MapTrack:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		ToggleMapTrackAction();
		break;
	case HitTarget::MapCenterOnce:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gMapTracking = false;
		gMapMarkMode = false;
		RecenterMapOnPlayer();
		std::snprintf(gNotice, sizeof(gNotice), "MAP CENTERED ON PLAYER");
		break;
	case HitTarget::MapMark:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		ToggleMapMarkAction();
		break;
	case HitTarget::MapViewport:
		if(gMapMarkMode) {
			float wx = 0.0f, wy = 0.0f;
			MapPixelToWorld(hitPx, hitPy, wx, wy);
			PlaceMapWaypoint(wx, wy);
			gMapMarkMode = false;
			gMapTracking = false;
			gMapSuppressDragUntilLift = true;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			std::snprintf(gNotice, sizeof(gNotice), "WAYPOINT SET ON MAP");
		}
		break;

	// Music controls
	case HitTarget::MusicRadioStation:
		if(hit.index >= 0 && hit.index < QuestPortableAudio::StationCount) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gMusicRadioSelection = hit.index;
			QuestPortableAudio::PlayRadio(hit.index);
		}
		break;
	case HitTarget::MusicTrack: {
		const int idx = gMusicMp3Scroll + hit.index;
		if(idx >= 0 && idx < (int)QuestPortableAudio::Tracks().size()) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gMusicMp3Selection = idx;
			QuestPortableAudio::PlayMp3Track(idx);
		}
		break;
	}
	case HitTarget::MusicPlayPause:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(gMusicTab == 0) {
			if(QuestPortableAudio::IsPlaying() &&
			   QuestPortableAudio::ActiveSource() == QuestPortableAudioCore::SourceRadio) {
				QuestPortableAudio::Stop();
			} else {
				QuestPortableAudio::PlayRadio(gMusicRadioSelection);
			}
		} else {
			QuestPortableAudio::TogglePlayPause();
		}
		break;
	case HitTarget::MusicStop:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
		QuestPortableAudio::Stop();
		break;
	case HitTarget::MusicPrev:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		QuestPortableAudio::SkipTrack(-1);
		gMusicMp3Selection = QuestPortableAudio::ActiveMp3TrackIndex();
		break;
	case HitTarget::MusicNext:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		QuestPortableAudio::SkipTrack(1);
		gMusicMp3Selection = QuestPortableAudio::ActiveMp3TrackIndex();
		break;
	case HitTarget::MusicShuffle:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		QuestPortableAudio::ToggleShuffle();
		break;
	case HitTarget::MusicVolDec:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		QuestPortableAudio::SetVolume(QuestPortableAudio::GetVolume() - 10);
		break;
	case HitTarget::MusicVolInc:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		QuestPortableAudio::SetVolume(QuestPortableAudio::GetVolume() + 10);
		break;
	case HitTarget::MusicVolSlider: {
		const Rect &sr = (gMusicTab == 0) ? RadioVolSliderRect : Mp3VolSliderRect;
		QuestPortableAudio::SetVolume((int)std::round(RatioX(hitPx, sr) * 100.0f));
		break;
	}

	// Camera controls
	case HitTarget::CamAspect:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gCamAspect = (gCamAspect + 1) % AspectCount;
		SaveSettings();
		break;
	case HitTarget::CamFlip:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gCamFront = !gCamFront;
		std::snprintf(gNotice, sizeof(gNotice), "%s",
		              gCamFront ? "CAMERA: FRONT (SELFIE)" : "CAMERA: BACK");
		break;
	case HitTarget::CamZoomOut:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gCamZoom = std::clamp(gCamZoom - 0.5f, 1.0f, 4.0f);
		break;
	case HitTarget::CamZoomIn:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gCamZoom = std::clamp(gCamZoom + 0.5f, 1.0f, 4.0f);
		break;
	case HitTarget::CamZoomSlider:
		gCamZoom = 1.0f + RatioX(hitPx, CamZoomSliderRect) * 3.0f;
		break;
	case HitTarget::CamCapture:
		TriggerCameraCapture();
		break;

	// Settings tabs & shared scroll / row actions
	case HitTarget::TopTab:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(hit.index >= 0 && hit.index < TopTabCount) {
			gActiveTopTab = hit.index;
			gActiveSubTab = 0;
			gScrollOffset = 0;
			const int target = GetTopTabs()[gActiveTopTab].subTabs[0].page;
			androidgame::VrSelectPdaPage(target);
			gLastPage = target;
		}
		break;
	case HitTarget::SubTab:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(hit.index >= 0 && hit.index < GetTopTabs()[gActiveTopTab].subTabCount) {
			gActiveSubTab = hit.index;
			gScrollOffset = 0;
			const int target = GetTopTabs()[gActiveTopTab].subTabs[gActiveSubTab].page;
			androidgame::VrSelectPdaPage(target);
			gLastPage = target;
		}
		break;
	case HitTarget::ScrollUp:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(gActiveApp == AppGame) gGameScroll = std::max(0, gGameScroll - 3);
		else if(gActiveApp == AppLogs) gLogsScroll = std::max(0, gLogsScroll - 3);
		else if(gActiveApp == AppMusic && gMusicTab == 1) gMusicMp3Scroll = std::max(0, gMusicMp3Scroll - 3);
		else gScrollOffset = std::max(0, gScrollOffset - 3);
		break;
	case HitTarget::ScrollDown:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		if(gActiveApp == AppGame) {
			const int ms = std::max(0, (int)gGameEntries.size() - AppRowsVisible);
			gGameScroll = std::min(ms, gGameScroll + 3);
		} else if(gActiveApp == AppLogs) {
			const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
			const int ms = std::max(0, (int)gLogsRows.size() - visCap);
			gLogsScroll = std::min(ms, gLogsScroll + 3);
		} else if(gActiveApp == AppMusic && gMusicTab == 1) {
			const int ms = std::max(0, (int)QuestPortableAudio::Tracks().size() - Mp3RowsVisible);
			gMusicMp3Scroll = std::min(ms, gMusicMp3Scroll + 3);
		} else {
			gScrollOffset = std::min(maxScroll, gScrollOffset + 3);
		}
		break;
	case HitTarget::ScrollTrack:
		ApplyDragAction(HitTarget::ScrollTrack, hitPx, hitPy, 0.0f, 0.0f);
		break;
	case HitTarget::DiagramPrevCtrl:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		androidgame::VrDiagramCycleController(-1);
		break;
	case HitTarget::DiagramNextCtrl:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		androidgame::VrDiagramCycleController(1);
		break;
	case HitTarget::DiagramCycleProfile:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		androidgame::VrDiagramCycleProfile(1);
		break;
	case HitTarget::DiagramToggleMode:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		androidgame::VrDiagramToggleLegendMode();
		break;
	case HitTarget::RowBody:
	case HitTarget::RowDec:
	case HitTarget::RowInc:
		if(gActiveApp == AppGame) {
			const int idx = gGameScroll + hit.index;
			if(idx >= 0 && idx < (int)gGameEntries.size() && gGameEntries[idx].available) {
				const GameEntry &ge = gGameEntries[idx];
				gGameSelection = idx;
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
				if(ge.action == GameEntry::ActionNewGame) {
					gModal = ModalNewGame;
					gModalFocus = 1;
				} else if(ge.action == GameEntry::ActionLoadAutosave || ge.action == GameEntry::ActionLoadSlot) {
					gModal = ModalLoadSlot;
					gModalSlot = ge.slot;
					gModalFocus = 1;
				} else if(ge.action == GameEntry::ActionSaveSlot) {
					if(CanQuickSaveGame()) {
						gModal = ModalSaveSlot;
						gModalSlot = ge.slot;
						gModalFocus = 1;
					} else {
						DMAudio.PlayFrontEndSound(SOUND_FRONTEND_FAIL, 0);
						RefreshGameEntries();
						std::snprintf(gNotice, sizeof(gNotice), "SAVE UNAVAILABLE RIGHT NOW");
					}
				} else if(ge.action == GameEntry::ActionDeleteSlot) {
					gModal = ModalDeleteSlot;
					gModalSlot = ge.slot;
					gModalFocus = 1;
				}
			}
		} else if(gActiveApp == AppSettings) {
			const int idx = gScrollOffset + hit.index;
			if(idx >= 0 && idx < totalRows && sourceIndices[idx] >= 0) {
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
				if(androidgame::VrGetMenuPage() == PageControls &&
				   androidgame::VrControlsIsDeleteProfileRow(sourceIndices[idx]) &&
				   androidgame::VrControlsCanDeleteActiveProfile()) {
					gModal = ModalDeleteInputProfile;
					gModalFocus = 1;
				} else {
					const int mode = (hit.kind == HitTarget::RowDec) ? -1 : (hit.kind == HitTarget::RowInc ? 1 : 0);
					androidgame::VrDispatchPdaRowAction(sourceIndices[idx], mode);
				}
			}
		}
		break;
	default:
		break;
	}
	gTextureDirty = true;
}

uint64_t HashState(const QuestPdaUi::RenderState &s) {
	uint64_t h = 14695981039346656037ull;
	auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ull; };
	auto mixStr = [&](const std::string &str) {
		mix(str.size());
		for(unsigned char ch : str) mix(ch);
	};
	mix((uint64_t)s.theme);
	mix((uint64_t)s.language);
	mix((uint64_t)s.activeApp);
	mix((uint64_t)s.activeTopTab);
	mix((uint64_t)s.activeSubTab);
	mix((uint64_t)s.appSubTab);
	mix((uint64_t)s.scrollOffset);
	mix((uint64_t)s.clockHours);
	mix((uint64_t)s.clockMinutes);
	mix((uint64_t)s.pinned);
	mix((uint64_t)s.locked);
	mix((uint64_t)s.homeFocus);
	mix((uint64_t)s.hasPrevNextPage);
	mix((uint64_t)s.hover.kind);
	mix((uint64_t)(s.hover.index + 16));
	mix((uint64_t)s.hasPointer);
	if(s.hasPointer) {
		mix((uint64_t)((int)s.pointerX / 2));
		mix((uint64_t)((int)s.pointerY / 2));
	}
	mix((uint64_t)s.modalOpen);
	if(s.modalOpen) {
		mix((uint64_t)s.modalFocus);
		mixStr(s.modalTitle);
		mixStr(s.modalBody);
	}
	mixStr(s.pageIndicator);
	mixStr(s.statusLine);
	mixStr(s.mapInfo);
	mix((uint64_t)(int)(s.mapZoom * 100.0f));
	mix((uint64_t)s.mapTracking);
	mix((uint64_t)s.mapMarkMode);
	mix((uint64_t)s.mapHasWaypoint);
	mix((uint64_t)s.musicPlaying);
	mix((uint64_t)s.musicPausedByCar);
	mix((uint64_t)s.musicShuffle);
	mix((uint64_t)(int)(s.musicVolume * 100.0f));
	mix((uint64_t)s.musicTrackScroll);
	mix((uint64_t)s.musicTrackSelected);
	mixStr(s.musicNowPlaying);
	mix((uint64_t)s.camAspect);
	mix((uint64_t)s.camFront);
	mix((uint64_t)(int)(s.camZoomFactor * 10.0f));
	mix((uint64_t)(int)(s.camShutterFlash * 20.0f));
	mixStr(s.camToast);
	mixStr(s.logsHeader);
	mix((uint64_t)s.controllerDiagram);
	if(s.controllerDiagram) {
		VrControllerDiagram::RenderRequest dreq;
		dreq.controller = VrControllerProfiles::ClampControllerType(s.diagramController);
		dreq.profile = s.diagramProfile;
		dreq.legendMode = VrControllerDiagram::ClampLegendMode(s.diagramLegendMode);
		dreq.isDetectedController = s.diagramDetected;
		dreq.showHeader = true;
		mix(VrControllerDiagram::HashRequest(dreq));
	}
	mix(s.rows.size());
	for(const auto &r : s.rows) {
		mixStr(r.label);
		mixStr(r.value);
		mix((uint64_t)((r.selected ? 1 : 0) | (r.available ? 2 : 0) | (r.hasStepper ? 4 : 0)));
		mix((uint64_t)(int)(r.sliderProgress * 100.0f));
	}
	return h;
}

bool EnsureTexture() {
	if(gTexture != nil && gRaster != nil) return true;
	gRaster = RwRasterCreate(Width, Height, 32,
	                         rwRASTERTYPETEXTURE | rwRASTERFORMAT8888 | rwRASTERFORMATMIPMAP);
	if(gRaster == nil) return false;
	rw::vulkan::setRasterForceAutoMipmaps(gRaster, gScreenAntiAliasing ? 1 : 0);
	gTexture = RwTextureCreate(gRaster);
	if(gTexture == nil) {
		RwRasterDestroy(gRaster);
		gRaster = nil;
		return false;
	}
	RwTextureSetFilterMode(gTexture, gScreenAntiAliasing ? rwFILTERLINEARMIPLINEAR : rwFILTERNEAREST);
	gTextureDirty = true;
	return true;
}

void UploadPixelsIfDirty(const QuestPdaUi::RenderState &state, bool forceAnim = false) {
	const uint64_t hash = HashState(state);
	if(!gTextureDirty && !forceAnim && hash == gLastContentHash) return;
	if(!EnsureTexture()) return;
	QuestPdaUi::Render(state, gPixels);
	uint8_t *dst = RwRasterLock(gRaster, 0, rwRASTERLOCKWRITE | rwRASTERLOCKNOFETCH);
	if(dst != nil) {
		std::memcpy(dst, gPixels, sizeof(gPixels));
		RwRasterUnlock(gRaster);
		gLastContentHash = hash;
		gTextureDirty = false;
	}
}

CVector PlanePoint(const Plane &p, float px, float py, float depth) {
	const float scale = p.width / (float)Width;
	return p.origin
	       + p.right * ((px - (float)Width * 0.5f) * scale)
	       + p.up * (((float)Height * 0.5f - py) * scale)
	       + p.normal * depth;
}

void DrawClippedPlaneQuad(const Plane &p, float x0, float y0, float x1, float y1,
                          const Rect &clip, float u0, float v0, float u1, float v1,
                          float depth, RwRaster *raster, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
	if(x1 <= x0 || y1 <= y0) return;
	const float cx0 = std::max(x0, clip.left);
	const float cy0 = std::max(y0, clip.top);
	const float cx1 = std::min(x1, clip.right);
	const float cy1 = std::min(y1, clip.bottom);
	if(cx1 <= cx0 || cy1 <= cy0) return;

	const float invW = 1.0f / (x1 - x0);
	const float invH = 1.0f / (y1 - y0);
	const float cu0 = u0 + (u1 - u0) * ((cx0 - x0) * invW);
	const float cu1 = u0 + (u1 - u0) * ((cx1 - x0) * invW);
	const float cv0 = v0 + (v1 - v0) * ((cy0 - y0) * invH);
	const float cv1 = v0 + (v1 - v0) * ((cy1 - y0) * invH);

	const CVector pts[4] = {
		PlanePoint(p, cx0, cy0, depth),
		PlanePoint(p, cx1, cy0, depth),
		PlanePoint(p, cx1, cy1, depth),
		PlanePoint(p, cx0, cy1, depth),
	};
	const float us[4] = { cu0, cu1, cu1, cu0 };
	const float vs[4] = { cv0, cv0, cv1, cv1 };
	RwIm3DVertex verts[4]{};
	for(int i = 0; i < 4; ++i) {
		RwIm3DVertexSetPos(&verts[i], pts[i].x, pts[i].y, pts[i].z);
		RwIm3DVertexSetRGBA(&verts[i], r, g, b, a);
		RwIm3DVertexSetU(&verts[i], us[i]);
		RwIm3DVertexSetV(&verts[i], vs[i]);
	}
	RwImVertexIndex idx[6] = { 0, 1, 2, 0, 2, 3 };
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, raster);
	const uint32 flags = raster ? (rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV)
	                            : (rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA);
	if(GameRender::BeginImmediate3D(verts, 4, nil, flags, GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
}

void RenderMapViewport(const Plane &p) {
	EnsureMapTextures();
	if(gMapTracking) {
		RecenterMapOnPlayer();
	}
	const float depth = p.width * 0.0052f;
	const Rect &vp = MapViewportRect;
	const float vpCx = (vp.left + vp.right) * 0.5f;
	const float vpCy = (vp.top + vp.bottom) * 0.5f;
	const float mapSpanPx = kMapSpanPxAt1x * gMapZoom;
	const float pxPerWorld = mapSpanPx / kMapWorldSize;

	auto worldToPx = [&](float wx, float wy, float &pxOut, float &pyOut) {
		pxOut = vpCx + (wx - gMapCenterX) * pxPerWorld;
		pyOut = vpCy - (wy - gMapCenterY) * pxPerWorld;
	};

	// Ocean background inside viewport
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERLINEAR);
	DrawClippedPlaneQuad(p, vp.left, vp.top, vp.right, vp.bottom, vp,
	                     0, 0, 1, 1, depth, nil, 16, 42, 68, 255);

	// 3x3 map tiles spanning world [-2000, +2000]
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)TRUE);
	float mapLeft, mapTop, mapRight, mapBottom;
	worldToPx(-2000.0f, 2000.0f, mapLeft, mapTop);
	worldToPx(2000.0f, -2000.0f, mapRight, mapBottom);
	const float tileW = (mapRight - mapLeft) / 3.0f;
	const float tileH = (mapBottom - mapTop) / 3.0f;

	for(int row = 0; row < 3; ++row) {
		for(int col = 0; col < 3; ++col) {
			RwTexture *tex = gMapTiles[row * 3 + col];
			RwRaster *ras = tex ? RwTextureGetRaster(tex) : nil;
			const float tx0 = mapLeft + col * tileW;
			const float ty0 = mapTop + row * tileH;
			if(ras) {
				DrawClippedPlaneQuad(p, tx0, ty0, tx0 + tileW, ty0 + tileH, vp,
				                     0.0f, 0.0f, 1.0f, 1.0f, depth, ras, 255, 255, 255, 255);
			}
		}
	}

	// Active radar blips
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)TRUE);
	const float blipDepth = depth;
	for(int i = 0; i < NUMRADARBLIPS; ++i) {
		const sRadarTrace &tr = CRadar::ms_RadarTrace[i];
		if(!tr.m_bInUse) continue;
		if(tr.m_eBlipDisplay != BLIP_DISPLAY_BLIP_ONLY && tr.m_eBlipDisplay != BLIP_DISPLAY_BOTH)
			continue;

		CVector worldPos = tr.m_vecPos;
		bool posOk = false;
		if(tr.m_eBlipType == BLIP_COORD || tr.m_eBlipType == BLIP_CONTACT_POINT) {
			if(tr.m_eBlipType == BLIP_CONTACT_POINT && CTheScripts::IsPlayerOnAMission()) continue;
			worldPos.x = tr.m_vec2DPos.x;
			worldPos.y = tr.m_vec2DPos.y;
			posOk = true;
		} else if(tr.m_eBlipType == BLIP_CAR) {
			if(CEntity *e = CPools::GetVehiclePool()->GetAt(tr.m_nEntityHandle)) {
				worldPos = e->GetPosition();
				posOk = true;
			}
		} else if(tr.m_eBlipType == BLIP_CHAR) {
			if(CPed *ped = CPools::GetPedPool()->GetAt(tr.m_nEntityHandle)) {
				worldPos = ped->InVehicle() && ped->m_pMyVehicle ? ped->m_pMyVehicle->GetPosition() : ped->GetPosition();
				posOk = true;
			}
		} else if(tr.m_eBlipType == BLIP_OBJECT) {
			if(CEntity *e = CPools::GetObjectPool()->GetAt(tr.m_nEntityHandle)) {
				worldPos = e->GetPosition();
				posOk = true;
			}
		}
		if(!posOk) continue;

		float bx, by;
		worldToPx(worldPos.x, worldPos.y, bx, by);
		if(bx < vp.left + 8.0f || bx > vp.right - 8.0f || by < vp.top + 8.0f || by > vp.bottom - 8.0f)
			continue;

		RwRaster *spriteRas = nil;
		if(tr.m_eRadarSprite > RADAR_SPRITE_NONE && tr.m_eRadarSprite < RADAR_SPRITE_COUNT) {
			CSprite2d *sp = CRadar::RadarSprites[tr.m_eRadarSprite];
			if(sp && sp->m_pTexture) spriteRas = RwTextureGetRaster(sp->m_pTexture);
		}
		if(spriteRas) {
			const float halfSize = (tr.m_eRadarSprite == RADAR_SPRITE_WAYPOINT) ? 12.0f : 10.0f;
			DrawClippedPlaneQuad(p, bx - halfSize, by - halfSize, bx + halfSize, by + halfSize, vp,
			                     0.0f, 0.0f, 1.0f, 1.0f, blipDepth, spriteRas, 255, 255, 255, 255);
		} else {
			uint32 col = CRadar::GetRadarTraceColour(tr.m_nColor, tr.m_bDim);
			uint8 cr = (uint8)(col >> 24), cg = (uint8)(col >> 16), cb = (uint8)(col >> 8);
			DrawClippedPlaneQuad(p, bx - 5.0f, by - 5.0f, bx + 5.0f, by + 5.0f, vp,
			                     0, 0, 1, 1, blipDepth, nil, 0, 0, 0, 255);
			DrawClippedPlaneQuad(p, bx - 4.0f, by - 4.0f, bx + 4.0f, by + 4.0f, vp,
			                     0, 0, 1, 1, blipDepth, nil, cr, cg, cb, 255);
		}
	}

	// Player position + heading arrow
	const CVector playerPos = FindPlayerCoors();
	float px, py;
	worldToPx(playerPos.x, playerPos.y, px, py);
	if(px >= vp.left + 8.0f && px <= vp.right - 8.0f && py >= vp.top + 8.0f && py <= vp.bottom - 8.0f) {
		float heading = FindPlayerHeading();
		const float s = std::sin(heading);
		const float co = std::cos(heading);
		auto rotPt = [&](float lx, float ly) {
			// In map pixel space, +Y is down, north (+worldY) is -Y
			const float rx = lx * co - ly * s;
			const float ry = lx * s + ly * co;
			return PlanePoint(p, px + rx, py - ry, blipDepth);
		};
		const CVector tipPt = rotPt(0.0f, 11.0f);
		const CVector leftPt = rotPt(-7.0f, -8.0f);
		const CVector rightPt = rotPt(7.0f, -8.0f);
		RwIm3DVertex tri[3]{};
		RwIm3DVertexSetPos(&tri[0], tipPt.x, tipPt.y, tipPt.z);
		RwIm3DVertexSetPos(&tri[1], leftPt.x, leftPt.y, leftPt.z);
		RwIm3DVertexSetPos(&tri[2], rightPt.x, rightPt.y, rightPt.z);
		for(int i = 0; i < 3; ++i) RwIm3DVertexSetRGBA(&tri[i], 255, 220, 40, 255);
		RwImVertexIndex idx[3] = { 0, 1, 2 };
		RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
		if(GameRender::BeginImmediate3D(tri, 3, nil, rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
		                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
			GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 3);
			GameRender::EndImmediate3D();
		}
	}
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERNEAREST);
}

void PublishCameraFrame(const Plane &p) {
	// Position active camera lens just outside the back or front face of the PDA
	const CVector camPos = gCamFront
		? (p.origin + p.normal * (p.width * 0.08f))
		: (p.origin - p.normal * (p.width * 0.08f));
	const CVector camRight = gCamFront ? (p.right * (-1.0f)) : p.right;
	const CVector camUp = p.up;
	const CVector camFwd = gCamFront ? p.normal : (p.normal * (-1.0f));
	const float baseFov = 58.0f * kDegToRad;
	const float fov = 2.0f * std::atan(std::tan(baseFov * 0.5f) / std::clamp(gCamZoom, 1.0f, 4.0f));
	const float aspect = CameraAspectRatio(gCamAspect);
	rw::vulkan::setPdaCameraFrame(&camPos.x, &camRight.x, &camUp.x, &camFwd.x, fov, aspect);
}

void RenderCameraViewport(const Plane &p) {
	PublishCameraFrame(p);

	RwRaster *camRas = rw::vulkan::getPdaCameraRaster();
	const Rect sub = CameraSubRect(gCamAspect);
	const float depth = p.width * 0.0052f;
	const float u0 = gCamFront ? 1.0f : 0.0f;
	const float u1 = gCamFront ? 0.0f : 1.0f;
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERLINEAR);
	if(camRas) {
		DrawClippedPlaneQuad(p, sub.left, sub.top, sub.right, sub.bottom, sub,
		                     u0, 0.0f, u1, 1.0f, depth, camRas, 255, 255, 255, 255);
	} else {
		DrawClippedPlaneQuad(p, sub.left, sub.top, sub.right, sub.bottom, sub,
		                     0, 0, 1, 1, depth, nil, 18, 24, 22, 255);
	}
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERNEAREST);
}

bool IsBezelButtonHighlighted(int role, float vx, float vy, const Palette &pal, Color &overrideOut) {
	if(role != 2 || vy > -0.31f) return false;
	auto matchHit = [&](HitTarget::Kind k) {
		return gHover.kind == k;
	};
	if(vx < -0.38f) {
		if(matchHit(HitTarget::BezelBack)) { overrideOut = pal.laserEnd; return true; }
	} else if(vx < -0.25f) {
		if(matchHit(HitTarget::BezelPrevPage)) { overrideOut = pal.laserEnd; return true; }
	} else if(vx > 0.38f) {
		if(gLockMode || matchHit(HitTarget::BezelLock)) { overrideOut = pal.laserEnd; return true; }
	} else if(vx > 0.25f) {
		if(matchHit(HitTarget::BezelNextPage)) { overrideOut = pal.laserEnd; return true; }
	}
	return false;
}

void RenderBlenderCasing(const Plane &p, const Palette &pal, bool showResizeHighlight) {
	static std::vector<RwIm3DVertex> verts;
	static std::vector<RwImVertexIndex> idx;
	verts.resize(QuestPdaMesh::VertexCount);
	idx.resize(QuestPdaMesh::IndexCount);

	const Color metallic = { 172, 178, 184 };
	const bool resizeActive = showResizeHighlight && ((gGrab.active && gGrab.resizing) || gHover.kind == HitTarget::BezelResize);
	const bool homeActive = (gActiveApp == AppHome || gHover.kind == HitTarget::BezelHome);
	const Color roleColors[5] = {
		pal.bezelOuter,
		pal.bezelInner,
		pal.bezelAccent,
		homeActive ? pal.laserEnd : metallic,
		resizeActive ? pal.laserEnd : pal.bezelAccent,
	};

	const float s = p.width;
	for(int i = 0; i < QuestPdaMesh::VertexCount; ++i) {
		const auto &src = QuestPdaMesh::kVertices[i];
		const CVector pos = p.origin + p.right * (src.x * s) + p.up * (src.y * s) + p.normal * (src.z * s);
		Color base = roleColors[src.role < 5 ? src.role : 0];
		Color btnOverride{};
		if(IsBezelButtonHighlighted(src.role, src.x, src.y, pal, btnOverride)) {
			base = btnOverride;
		}
		const float sh = (float)src.shade / 255.0f;
		RwIm3DVertex v{};
		RwIm3DVertexSetPos(&v, pos.x, pos.y, pos.z);
		RwIm3DVertexSetRGBA(&v,
		                    (uint8_t)std::min(255, (int)(base.r * sh)),
		                    (uint8_t)std::min(255, (int)(base.g * sh)),
		                    (uint8_t)std::min(255, (int)(base.b * sh)),
		                    255);
		verts[i] = v;
	}
	for(int i = 0; i < QuestPdaMesh::IndexCount; ++i) {
		idx[i] = (RwImVertexIndex)QuestPdaMesh::kIndices[i];
	}

	if(GameRender::BeginImmediate3D(verts.data(), verts.size(), nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx.data(), idx.size());
		GameRender::EndImmediate3D();
	}
}

void RenderPoweredOffScreen(const Plane &p, const Palette &pal) {
	const float z = p.width * 0.0045f;
	const CVector pts[4] = {
		PlanePoint(p, 0.0f, 0.0f, z),
		PlanePoint(p, (float)Width, 0.0f, z),
		PlanePoint(p, (float)Width, (float)Height, z),
		PlanePoint(p, 0.0f, (float)Height, z),
	};
	RwIm3DVertex verts[4]{};
	for(int i = 0; i < 4; ++i) {
		RwIm3DVertexSetPos(&verts[i], pts[i].x, pts[i].y, pts[i].z);
		RwIm3DVertexSetRGBA(&verts[i], (uint8_t)(pal.bg.r / 3), (uint8_t)(pal.bg.g / 3), (uint8_t)(pal.bg.b / 3), 255);
	}
	RwImVertexIndex idx[6] = { 0, 1, 2, 0, 2, 3 };
	if(GameRender::BeginImmediate3D(verts, 4, nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
}

void RenderScreenQuad(const Plane &p, bool alphaBlend) {
	if(gTexture == nil || gRaster == nil) return;
	const float z = p.width * 0.0052f;
	const CVector pts[4] = {
		PlanePoint(p, 0.0f, 0.0f, z),
		PlanePoint(p, (float)Width, 0.0f, z),
		PlanePoint(p, (float)Width, (float)Height, z),
		PlanePoint(p, 0.0f, (float)Height, z),
	};
	const float us[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
	const float vs[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

	RwIm3DVertex verts[4]{};
	for(int i = 0; i < 4; ++i) {
		RwIm3DVertexSetPos(&verts[i], pts[i].x, pts[i].y, pts[i].z);
		RwIm3DVertexSetRGBA(&verts[i], 255, 255, 255, 255);
		RwIm3DVertexSetU(&verts[i], us[i]);
		RwIm3DVertexSetV(&verts[i], vs[i]);
	}
	RwImVertexIndex idx[6] = { 0, 1, 2, 0, 2, 3 };

	const RwTextureFilterMode screenFilter =
		gScreenAntiAliasing ? rwFILTERLINEARMIPLINEAR : rwFILTERNEAREST;
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)(intptr_t)screenFilter);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)(intptr_t)(alphaBlend ? TRUE : FALSE));
	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, gRaster);
	if(GameRender::BeginImmediate3D(verts, 4, nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)(intptr_t)rwFILTERNEAREST);
}

HitContext BuildCurrentHitContext(int visibleRows, const bool *stepperFlags,
                                   bool controllerDiagram = false) {
	HitContext ctx;
	ctx.activeApp = gActiveApp;
	ctx.activeTopTab = gActiveTopTab;
	ctx.visibleRowCount = visibleRows;
	ctx.rowHasStepper = stepperFlags;
	ctx.modalOpen = (gModal != ModalNone);
	ctx.controllerDiagram = controllerDiagram;
	if(gActiveApp == AppGame) ctx.subTab = gGameTab;
	else if(gActiveApp == AppMusic) ctx.subTab = gMusicTab;
	else if(gActiveApp == AppLogs) ctx.subTab = gLogsTab;
	return ctx;
}

} // namespace

bool IsActive() {
	return CanShowWorldPda();
}

bool IsHeldInHand(int hand) {
	if(gHeldHand < 0) return false;
	return hand < 0 ? true : (gHeldHand == hand);
}

bool IsPointingHand(int hand) {
	if(hand < 0 || hand > 1) return false;
	return (gPointingHands & (1u << hand)) != 0;
}

void GetHoldHandRotationDeg(int hand, float &pitchDeg, float &yawDeg, float &rollDeg) {
	LoadSettings();
	const float mirror = (hand == 0) ? 1.0f : -1.0f;
	pitchDeg = (float)gCalib.holdHandPitchDeg;
	yawDeg = (float)gCalib.holdHandYawDeg * mirror;
	rollDeg = (float)gCalib.holdHandRollDeg * mirror;
}

void GetPointHandRotationDeg(int hand, float &pitchDeg, float &yawDeg, float &rollDeg) {
	LoadSettings();
	const float mirror = (hand == 1) ? 1.0f : -1.0f;
	pitchDeg = (float)gCalib.pointHandPitchDeg;
	yawDeg = (float)gCalib.pointHandYawDeg * mirror;
	rollDeg = (float)gCalib.pointHandRollDeg * mirror;
}

bool Interacting() {
	return gInteracting;
}

unsigned InteractingHands() {
	return gInteractingHands;
}

bool ConsumesOnFootA() {
	return gConsumedOnFootA;
}

bool ConsumesHandheldCameraControls(int hand) {
	if(!CanShowWorldPda() || gActiveApp != AppCamera || gHeldHand < 0) return false;
	return hand < 0 ? true : (gHeldHand == hand);
}

bool IsLockModeActive() {
	return gLockMode && CanShowWorldPda();
}

bool IsInSettingsApp() {
	return gActiveApp == AppSettings;
}

bool HasModalDialog() {
	return gModal != ModalNone;
}

bool IsCameraAppActive() {
	return CanShowWorldPda() && gActiveApp == AppCamera;
}

bool HasPendingGameTransition() {
	return gPendingTransitionKind != 0;
}

bool ConsumePendingGameTransition(bool &isLoadOut, int &slotOut) {
	if(gPendingTransitionKind == 0) return false;
	isLoadOut = (gPendingTransitionKind == 2);
	slotOut = gPendingTransitionSlot;
	gPendingTransitionKind = 0;
	gPendingTransitionSlot = 0;
	return true;
}

void OpenApp(int appId) {
	SwitchApp(appId);
}

void SyncSettingsSelection(int) {
	gTextureDirty = true;
}

bool ApplyFingerCollision(int hand, CVector &handPos, const CVector &rawTipPos) {
	if(hand < 0 || hand > 1 || gHeldHand == hand || gGrab.active) {
		if(hand >= 0 && hand < 2) gFingerApproachedFront[hand] = false;
		return false;
	}
	if(!CanShowWorldPda()) {
		gFingerApproachedFront[hand] = false;
		return false;
	}
	if(OculusVR::IsTrackedWeaponHeld(hand) || OculusVR::IsImmersiveSteeringHandleGrabbed(hand)) {
		gFingerApproachedFront[hand] = false;
		return false;
	}
	Plane p;
	if(!BuildPlane(p)) {
		gFingerApproachedFront[hand] = false;
		return false;
	}
	const CVector delta = rawTipPos - p.origin;
	const float ox = DotProduct(delta, p.right);
	const float oy = DotProduct(delta, p.up);
	const float oz = DotProduct(delta, p.normal);

	float px = 0.0f, py = 0.0f;
	LocalToPixel(ox, oy, p.width, px, py);
	const bool inXy = (px >= BezelLeft && px <= BezelRight && py >= BezelTop && py <= BezelBottom);
	if(!inXy || oz < -0.35f) {
		gFingerApproachedFront[hand] = false;
		return false;
	}
	if(oz >= 0.004f) {
		gFingerApproachedFront[hand] = true;
	}
	const float contactZ = p.width * 0.0052f + 0.007f;
	const float push = ComputeFingerCollisionPush(ox, oy, oz, p.width, gFingerApproachedFront[hand], contactZ);
	if(push > 0.0f) {
		handPos += p.normal * push;
		return true;
	}
	return false;
}

void UpdateLockedInput(const androidgame::PadInput &in, double now,
                       bool &allowSettingsFallbackOut, bool &settingsHomeReturnOut) {
	allowSettingsFallbackOut = false;
	settingsHomeReturnOut = false;
	if(!IsLockModeActive()) return;

	// L3 + R3 combo releases Lock mode cleanly
	const bool unlockCombo = in.leftStickClick && in.rightStickClick;
	if(unlockCombo && !gLockUnlockComboDown) {
		gLockUnlockComboDown = true;
		gLockADown = in.a;
		gLockBDown = in.b;
		gLockXDown = in.x;
		gLockYDown = in.y;
		gLockLtDown = in.leftTrigger >= 0.55f;
		gLockRtDown = in.rightTrigger >= 0.55f;
		ToggleLockMode();
		return;
	}
	gLockUnlockComboDown = unlockCombo;
	if(unlockCombo) return;

	// `now` comes from MonotonicMilliseconds() in vrdebug.cpp.
	const float dt = (gLockLastNowMs > 0.0 && now >= gLockLastNowMs)
		? std::clamp((float)((now - gLockLastNowMs) * 0.001), 0.001f, 0.1f)
		: 0.016f;
	gLockLastNowMs = now;

	const bool aEdge = in.a && !gLockADown;
	const bool bEdge = in.b && !gLockBDown;
	const bool xEdge = in.x && !gLockXDown;
	const bool yEdge = in.y && !gLockYDown;
	const bool ltHeld = in.leftTrigger >= 0.55f;
	const bool rtHeld = in.rightTrigger >= 0.55f;
	const bool ltEdge = ltHeld && !gLockLtDown;
	const bool rtEdge = rtHeld && !gLockRtDown;
	gLockADown = in.a;
	gLockBDown = in.b;
	gLockXDown = in.x;
	gLockYDown = in.y;
	gLockLtDown = ltHeld;
	gLockRtDown = rtHeld;

	// Hysteresis + millisecond initial/repeat cadence matching MenuNavigationPulse.
	auto axisPulse = [&](float val, bool invertY, int &dirState, double &repeatAtMs) -> bool {
		const float engage = 0.65f;
		const float release = 0.32f;
		if(dirState != 0) {
			const float signedVal = invertY ? -val : val;
			if(signedVal * (float)dirState < release) dirState = 0;
		}
		int requested = 0;
		const float v = invertY ? -val : val;
		if(v >= engage) requested = 1;
		else if(v <= -engage) requested = -1;

		if(dirState == 0) {
			if(requested == 0) { repeatAtMs = 0.0; return false; }
			dirState = requested;
			repeatAtMs = now + 380.0;
			return true;
		}
		if(requested != 0 && requested != dirState) {
			dirState = requested;
			repeatAtMs = now + 380.0;
			return true;
		}
		if(now >= repeatAtMs) {
			repeatAtMs = now + 135.0;
			return true;
		}
		return false;
	};
	const bool navPulseX = axisPulse(in.leftStickX, false, gLockNavDirX, gLockNavRepeatAtX);
	const bool navPulseY = axisPulse(in.leftStickY, true, gLockNavDirY, gLockNavRepeatAtY);
	const int dirX = gLockNavDirX;
	const int dirY = gLockNavDirY;

	// Modal Confirmation Dialog owns all locked inputs
	if(gModal != ModalNone) {
		if(navPulseX || xEdge || yEdge) {
			gModalFocus = 1 - gModalFocus;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(aEdge) {
			if(gModalFocus == 0) ExecuteModalOk();
			else {
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
				gModal = ModalNone;
				gTextureDirty = true;
			}
		} else if(bEdge) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
			gModal = ModalNone;
			gTextureDirty = true;
		}
		return;
	}

	// Delegate AppSettings to vrdebug's native settings navigation + X/Y tab switching
	if(gActiveApp == AppSettings) {
		if(xEdge || yEdge) {
			const int step = xEdge ? -1 : 1;
			gActiveTopTab = (gActiveTopTab + TopTabCount + step) % TopTabCount;
			gActiveSubTab = 0;
			gScrollOffset = 0;
			const int target = GetTopTabs()[gActiveTopTab].subTabs[0].page;
			androidgame::VrSelectPdaPage(target);
			gLastPage = target;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(ltEdge || rtEdge) {
			// Also check sub-tab or page cycling via LT/RT? No, LT/RT adjust setting values in vrdebug!
		}
		allowSettingsFallbackOut = true;
		return;
	}

	if(bEdge) {
		HandleBackAction();
		return;
	}

	if(gActiveApp == AppHome) {
		if(navPulseX) {
			const int row = gHomeFocus / 3;
			const int col = (gHomeFocus % 3 + 3 + dirX) % 3;
			gHomeFocus = row * 3 + col;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(navPulseY) {
			const int col = gHomeFocus % 3;
			const int row = (gHomeFocus / 3 + 2 + dirY) % 2;
			gHomeFocus = row * 3 + col;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(aEdge) {
			static const int kTileApps[HomeTileCount] = {
				AppGame, AppMap, AppMusic, AppCamera, AppLogs, AppSettings
			};
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			SwitchApp(kTileApps[std::clamp(gHomeFocus, 0, HomeTileCount - 1)]);
		}
		return;
	}

	if(gActiveApp == AppGame) {
		if(xEdge || yEdge) {
			const int step = xEdge ? -1 : 1;
			gGameTab = (gGameTab + GameTabCount + step) % GameTabCount;
			gGameScroll = 0;
			gGameSelection = 0;
			RefreshGameEntries();
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(navPulseY && !gGameEntries.empty()) {
			const int count = (int)gGameEntries.size();
			int guard = count;
			do {
				gGameSelection = (gGameSelection + count + dirY) % count;
			} while(gGameEntries[gGameSelection].action == GameEntry::ActionSpacer && --guard > 0);
			if(gGameSelection < gGameScroll) gGameScroll = gGameSelection;
			else if(gGameSelection >= gGameScroll + AppRowsVisible) gGameScroll = gGameSelection - AppRowsVisible + 1;
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(aEdge && gGameSelection >= 0 && gGameSelection < (int)gGameEntries.size()) {
			const GameEntry &ge = gGameEntries[gGameSelection];
			if(ge.available) {
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
				if(ge.action == GameEntry::ActionNewGame) { gModal = ModalNewGame; gModalFocus = 1; }
				else if(ge.action == GameEntry::ActionLoadAutosave || ge.action == GameEntry::ActionLoadSlot) {
					gModal = ModalLoadSlot; gModalSlot = ge.slot; gModalFocus = 1;
				} else if(ge.action == GameEntry::ActionSaveSlot) {
					if(CanQuickSaveGame()) {
						gModal = ModalSaveSlot; gModalSlot = ge.slot; gModalFocus = 1;
					} else {
						DMAudio.PlayFrontEndSound(SOUND_FRONTEND_FAIL, 0);
						RefreshGameEntries();
						std::snprintf(gNotice, sizeof(gNotice), "SAVE UNAVAILABLE RIGHT NOW");
					}
				} else if(ge.action == GameEntry::ActionDeleteSlot) {
					gModal = ModalDeleteSlot; gModalSlot = ge.slot; gModalFocus = 1;
				}
				gTextureDirty = true;
			}
		}
		return;
	}

	if(gActiveApp == AppMap) {
		const float panSpeed = 1250.0f / std::max(1.0f, gMapZoom);
		if(std::fabs(in.leftStickX) >= 0.15f) {
			gMapCenterX = std::clamp(gMapCenterX + in.leftStickX * panSpeed * dt, -2000.0f, 2000.0f);
			gMapTracking = false;
			gTextureDirty = true;
		}
		if(std::fabs(in.leftStickY) >= 0.15f) {
			gMapCenterY = std::clamp(gMapCenterY + in.leftStickY * panSpeed * dt, -2000.0f, 2000.0f);
			gMapTracking = false;
			gTextureDirty = true;
		}
		if(ltHeld) { gMapZoom = MapZoomFromNormalized(MapZoomToNormalized(gMapZoom) - 0.75f * dt); gTextureDirty = true; }
		if(rtHeld) { gMapZoom = MapZoomFromNormalized(MapZoomToNormalized(gMapZoom) + 0.75f * dt); gTextureDirty = true; }
		if(xEdge) {
			ToggleMapMarkAction();
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(yEdge) {
			ToggleMapTrackAction();
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(aEdge) {
			if(gMapMarkMode) {
				PlaceMapWaypoint(gMapCenterX, gMapCenterY);
				gMapMarkMode = false;
				gMapTracking = false;
				std::snprintf(gNotice, sizeof(gNotice), "WAYPOINT SET AT MAP CENTER");
			} else {
				gMapTracking = false;
				gMapMarkMode = false;
				RecenterMapOnPlayer();
				std::snprintf(gNotice, sizeof(gNotice), "MAP CENTERED ON PLAYER");
			}
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		return;
	}

	if(gActiveApp == AppMusic) {
		if(xEdge || yEdge) {
			gMusicTab = 1 - gMusicTab;
			if(gMusicTab == 1) QuestPortableAudio::RefreshTracks();
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(ltEdge) { QuestPortableAudio::SetVolume(QuestPortableAudio::GetVolume() - 10); gTextureDirty = true; }
		if(rtEdge) { QuestPortableAudio::SetVolume(QuestPortableAudio::GetVolume() + 10); gTextureDirty = true; }
		if(gMusicTab == 0) {
			if(navPulseY) {
				gMusicRadioSelection = (gMusicRadioSelection + QuestPortableAudio::StationCount + dirY) % QuestPortableAudio::StationCount;
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
				gTextureDirty = true;
			}
			if(aEdge) {
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
				QuestPortableAudio::PlayRadio(gMusicRadioSelection);
				gTextureDirty = true;
			}
		} else {
			const int count = (int)QuestPortableAudio::Tracks().size();
			if(navPulseY && count > 0) {
				gMusicMp3Selection = (gMusicMp3Selection + count + dirY) % count;
				if(gMusicMp3Selection < gMusicMp3Scroll) gMusicMp3Scroll = gMusicMp3Selection;
				else if(gMusicMp3Selection >= gMusicMp3Scroll + Mp3RowsVisible) gMusicMp3Scroll = gMusicMp3Selection - Mp3RowsVisible + 1;
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
				gTextureDirty = true;
			}
			if(aEdge) {
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
				if(count > 0 && QuestPortableAudio::ActiveMp3TrackIndex() != gMusicMp3Selection) {
					QuestPortableAudio::PlayMp3Track(gMusicMp3Selection);
				} else {
					QuestPortableAudio::TogglePlayPause();
				}
				gTextureDirty = true;
			}
		}
		return;
	}

	if(gActiveApp == AppCamera) {
		if(xEdge) {
			gCamAspect = (gCamAspect + 1) % AspectCount;
			SaveSettings();
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(yEdge) {
			gCamFront = !gCamFront;
			std::snprintf(gNotice, sizeof(gNotice), "%s",
			              gCamFront ? "CAMERA: FRONT (SELFIE)" : "CAMERA: BACK");
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(ltHeld) { gCamZoom = std::clamp(gCamZoom - 1.6f * dt, 1.0f, 4.0f); gTextureDirty = true; }
		if(rtHeld) { gCamZoom = std::clamp(gCamZoom + 1.6f * dt, 1.0f, 4.0f); gTextureDirty = true; }
		if(aEdge) {
			TriggerCameraCapture();
		}
		return;
	}

	if(gActiveApp == AppLogs) {
		if(xEdge || yEdge) {
			gLogsTab = 1 - gLogsTab;
			gLogsScroll = 0;
			gLogsSelection = 0;
			RefreshLogsRows();
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			gTextureDirty = true;
		}
		if(navPulseY && !gLogsRows.empty()) {
			const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
			const int maxScroll = std::max(0, (int)gLogsRows.size() - visCap);
			gLogsScroll = std::clamp(gLogsScroll + dirY, 0, maxScroll);
			gTextureDirty = true;
		}
		return;
	}
}

bool RayHitDistance(int hand, float &distanceOut) {
	Plane p;
	if(!BuildPlane(p)) return false;
	if(gHeldHand == hand) return false;
	if(OculusVR::IsTrackedWeaponHeld(hand) || OculusVR::IsImmersiveSteeringHandleGrabbed(hand))
		return false;
	CVector origin, dir;
	if(!GetHandWorldPose(hand, false, origin, dir)) return false;
	const CVector delta = origin - p.origin;
	float px, py, t;
	if(!Intersect(DotProduct(delta, p.right), DotProduct(delta, p.up), DotProduct(delta, p.normal),
	              DotProduct(dir, p.right), DotProduct(dir, p.up), DotProduct(dir, p.normal),
	              p.width, px, py, t, true))
		return false;
	distanceOut = t;
	return true;
}

void OnMenuOpened() {
	LoadSettings();
	gHeldHand = -1;
	gHeldGripLatched = false;
	gAnchor.pinned = false;
	gHasPinnedPlane = false;
	gNeedsRecenter = true;
	gGrab = {};
	gModal = ModalNone;
	gMapMarkMode = false;
	gMapSuppressDragUntilLift = false;
	gMapNeedsCenter = !gMapTracking;
	SwitchApp(AppHome);
	ResetLockNavState();
	gLockMode = HandsUnavailableForPda();
	if(gLockMode) {
		std::snprintf(gNotice, sizeof(gNotice), "LOCK MODE AUTO-ENABLED (L3+R3 TO UNLOCK)");
	} else {
		std::snprintf(gNotice, sizeof(gNotice), "LOVEOS 3.1 | TAP AN APP OR USE LASER");
	}
	for(auto &t : gTouch) t.Reset();
	for(int i = 0; i < 2; ++i) {
		gWasTouching[i] = false;
		gFingerApproachedFront[i] = false;
	}
	gLaserDragKind = HitTarget::None;
	gLaserDragHand = -1;
	gTextureDirty = true;
}

void OnMenuClosed() {
	gHeldHand = -1;
	gHeldGripLatched = false;
	gInteracting = false;
	gInteractingHands = 0;
	gPointingHands = 0;
	gLaserActive = false;
	gHasPointer = false;
	gHover = {};
	gGrab = {};
	gModal = ModalNone;
	gMapMarkMode = false;
	gMapSuppressDragUntilLift = false;
	gLockMode = false;
	ResetLockNavState();
	gConsumedOnFootA = false;
	gLaserDragKind = HitTarget::None;
	gLaserDragHand = -1;
	rw::vulkan::setPdaCameraWanted(0);
	for(auto &t : gTouch) t.Reset();
	for(int i = 0; i < 2; ++i) {
		gWasTouching[i] = false;
		gFingerApproachedFront[i] = false;
	}
}

void Update(bool blocked) {
	LoadSettings();
	const auto &input = androidgame::GetPadInput();
	const double now = Now();
	const float dt = gLastUpdateTime > 0.0 ? std::clamp((float)(now - gLastUpdateTime), 0.0f, 0.1f) : 0.016f;
	gLastUpdateTime = now;

	// Portable music & camera save completion ALWAYS service even while PDA is closed or locked.
	QuestPortableAudio::Service(dt);
	PollCameraCapture();

	if(gCamFlash > 0.0f) {
		gCamFlash = std::max(0.0f, gCamFlash - dt * 4.5f);
		gTextureDirty = true;
	}
	if(!gCamToast.empty() && now > gCamToastUntil) {
		gCamToast.clear();
		gTextureDirty = true;
	}

	// --- 0. Holster Grab & Handheld Release ---
	if(!blocked && CanUseWorldVr()) {
		if(gHeldHand < 0 && gHolsterSlot != HolsterOff) {
			Plane holsterPlane;
			if(BuildHolsterPlane(holsterPlane)) {
				for(int hand = 0; hand < 2; ++hand) {
					const bool grip = (hand ? input.rightGrip : input.leftGrip) >= 0.65f;
					const bool gripEdge = grip && !gGripDown[hand];
					if(!gripEdge) continue;
					if(OculusVR::IsTrackedWeaponHeld(hand) ||
					   OculusVR::IsImmersiveSteeringHandleGrabbed(hand) ||
					   OculusVR::IsHandNearHeldWeaponSupportOrBody(hand))
						continue;
					CVector handOrigin, handFwd;
					if(!GetHandWorldPose(hand, true, handOrigin, handFwd)) continue;
					const CVector diff = handOrigin - holsterPlane.origin;
					const float dist = std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z);
					if(dist <= GrabDistanceMetres(gHolsterGrabDist)) {
						gHeldHand = hand;
						gHeldGripLatched = true;
						gAnchor.pinned = false;
						gHasPinnedPlane = false;
						gGrab = {};
						gLockMode = false;
						ResetLockNavState();
						gModal = ModalNone;
						if(!gMapHasCenteredOnce || gHandheldSavedApp != AppMap) {
							gMapNeedsCenter = true;
						}
						androidgame::VrOpenPdaMenu();
						SwitchApp(gHandheldSavedApp);
						if(gHandheldSavedApp == AppSettings) {
							gActiveTopTab = gHandheldSavedTopTab;
							gActiveSubTab = gHandheldSavedSubTab;
							androidgame::VrSelectPdaPage(gHandheldSavedSettingsPage);
							gLastPage = gHandheldSavedSettingsPage;
						}
						DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
						std::snprintf(gNotice, sizeof(gNotice), "HANDHELD LOVEPAD | TAP WITH OTHER HAND OR PIN TO FLOAT");
						gTextureDirty = true;
						break;
					}
				}
			}
		} else if(gHeldHand >= 0) {
			const int h = gHeldHand;
			const float gripVal = h ? input.rightGrip : input.leftGrip;
			const bool gripLock = IsGripLockEnabled();
			bool shouldStow = false;
			if(OculusVR::IsTrackedWeaponHeld(h) || OculusVR::IsImmersiveSteeringHandleGrabbed(h)) {
				shouldStow = true;
			} else if(!gripLock) {
				if(gripVal <= 0.30f) shouldStow = true;
			} else {
				if(gripVal <= 0.30f) gHeldGripLatched = false;
				else if(gripVal >= 0.65f && !gHeldGripLatched) shouldStow = true;
			}
			if(shouldStow) {
				SaveHandheldScreenState();
				DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
				androidgame::VrClosePdaMenu();
				OnMenuClosed();
				for(int i = 0; i < 2; ++i) {
					gTriggerDown[i] = (i ? input.rightTrigger : input.leftTrigger) >= 0.55f;
					gGripDown[i] = (i ? input.rightGrip : input.leftGrip) >= 0.65f;
				}
				return;
			}
		}
	} else if(gHeldHand >= 0 && !CanUseWorldVr()) {
		gHeldHand = -1;
		gHeldGripLatched = false;
	}

	Plane plane;
	const bool available = BuildPlane(plane);
	rw::vulkan::setPdaCameraWanted((available && gActiveApp == AppCamera) ? 1 : 0);
	if(available && gActiveApp == AppCamera) {
		PublishCameraFrame(plane);
	}

	if(!available) {
		gInteracting = false;
		gInteractingHands = 0;
		gPointingHands = 0;
		gLaserActive = false;
		gHasPointer = false;
		gHover = {};
		gGrab = {};
		gLaserDragKind = HitTarget::None;
		gLaserDragHand = -1;
		for(int h = 0; h < 2; ++h) {
			gTouch[h].Reset();
			gWasTouching[h] = false;
			gFingerApproachedFront[h] = false;
			gTriggerDown[h] = (h ? input.rightTrigger : input.leftTrigger) >= 0.55f;
			gGripDown[h] = (h ? input.rightGrip : input.leftGrip) >= 0.65f;
		}
		gLaserBtnDown = false;
		gConsumedOnFootA = false;
		return;
	}

	// Auto-close if pinned in world space and player moves out of reach (> 15m).
	if(gHeldHand < 0 && gAnchor.pinned && gHasPinnedPlane) {
		const CVector diff = TheCamera.GetPosition() - gPinnedPlane.origin;
		const float distSq = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
		if(distSq > kPinnedMaxDistanceM * kPinnedMaxDistanceM) {
			gAnchor.pinned = false;
			gHasPinnedPlane = false;
			gNeedsRecenter = true;
			androidgame::VrClosePdaMenu();
			OnMenuClosed();
			return;
		}
	}

	SyncTabsWithMenuPage();
	if(gActiveApp == AppGame && gGameTab == 1 && CanQuickSaveGame() != gGameLastCanQuickSave) {
		RefreshGameEntries();
		gTextureDirty = true;
	}
	if(gActiveApp == AppMap && gMapTracking) {
		RecenterMapOnPlayer();
	}

	std::vector<QuestPdaUi::RowView> settingsRowViews;
	std::vector<int> sourceIndices;
	bool stepperFlags[RowsVisible] = {};
	int visibleRows = 0;
	bool settingsControllerDiagram = false;
	if(gActiveApp == AppSettings) {
		QuestNativeSettings::Page nativePage;
		androidgame::VrCollectPdaSettingsPage(nativePage);
		settingsControllerDiagram = nativePage.controllerDiagram;
		if(!settingsControllerDiagram) {
			BuildRowViews(nativePage, settingsRowViews, sourceIndices, stepperFlags);
			visibleRows = std::min((int)settingsRowViews.size() - gScrollOffset, RowsVisible);
		}
	} else if(gActiveApp == AppGame) {
		visibleRows = std::min((int)gGameEntries.size() - gGameScroll, AppRowsVisible);
	} else if(gActiveApp == AppLogs) {
		const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
		visibleRows = std::min((int)gLogsRows.size() - gLogsScroll, visCap);
	} else if(gActiveApp == AppMusic) {
		if(gMusicTab == 0) visibleRows = QuestPortableAudio::StationCount;
		else visibleRows = std::min((int)QuestPortableAudio::Tracks().size() - gMusicMp3Scroll, Mp3RowsVisible);
	}

	const HitContext hitCtx = BuildCurrentHitContext(visibleRows, stepperFlags, settingsControllerDiagram);

	// --- Handheld Camera dedicated zoom & shutter controls ---
	if(gActiveApp == AppCamera && gHeldHand >= 0 && gModal == ModalNone) {
		const int hh = gHeldHand;
		const float hhTrig = hh ? input.rightTrigger : input.leftTrigger;
		const bool hhTrigDown = hhTrig >= 0.55f;
		const bool hhTrigEdge = hhTrigDown && !gTriggerDown[hh];
		if(hhTrigEdge) {
			TriggerCameraCapture();
		}
		// Holding hand face buttons zoom without touching locomotion/turning sticks!
		const bool zOut = (hh == 0) ? input.x : input.a;
		const bool zIn = (hh == 0) ? input.y : input.b;
		if(zOut) { gCamZoom = std::clamp(gCamZoom - dt * 1.4f, 1.0f, 4.0f); gTextureDirty = true; }
		if(zIn)  { gCamZoom = std::clamp(gCamZoom + dt * 1.4f, 1.0f, 4.0f); gTextureDirty = true; }
	} else if(gActiveApp == AppCamera && gHeldHand < 0 && !gLockMode && gModal == ModalNone && !gGrab.active) {
		const bool chord = input.leftTrigger >= 0.70f && input.rightTrigger >= 0.70f &&
		                   !OculusVR::IsTrackedWeaponHeld(0) && !OculusVR::IsTrackedWeaponHeld(1);
		if(chord && !gCamChordDown) {
			TriggerCameraCapture();
		}
		gCamChordDown = chord;
	} else {
		gCamChordDown = false;
	}

	// Laser hold button: Hold A on foot, Hold X in vehicle
	const bool inVehicle = FindPlayerVehicle() != nil;
	const bool laserBtnHeld = !gLockMode && (inVehicle ? input.x : input.a);
	const double holdThreshold = inVehicle ? 0.30 : 0.15;
	if(laserBtnHeld && !gLaserBtnDown) {
		gLaserBtnSince = now;
	}
	const bool laserRequested = laserBtnHeld && (now - gLaserBtnSince >= holdThreshold);
	gConsumedOnFootA = !inVehicle && laserBtnHeld;
	gLaserBtnDown = laserBtnHeld;

	gInteractingHands = (gHeldHand >= 0) ? (1u << gHeldHand) : 0u;
	gPointingHands = 0;
	gHover = {};
	gHasPointer = false;
	gLaserActive = false;

	// --- Hand-to-hand transfer for handheld PDA ---
	if(gHeldHand >= 0) {
		const int other = 1 - gHeldHand;
		const bool otherGrip = (other ? input.rightGrip : input.leftGrip) >= 0.65f;
		const bool otherGripEdge = otherGrip && !gGripDown[other];
		if(otherGripEdge && !OculusVR::IsTrackedWeaponHeld(other) &&
		   !OculusVR::IsImmersiveSteeringHandleGrabbed(other)) {
			CVector otherOrigin, otherFwd;
			if(GetHandWorldPose(other, true, otherOrigin, otherFwd)) {
				const CVector diff = otherOrigin - plane.origin;
				const float dist = std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z);
				if(dist <= 0.22f) {
					gHeldHand = other;
					gHeldGripLatched = true;
					gInteractingHands = (1u << gHeldHand);
					DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
					BuildPlane(plane);
				}
			}
		}
	}

	// --- Active 1:1 bezel move / corner resize / two-hand resize (floating mode only) ---
	if(gHeldHand < 0 && gGrab.active) {
		const int h = gGrab.hand;
		const int other = 1 - h;
		const bool primaryHold = gGrab.resizing
			? ((h ? input.rightTrigger : input.leftTrigger) >= 0.45f)
			: ((h ? input.rightGrip : input.leftGrip) >= 0.45f);
		const bool otherGrip = !gGrab.resizing &&
			((other ? input.rightGrip : input.leftGrip) >= 0.55f) &&
			!OculusVR::IsTrackedWeaponHeld(other) &&
			!OculusVR::IsImmersiveSteeringHandleGrabbed(other);

		CVector handOrigin, handFwd;
		const bool poseOk = GetHandWorldPose(h, !gGrab.viaRay, handOrigin, handFwd);
		if(!primaryHold || !poseOk) {
			gGrab.active = false;
			SaveSettings();
		} else {
			gInteractingHands |= (1u << h);
			if(gGrab.viaRay) gLaserActive = true;

			if(gGrab.resizing) {
				CVector targetPt = handOrigin;
				if(gGrab.viaRay) {
					const CVector delta = handOrigin - plane.origin;
					const float oz = DotProduct(delta, plane.normal);
					const float dz = DotProduct(handFwd, plane.normal);
					if(oz > 0.0f && dz < -0.001f) {
						const float t = std::clamp(-oz / dz, 0.05f, 3.5f);
						targetPt = handOrigin + handFwd * t;
					}
				}
				const CVector local = targetPt - plane.origin;
				const float lx = DotProduct(local, plane.right);
				const float ly = DotProduct(local, plane.up);
				const float widthFromX = lx / 0.535f;
				const float widthFromY = (-ly) / 0.365f;
				const float desiredWidth = std::max(widthFromX, widthFromY);
				if(std::isfinite(desiredWidth) && desiredWidth > 0.05f) {
					gAnchor.width = desiredWidth;
					gAnchor.ClampValues();
				}
			} else if(otherGrip) {
				CVector otherOrigin, otherFwd;
				if(GetHandWorldPose(other, true, otherOrigin, otherFwd)) {
					gInteractingHands |= (1u << other);
					const CVector span = handOrigin - otherOrigin;
					const float dist = std::sqrt(span.x * span.x + span.y * span.y + span.z * span.z);
					if(!gGrab.twoHandResize) {
						gGrab.twoHandResize = true;
						gGrab.startTwoHandDist = std::max(0.08f, dist);
						gGrab.startWidth = gAnchor.width;
					} else if(gGrab.startTwoHandDist > 0.05f) {
						gAnchor.width = gGrab.startWidth * (dist / gGrab.startTwoHandDist);
						gAnchor.ClampValues();
					}
				}
			} else {
				gGrab.twoHandResize = false;
				const CVector grabWorldPt = gGrab.viaRay ? (handOrigin + handFwd * gGrab.rayDist) : handOrigin;
				const CVector offsetWorld = plane.right * gGrab.localOffsetRight
				                          + plane.up * gGrab.localOffsetUp
				                          + plane.normal * gGrab.localOffsetNormal;
				const CVector newOrigin = grabWorldPt - offsetWorld;
				if(gAnchor.pinned && gHasPinnedPlane) {
					gPinnedPlane.origin = newOrigin;
				} else {
					CVector eyePos, bodyRight, bodyForward, bodyUp;
					if(GetBodyFrame(eyePos, bodyRight, bodyForward, bodyUp)) {
						const CVector rel = newOrigin - eyePos;
						gAnchor.right = DotProduct(rel, bodyRight);
						gAnchor.forward = DotProduct(rel, bodyForward);
						gAnchor.up = DotProduct(rel, bodyUp);
						gAnchor.yawDeg = std::atan2(gAnchor.right, std::max(0.15f, gAnchor.forward)) * kRadToDeg;
						gAnchor.ClampValues();
					}
				}
			}
			BuildPlane(plane);
		}
	}

	// --- Dual-hand direct touch, bezel grab initiation, and laser pointer ---
	bool activated = false;
	for(int hand = 0; hand < 2; ++hand) {
		const bool trigger = (hand ? input.rightTrigger : input.leftTrigger) >= 0.55f;
		const bool grip = (hand ? input.rightGrip : input.leftGrip) >= 0.65f;
		const bool gripEdge = grip && !gGripDown[hand];
		const bool triggerEdge = trigger && !gTriggerDown[hand];

		if(gHeldHand == hand ||
		   OculusVR::IsImmersiveSteeringHandleGrabbed(hand) ||
		   OculusVR::IsTrackedWeaponHeld(hand)) {
			gTouch[hand].Reset();
			gWasTouching[hand] = false;
			if(gLaserDragHand == hand) {
				gLaserDragKind = HitTarget::None;
				gLaserDragHand = -1;
			}
			gTriggerDown[hand] = trigger;
			gGripDown[hand] = grip;
			continue;
		}

		// A. Direct fingertip touch & automatic index-finger pointing pose
		CVector handOriginCheck, handFwdCheck;
		if(!gGrab.active && GetHandWorldPose(hand, true, handOriginCheck, handFwdCheck)) {
			const CVector d = handOriginCheck - plane.origin;
			const float lx = std::fabs(DotProduct(d, plane.right));
			const float ly = std::fabs(DotProduct(d, plane.up));
			const float lz = DotProduct(d, plane.normal);
			if(lx <= plane.width * 0.95f && ly <= plane.width * 0.75f && lz >= -0.06f && lz <= 0.55f) {
				gPointingHands |= (1u << hand);
			}
		}

		CVector tip;
		if(!gGrab.active && OculusVR::GetTrackedRawIndexTip(hand, &tip)) {
			const CVector delta = tip - plane.origin;
			const float ox = DotProduct(delta, plane.right);
			const float oy = DotProduct(delta, plane.up);
			const float oz = DotProduct(delta, plane.normal);
			HitTarget touchHover;
			float px = 0.0f, py = 0.0f;
			bool nearSurf = false;
			HitTarget press = gTouch[hand].Update(ox, oy, oz, plane.width, hitCtx,
			                                      touchHover, px, py, nearSurf);
			if(nearSurf) {
				gPointingHands |= (1u << hand);
				gInteractingHands |= (1u << hand);
				gHover = touchHover;
				gHasPointer = true;
				gPointerX = px;
				gPointerY = py;

				if(gTouch[hand].touching && !gWasTouching[hand]) {
					const VrHapticProfiles::HapticPulse p =
						VrHapticProfiles::GetHapticPulse(VrHapticProfiles::HAPTIC_UI_HOVER);
					androidgame::TriggerHapticPulse(hand, p.amplitude, p.frequencyHz, p.durationMs);
				}
				gWasTouching[hand] = gTouch[hand].touching;

				// Continuous finger-on-glass drag for Map panning, Sliders, and Scrollbars
				if(gTouch[hand].touching &&
				   (std::fabs(gTouch[hand].dragDx) > 0.01f || std::fabs(gTouch[hand].dragDy) > 0.01f ||
				    gTouch[hand].activeDragTarget.kind == HitTarget::MapZoomSlider ||
				    gTouch[hand].activeDragTarget.kind == HitTarget::MusicVolSlider ||
				    gTouch[hand].activeDragTarget.kind == HitTarget::CamZoomSlider ||
				    gTouch[hand].activeDragTarget.kind == HitTarget::ScrollTrack)) {
					ApplyDragAction(gTouch[hand].activeDragTarget.kind, px, py,
					                gTouch[hand].dragDx, gTouch[hand].dragDy);
				}

				if(gHeldHand >= 0) {
					if(gripEdge && (touchHover.kind == HitTarget::BezelMove ||
					                touchHover.kind == HitTarget::BezelResize)) {
						gHeldHand = hand;
						gHeldGripLatched = true;
						DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
					}
				} else {
					if(gripEdge && (touchHover.kind == HitTarget::BezelMove ||
					                touchHover.kind == HitTarget::BezelResize)) {
						CVector handOrigin, handFwd;
						if(GetHandWorldPose(hand, true, handOrigin, handFwd)) {
							StartMoveGrab(hand, false, 0.0f, handOrigin, plane);
						}
					} else if(triggerEdge && touchHover.kind == HitTarget::BezelResize) {
						StartResizeGrab(hand, false, plane);
					}
				}
			} else {
				gWasTouching[hand] = false;
			}
			if(press.kind != HitTarget::None && !activated) {
				const VrHapticProfiles::HapticPulse p =
					VrHapticProfiles::GetHapticPulse(VrHapticProfiles::HAPTIC_UI_CLICK);
				androidgame::TriggerHapticPulse(hand, p.amplitude, p.frequencyHz, p.durationMs);
				ActivateHit(press, px, py, sourceIndices);
				activated = true;
			}
		} else {
			gTouch[hand].Reset();
			gWasTouching[hand] = false;
		}

		// B. Hold-A (on foot) / Hold-X (in vehicle) laser pointer
		if(!gGrab.active && laserRequested) {
			if(hand != gHeldHand && !OculusVR::IsTrackedWeaponHeld(hand))
				gPointingHands |= (1u << hand);
			CVector origin, dir;
			if(GetHandWorldPose(hand, false, origin, dir)) {
				CVector tipOrigin;
				if(IsPointingHand(hand) && OculusVR::GetTrackedIndexTip(hand, &tipOrigin))
					origin = tipOrigin;
				const CVector delta = origin - plane.origin;
				float px = 0.0f, py = 0.0f, pdaDist = 0.0f;
				const bool pdaHit = Intersect(
					DotProduct(delta, plane.right), DotProduct(delta, plane.up), DotProduct(delta, plane.normal),
					DotProduct(dir, plane.right), DotProduct(dir, plane.up), DotProduct(dir, plane.normal),
					plane.width, px, py, pdaDist, true);

				float radioDist = 0.0f;
				const bool radioHit = inVehicle && QuestRadio::RayHitDistance(hand, radioDist);

				if(PdaWinsRayPriority(pdaHit, pdaDist, radioHit, radioDist)) {
					gPointingHands |= (1u << hand);
					gInteractingHands |= (1u << hand);
					gLaserActive = true;
					const HitTarget prevHover = gHover;
					const HitTarget rayHit = HitTest(px, py, hitCtx);
					gHover = rayHit;
					if(rayHit.kind != HitTarget::None &&
					   (rayHit.kind != prevHover.kind || rayHit.index != prevHover.index)){
						const VrHapticProfiles::HapticPulse hp =
							VrHapticProfiles::GetHapticPulse(VrHapticProfiles::HAPTIC_UI_HOVER);
						androidgame::TriggerHapticPulse(hand, hp.amplitude, hp.frequencyHz, hp.durationMs);
					}
					gHasPointer = true;
					gPointerX = px;
					gPointerY = py;

					if(gHeldHand < 0 && gripEdge && (rayHit.kind == HitTarget::BezelMove ||
					                                  rayHit.kind == HitTarget::BezelResize)) {
						const CVector hitWorldPt = origin + dir * pdaDist;
						StartMoveGrab(hand, true, pdaDist, hitWorldPt, plane);
					} else if(gHeldHand < 0 && triggerEdge && rayHit.kind == HitTarget::BezelResize) {
						StartResizeGrab(hand, true, plane);
					} else if(triggerEdge && !activated) {
						gLaserDragKind = rayHit.kind;
						gLaserDragHand = hand;
						gLaserLastPx = px;
						gLaserLastPy = py;
						ActivateHit(rayHit, px, py, sourceIndices);
						if(rayHit.kind != HitTarget::None){
							const VrHapticProfiles::HapticPulse cp =
								VrHapticProfiles::GetHapticPulse(VrHapticProfiles::HAPTIC_UI_CLICK);
							androidgame::TriggerHapticPulse(hand, cp.amplitude, cp.frequencyHz, cp.durationMs);
						}
						activated = true;
					} else if(trigger && gLaserDragHand == hand && gLaserDragKind != HitTarget::None) {
						ApplyDragAction(gLaserDragKind, px, py, px - gLaserLastPx, py - gLaserLastPy);
						gLaserLastPx = px;
						gLaserLastPy = py;
					}
				}
			}
		}
		if(!trigger && gLaserDragHand == hand) {
			gLaserDragKind = HitTarget::None;
			gLaserDragHand = -1;
		}

		gTriggerDown[hand] = trigger;
		gGripDown[hand] = grip;
	}

	if(!gTouch[0].touching && !gTouch[1].touching && gLaserDragHand < 0) {
		gMapSuppressDragUntilLift = false;
	}
	gInteracting = (gInteractingHands != 0);

	Plane latestPlane;
	const bool latestAvailable = BuildPlane(latestPlane);
	rw::vulkan::setPdaCameraWanted((latestAvailable && gActiveApp == AppCamera) ? 1 : 0);
	if(latestAvailable && gActiveApp == AppCamera) {
		PublishCameraFrame(latestPlane);
	}
}

void Render() {
	LoadSettings();
	const Palette &pal = GetPalette(gTheme);
	const int32 oldScopeRole = rw::vulkan::setPhysicalScopeDrawRole(1);

	const RwRenderState states[7] = {
		rwRENDERSTATETEXTURERASTER,
		rwRENDERSTATEVERTEXALPHAENABLE,
		rwRENDERSTATEZTESTENABLE,
		rwRENDERSTATEZWRITEENABLE,
		rwRENDERSTATECULLMODE,
		rwRENDERSTATETEXTUREFILTER,
		rwRENDERSTATETEXTUREADDRESS
	};
	void *old[7] = {};
	for(int i = 0; i < 7; ++i) RwRenderStateGet(states[i], &old[i]);

	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);
	RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void*)rwFILTERNEAREST);
	RwRenderStateSet(rwRENDERSTATETEXTUREADDRESS, (void*)rwTEXTUREADDRESSCLAMP);

	// 1. Holstered LovePad 2001 on torso/waist
	if(gHeldHand < 0 && gHolsterSlot != HolsterOff && gHolsterVisible) {
		Plane holsterPlane;
		if(BuildHolsterPlane(holsterPlane)) {
			RenderBlenderCasing(holsterPlane, pal, false);
			RenderPoweredOffScreen(holsterPlane, pal);
		}
	}

	// 2. Active LovePad 2001 (Handheld or Floating)
	Plane p;
	if(BuildPlane(p)) {
		SyncTabsWithMenuPage();
	if(gActiveApp == AppMap && gMapTracking) {
		RecenterMapOnPlayer();
	}

		QuestPdaUi::RenderState ui;
		ui.theme = gTheme;
		ui.language = FrontEndMenuManager.m_PrefsLanguage;
		ui.activeApp = gActiveApp;
		ui.activeTopTab = gActiveTopTab;
		ui.activeSubTab = gActiveSubTab;
		ui.clockHours = CClock::ms_nGameClockHours;
		ui.clockMinutes = CClock::ms_nGameClockMinutes;
		ui.pinned = gAnchor.pinned;
		ui.locked = gLockMode;
		ui.laserActive = gLaserActive;
		ui.hasPointer = gHasPointer;
		ui.pointerX = gPointerX;
		ui.pointerY = gPointerY;
		ui.hover = gHover;
		ui.homeFocus = gHomeFocus;
		ui.statusLine = gNotice;

		if(gModal != ModalNone) {
			ui.modalOpen = true;
			ui.modalFocus = gModalFocus;
			if(gModal == ModalNewGame) {
				ui.modalTitle = "NEW GAME";
				ui.modalBody = "START A NEW GAME?";
			} else if(gModal == ModalLoadSlot) {
				ui.modalTitle = "LOAD GAME";
				ui.modalBody = gModalSlot == AUTOSAVE_SLOT ? "LOAD AUTOSAVE?" : ("LOAD SLOT " + std::to_string(gModalSlot + 1) + "?");
			} else if(gModal == ModalSaveSlot) {
				ui.modalTitle = "SAVE GAME";
				const bool isEmpty = (gModalSlot >= 0 && gModalSlot < SLOT_COUNT && Slots[gModalSlot + 1] == SLOT_EMPTY);
				ui.modalBody = (isEmpty ? "SAVE TO SLOT " : "OVERWRITE SLOT ") + std::to_string(gModalSlot + 1) + "?";
			} else if(gModal == ModalDeleteSlot) {
				ui.modalTitle = "DELETE SAVE";
				ui.modalBody = "DELETE SLOT " + std::to_string(gModalSlot + 1) + "?";
			} else if(gModal == ModalDeleteInputProfile) {
				ui.modalTitle = "DELETE INPUT PROFILE";
				ui.modalBody = std::string("DELETE ") + androidgame::VrControlsActiveProfileName() + "?";
			}
		}

		if(gActiveApp == AppGame) {
			ui.appSubTab = gGameTab;
			ui.scrollOffset = gGameScroll;
			ui.hasPrevNextPage = ((int)gGameEntries.size() > AppRowsVisible);
			for(int i = 0; i < (int)gGameEntries.size(); ++i) {
				const auto &ge = gGameEntries[i];
				ui.rows.push_back({ ge.label, ge.value, gLockMode && i == gGameSelection, ge.available, false, -1.0f });
			}
		} else if(gActiveApp == AppMap) {
			ui.mapZoom = MapZoomToNormalized(gMapZoom);
			ui.mapTracking = gMapTracking;
			ui.mapMarkMode = gMapMarkMode;
			ui.mapHasWaypoint = HasMapWaypoint();
			ui.hasPrevNextPage = true;
			char infoBuf[48];
			std::snprintf(infoBuf, sizeof(infoBuf), "ZOOM %.1fX", gMapZoom);
			ui.mapInfo = infoBuf;
		} else if(gActiveApp == AppMusic) {
			ui.appSubTab = gMusicTab;
			ui.musicPlaying = QuestPortableAudio::IsPlaying();
			ui.musicPausedByCar = QuestPortableAudio::IsPausedByCarRadio();
			ui.musicShuffle = QuestPortableAudio::IsShuffle();
			ui.musicVolume = (float)QuestPortableAudio::GetVolume() / 100.0f;
			ui.musicSelectedStation = QuestPortableAudio::ActiveRadioStation();
			ui.musicNowPlaying = QuestPortableAudio::NowPlayingTitle();
			ui.musicTrackProgress = QuestPortableAudio::TrackProgress();
			if(gMusicTab == 0) {
				const int curSt = QuestPortableAudio::ActiveRadioStation();
				const bool radioPlaying = QuestPortableAudio::IsPlaying() &&
					QuestPortableAudio::ActiveSource() == QuestPortableAudioCore::SourceRadio;
				for(int st = 0; st < QuestPortableAudio::StationCount; ++st) {
					std::string val;
					if(radioPlaying && curSt == st) {
						val = ui.musicPausedByCar ? "PAUSED BY CAR RADIO" : "PLAYING";
					}
					const bool sel = (radioPlaying && curSt == st) || (gLockMode && st == gMusicRadioSelection);
					ui.rows.push_back({ QuestPortableAudio::StationName(st), val, sel, true, false, -1.0f });
				}
			} else {
				const auto &tracks = QuestPortableAudio::Tracks();
				ui.musicTracks.reserve(tracks.size());
				for(const auto &t : tracks) ui.musicTracks.push_back(t.title);
				ui.hasPrevNextPage = ((int)tracks.size() > Mp3RowsVisible);
				ui.musicTrackScroll = gMusicMp3Scroll;
				ui.musicTrackSelected = gLockMode ? gMusicMp3Selection : QuestPortableAudio::ActiveMp3TrackIndex();
				const auto &vis = QuestPortableAudio::Visualizer();
				for(int b = 0; b < 16; ++b) {
					for(int r = 0; r < 10; ++r) {
						ui.visualizerDots[b][r] = vis.dots[b][r];
					}
				}
			}
		} else if(gActiveApp == AppCamera) {
			ui.camAspect = gCamAspect;
			ui.camFront = gCamFront;
			ui.camZoomFactor = gCamZoom;
			ui.camZoomNormalized = (gCamZoom - 1.0f) / 3.0f;
			ui.camShutterFlash = gCamFlash;
			ui.camToast = gCamToast;
			ui.hasPrevNextPage = true;
		} else if(gActiveApp == AppLogs) {
			ui.appSubTab = gLogsTab;
			ui.scrollOffset = gLogsScroll;
			ui.logsHeader = gLogsHeader;
			ui.rows = gLogsRows;
			const int visCap = (gLogsTab == 0 && !gLogsHeader.empty()) ? (AppRowsVisible - 1) : AppRowsVisible;
			ui.hasPrevNextPage = ((int)gLogsRows.size() > visCap);
		} else if(gActiveApp == AppSettings) {
			QuestNativeSettings::Page nativePage;
			androidgame::VrCollectPdaSettingsPage(nativePage);
			ui.scrollOffset = gScrollOffset;
			ui.pageHeading = nativePage.heading;
			ui.controllerDiagram = nativePage.controllerDiagram;
			ui.diagramController = nativePage.diagramController;
			ui.diagramLegendMode = nativePage.diagramLegendMode;
			ui.diagramDetected = nativePage.diagramDetected;
			ui.diagramProfile = nativePage.diagramProfile;
			if(!nativePage.rows.empty() && !nativePage.notes.empty()) {
				ui.statusLine = nativePage.notes.front();
			}
			if(!ui.controllerDiagram) {
				std::vector<int> sourceIndices;
				bool stepperFlags[RowsVisible] = {};
				BuildRowViews(nativePage, ui.rows, sourceIndices, stepperFlags);
			}

			int curPg = 0, totPg = 0;
			if(androidgame::VrPdaCanCyclePage(&curPg, &totPg)) {
				ui.hasPrevNextPage = true;
				char pbuf[32];
				std::snprintf(pbuf, sizeof(pbuf), "PAGE %d OF %d", curPg, totPg);
				ui.pageIndicator = pbuf;
			} else if((int)ui.rows.size() > RowsVisible) {
				ui.hasPrevNextPage = true;
			}
		}

		const double now = Now();
		const bool animateVis = (gActiveApp == AppMusic && gMusicTab == 1 && (now - gLastVisUpload) >= 0.033);
		const bool animateCam = (gActiveApp == AppCamera && gCamFlash > 0.0f);
		if(animateVis) gLastVisUpload = now;

		UploadPixelsIfDirty(ui, animateVis || animateCam);

		RenderBlenderCasing(p, pal, gHeldHand < 0);

		// Draw 2D screen viewports and HUD overlay at a shared glass plane depth with
		// depth-write disabled so layered elements render in strict painter's order
		// without Z-fighting at handheld or floating scales.
		RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)FALSE);
		if(gActiveApp == AppMap) {
			RenderMapViewport(p);
		} else if(gActiveApp == AppCamera) {
			RenderCameraViewport(p);
		}

		const bool needsAlphaCutout = (gActiveApp == AppMap || gActiveApp == AppCamera || ui.modalOpen);
		RenderScreenQuad(p, needsAlphaCutout);
		RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)TRUE);

		// Laser pointer rays
		if(gLaserActive) {
			RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
			RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
			RwIm3DVertex rays[4]{};
			int rayCount = 0;
			for(int hand = 0; hand < 2; ++hand) {
				if(gHeldHand == hand || !(gInteractingHands & (1u << hand))) continue;
				CVector from, dir;
				if(!GetHandWorldPose(hand, false, from, dir)) continue;
				CVector tip;
				if(IsPointingHand(hand) && OculusVR::GetTrackedIndexTip(hand, &tip))
					from = tip;
				const CVector delta = from - p.origin;
				float px = 0.0f, py = 0.0f, t = 0.0f;
				CVector end;
				if(Intersect(DotProduct(delta, p.right), DotProduct(delta, p.up), DotProduct(delta, p.normal),
				             DotProduct(dir, p.right), DotProduct(dir, p.up), DotProduct(dir, p.normal),
				             p.width, px, py, t, true)) {
					end = PlanePoint(p, px, py, p.width * 0.008f);
				} else if(gGrab.active && gGrab.viaRay && gGrab.hand == hand) {
					end = from + dir * gGrab.rayDist;
				} else {
					continue;
				}
				RwIm3DVertexSetPos(&rays[rayCount], from.x, from.y, from.z);
				RwIm3DVertexSetRGBA(&rays[rayCount], pal.laserStart.r, pal.laserStart.g, pal.laserStart.b, 255);
				++rayCount;
				RwIm3DVertexSetPos(&rays[rayCount], end.x, end.y, end.z);
				RwIm3DVertexSetRGBA(&rays[rayCount], pal.laserEnd.r, pal.laserEnd.g, pal.laserEnd.b, 255);
				++rayCount;
			}
			if(rayCount > 0 && GameRender::BeginImmediate3D(rays, rayCount, nil,
			                                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA,
			                                                GameRender::IMMEDIATE3D_DRAW_LINES)) {
				for(int i = 0; i < rayCount; i += 2) GameRender::SubmitImmediate3DLine(i, i + 1);
				GameRender::EndImmediate3D();
			}
		}
	}

	for(int i = 0; i < 7; ++i) RwRenderStateSet(states[i], old[i]);
	rw::vulkan::setPhysicalScopeDrawRole(oldScopeRole);
}

void Shutdown() {
	if(gCamSaveThread.joinable()) gCamSaveThread.join();
	gCamSaveResultPending = false;
	rw::vulkan::setPdaCameraWanted(0);
	ReleaseMapTextures();
	if(gTexture != nil) {
		RwTextureDestroy(gTexture);
		gTexture = nil;
		gRaster = nil;
	} else if(gRaster != nil) {
		RwRasterDestroy(gRaster);
		gRaster = nil;
	}
	gLastContentHash = 0;
	gTextureDirty = true;
	gHandheldSavedApp = AppHome;
	gHandheldSavedSettingsPage = PageGraphics;
	gHandheldSavedTopTab = 0;
	gHandheldSavedSubTab = 0;
	gMapHasCenteredOnce = false;
	gMapNeedsCenter = true;
	gMapTracking = false;
	gMapMarkMode = false;
	gMapSuppressDragUntilLift = false;
	gCamFront = false;
}

void MenuRow(int row, char *text, int length) {
	LoadSettings();
	switch(row) {
	case 0:  std::snprintf(text, length, "LOVEPAD THEME  < %s >", GetPalette(gTheme).name); break;
	case 1:  std::snprintf(text, length, "SCREEN ANTI-ALIASING  < %s >", gScreenAntiAliasing ? "ON" : "OFF"); break;
	case 2:  std::snprintf(text, length, "LOVEPAD HOLSTER  < %s >", HolsterSlotName(gHolsterSlot)); break;
	case 3:  std::snprintf(text, length, "HOLSTERED PDA  < %s >", gHolsterVisible ? "VISIBLE" : "HIDDEN"); break;
	case 4:  std::snprintf(text, length, "PDA GRAB DISTANCE  < %s >", GrabDistanceName(gHolsterGrabDist)); break;
	case 5:  std::snprintf(text, length, "FOLLOW MODE  < %s >", gAnchor.pinned ? "PINNED" : "FOLLOW PLAYER"); break;
	case 6:  std::snprintf(text, length, "RESET FLOATING POS & SIZE"); break;
	case 7:  std::snprintf(text, length, "HELD PDA X (SIDE)  < %+d MM >", gCalib.pdaXmm); break;
	case 8:  std::snprintf(text, length, "HELD PDA Y (UP)  < %+d MM >", gCalib.pdaYmm); break;
	case 9:  std::snprintf(text, length, "HELD PDA Z (DEPTH)  < %+d MM >", gCalib.pdaZmm); break;
	case 10: std::snprintf(text, length, "HELD PDA PITCH  < %+d DEG >", gCalib.pdaPitchDeg); break;
	case 11: std::snprintf(text, length, "HELD PDA YAW  < %+d DEG >", gCalib.pdaYawDeg); break;
	case 12: std::snprintf(text, length, "HELD PDA ROLL  < %+d DEG >", gCalib.pdaRollDeg); break;
	case 13: std::snprintf(text, length, "HOLD HAND PITCH  < %+d DEG >", gCalib.holdHandPitchDeg); break;
	case 14: std::snprintf(text, length, "HOLD HAND YAW  < %+d DEG >", gCalib.holdHandYawDeg); break;
	case 15: std::snprintf(text, length, "HOLD HAND ROLL  < %+d DEG >", gCalib.holdHandRollDeg); break;
	case 16: std::snprintf(text, length, "POINT HAND PITCH  < %+d DEG >", gCalib.pointHandPitchDeg); break;
	case 17: std::snprintf(text, length, "POINT HAND YAW  < %+d DEG >", gCalib.pointHandYawDeg); break;
	case 18: std::snprintf(text, length, "POINT HAND ROLL  < %+d DEG >", gCalib.pointHandRollDeg); break;
	case 19: std::snprintf(text, length, "RESET HANDHELD CALIBRATION"); break;
	default: std::snprintf(text, length, "BACK TO HUD"); break;
	}
}

void MenuAction(int row, int direction) {
	LoadSettings();
	const int step = (direction < 0 ? -1 : 1) * 5;
	auto adjMm = [&](int &v) { v = std::clamp(v + step, -150, 150); SaveSettings(); gTextureDirty = true; };
	auto adjDeg = [&](int &v) { v = std::clamp(v + step, -180, 180); SaveSettings(); gTextureDirty = true; };
	switch(row) {
	case 0:
		gTheme = (gTheme + ThemeCount + (direction < 0 ? -1 : 1)) % ThemeCount;
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "THEME: %s", GetPalette(gTheme).name);
		break;
	case 1:
		gScreenAntiAliasing = !gScreenAntiAliasing;
		SaveSettings();
		if(gRaster != nil)
			rw::vulkan::setRasterForceAutoMipmaps(gRaster, gScreenAntiAliasing ? 1 : 0);
		if(gTexture != nil)
			RwTextureSetFilterMode(gTexture, gScreenAntiAliasing ? rwFILTERLINEARMIPLINEAR : rwFILTERNEAREST);
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "SCREEN ANTI-ALIASING: %s", gScreenAntiAliasing ? "ON" : "OFF");
		break;
	case 2:
		gHolsterSlot = (gHolsterSlot + HolsterCount + (direction < 0 ? -1 : 1)) % HolsterCount;
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "HOLSTER: %s", HolsterSlotName(gHolsterSlot));
		break;
	case 3:
		gHolsterVisible = !gHolsterVisible;
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "HOLSTERED PDA: %s", gHolsterVisible ? "VISIBLE" : "HIDDEN");
		break;
	case 4:
		gHolsterGrabDist = (gHolsterGrabDist + GrabCount + (direction < 0 ? -1 : 1)) % GrabCount;
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "PDA GRAB DISTANCE: %s", GrabDistanceName(gHolsterGrabDist));
		break;
	case 5: {
		Plane p;
		if(!gAnchor.pinned && BuildPlane(p)) {
			gHeldHand = -1;
			gHeldGripLatched = false;
			gPinnedPlane = p;
			gHasPinnedPlane = true;
			gAnchor.pinned = true;
			std::snprintf(gNotice, sizeof(gNotice), "LOVEPAD PINNED IN WORLD SPACE (AUTO-CLOSES AT 15M)");
		} else {
			gAnchor.pinned = false;
			gHasPinnedPlane = false;
			std::snprintf(gNotice, sizeof(gNotice), "LOVEPAD FOLLOWING PLAYER");
		}
		gTextureDirty = true;
		break;
	}
	case 6:
		gHeldHand = -1;
		gHeldGripLatched = false;
		gAnchor.Reset();
		RecenterToHead();
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "LOVEPAD POSITION AND SIZE RESET");
		break;
	case 7:  adjMm(gCalib.pdaXmm); break;
	case 8:  adjMm(gCalib.pdaYmm); break;
	case 9:  adjMm(gCalib.pdaZmm); break;
	case 10: adjDeg(gCalib.pdaPitchDeg); break;
	case 11: adjDeg(gCalib.pdaYawDeg); break;
	case 12: adjDeg(gCalib.pdaRollDeg); break;
	case 13: adjDeg(gCalib.holdHandPitchDeg); break;
	case 14: adjDeg(gCalib.holdHandYawDeg); break;
	case 15: adjDeg(gCalib.holdHandRollDeg); break;
	case 16: adjDeg(gCalib.pointHandPitchDeg); break;
	case 17: adjDeg(gCalib.pointHandYawDeg); break;
	case 18: adjDeg(gCalib.pointHandRollDeg); break;
	case 19:
		gCalib.Reset();
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "HANDHELD CALIBRATION RESET TO DEFAULTS");
		break;
	default:
		break;
	}
}

const char *MenuStatus() {
	return gNotice;
}

} // namespace QuestPda
#endif
