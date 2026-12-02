#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestPda.h"
#include "QuestPdaLayout.h"
#include "QuestPdaUi.h"
#include "QuestPdaMesh.h"
#include "QuestRadio.h"
#include "QuestNativeSettings.h"
#include "QuestSettingsMenu.h"
#include "android.h"
#include "platform_android.h"
#include "OculusVR.h"
#include "Camera.h"
#include "Clock.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "Vehicle.h"
#include "Frontend.h"
#include "CutsceneMgr.h"
#include "DMAudio.h"
#include "GameRenderCommand.h"
#include "vulkan/rwvk.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern bool gVrFirstPersonActive;
extern CVehicle *FindPlayerVehicle(void);

namespace QuestPda {
namespace {

using namespace QuestPdaLayout;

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

constexpr float kPi = 3.14159265f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kPinnedMaxDistanceM = 15.0f;
constexpr float kHandheldWidthM = 0.24f;
constexpr float kHolsteredWidthM = 0.14f;
constexpr float kHolsterGrabRadiusM = 0.18f;

bool gLoaded = false;
int gTheme = ThemeClassicGreenLcd;
int gHolsterSlot = HolsterLeftChest;
bool gHolsterVisible = true;
int gHolsterGrabDist = GrabClose;
AnchorConfig gAnchor;
Plane gPinnedPlane;
bool gHasPinnedPlane = false;
bool gNeedsRecenter = true;

// User-tunable handheld PDA & hand rotation offsets (persisted in .\vr_settings.ini [LovePad]).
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

// Handheld mode state (-1 = floating/closed, 0 = held in left hand, 1 = held in right hand)
int gHeldHand = -1;
bool gHeldGripLatched = false;

int gActiveTopTab = 0;
int gActiveSubTab = 0;
int gScrollOffset = 0;
int gLastPage = -1;

bool gInteracting = false;
unsigned gInteractingHands = 0;
unsigned gPointingHands = 0;
bool gLaserBtnDown = false;
double gLaserBtnSince = 0.0;
bool gConsumedOnFootA = false;
bool gTriggerDown[2] = { true, true };
bool gGripDown[2] = { false, false };
Touch gTouch[2];
GrabState gGrab;

HitTarget gHover;
bool gHasPointer = false;
float gPointerX = 0.0f;
float gPointerY = 0.0f;
bool gLaserActive = false;

char gNotice[96] = "LOVEPAD 2001 | TOUCH GLASS OR HOLD A (CAR: X) + TRIGGER";

// Screen pixel buffer & RenderWare texture
uint8_t gPixels[Width * Height * 4];
RwRaster *gRaster = nil;
RwTexture *gTexture = nil;
uint64_t gLastContentHash = 0;
bool gTextureDirty = true;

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
	gHolsterSlot = ClampHolsterSlot((int)GetPrivateProfileIntA("LovePad", "HolsterSlot", HolsterLeftChest, path.c_str()));
	gHolsterVisible = GetPrivateProfileIntA("LovePad", "HolsterVisible", 1, path.c_str()) != 0;
	gHolsterGrabDist = ClampGrabDistance((int)GetPrivateProfileIntA("LovePad", "HolsterGrabDist", GrabClose, path.c_str()));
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
	writeInt("HolsterSlot", gHolsterSlot);
	writeInt("HolsterVisible", gHolsterVisible ? 1 : 0);
	writeInt("HolsterGrabDist", gHolsterGrabDist);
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
	return CanUseWorldVr();
}

// Compute player's body/cabin reference frame.
// In a vehicle, use the full 3D vehicle basis so the PDA stays strictly locked
// to the cabin when driving up/down hills or banking.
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

// Compute the 3D pose of the holstered mini-PDA clipped to the player's chest or waist.
// Uses the exact same body holster frame as holstered weapons so it rotates together
// with them when looking left/right, and orients the PDA in portrait mode.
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
	// Portrait orientation (90-degree roll): long axis vertical along the torso.
	p.right = bodyUp * (-1.0f);
	p.up = outRight;
	p.normal = outNormal;
	p.width = kHolsteredWidthM;
	return true;
}

// Compute the 3D pose of the PDA when physically held from one side in a hand.
// In the converted OpenXR grip basis when holding a controller naturally in front:
//   handRight = right, handUp = toward player (-Y), handFwd = up (+Z).
// Orient the screen directly toward the player (+handUp) with a comfortable 28-deg upward tilt
// so grabbing it normally shows the unmirrored screen immediately with zero wrist twist.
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

	// Offset PDA cleanly past the gripping palm using user-tunable mm offsets.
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

	// Phase 2: Handheld mode takes precedence while held in a hand.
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

bool IsBackRowLabel(const std::string &label) {
	std::string up;
	up.reserve(label.size());
	for(unsigned char ch : label) up.push_back((char)std::toupper(ch));
	if(up == "BACK" || up == "RETURN" || up == "CLOSE") return true;
	if(up.compare(0, 8, "BACK TO ") == 0) return true;
	return false;
}

void SyncTabsWithMenuPage() {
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

void ActivateHit(const HitTarget &hit, const std::vector<int> &sourceIndices) {
	if(hit.kind == HitTarget::None || hit.kind == HitTarget::BezelMove || hit.kind == HitTarget::BezelResize)
		return;

	const int totalRows = (int)sourceIndices.size();
	const int maxScroll = std::max(0, totalRows - RowsVisible);

	switch(hit.kind) {
	case HitTarget::Close:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
		androidgame::VrClosePdaMenu();
		OnMenuClosed();
		break;
	case HitTarget::Back:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_BACK, 0);
		androidgame::VrPdaNavigateBack();
		gScrollOffset = 0;
		break;
	case HitTarget::Pin: {
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		Plane p;
		if(gHeldHand >= 0 && BuildPlane(p)) {
			// Detach from hand and pin right where it was held!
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
		gScrollOffset = std::max(0, gScrollOffset - 3);
		break;
	case HitTarget::ScrollDown:
		DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
		gScrollOffset = std::min(maxScroll, gScrollOffset + 3);
		break;
	case HitTarget::ScrollTrack:
		gScrollOffset = std::clamp((int)std::round(hit.scrollRatio * (float)maxScroll), 0, maxScroll);
		break;
	case HitTarget::RowBody:
	case HitTarget::RowDec:
	case HitTarget::RowInc: {
		const int idx = gScrollOffset + hit.index;
		if(idx >= 0 && idx < totalRows && sourceIndices[idx] >= 0) {
			DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
			const int mode = (hit.kind == HitTarget::RowDec) ? -1 : (hit.kind == HitTarget::RowInc ? 1 : 0);
			androidgame::VrDispatchPdaRowAction(sourceIndices[idx], mode);
		}
		break;
	}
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
	mix((uint64_t)s.activeTopTab);
	mix((uint64_t)s.activeSubTab);
	mix((uint64_t)s.scrollOffset);
	mix((uint64_t)s.clockHours);
	mix((uint64_t)s.clockMinutes);
	mix((uint64_t)s.pinned);
	mix((uint64_t)s.hover.kind);
	mix((uint64_t)(s.hover.index + 16));
	mix((uint64_t)s.hasPointer);
	if(s.hasPointer) {
		mix((uint64_t)((int)s.pointerX / 2));
		mix((uint64_t)((int)s.pointerY / 2));
	}
	mixStr(s.statusLine);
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
	gRaster = RwRasterCreate(Width, Height, 32, rwRASTERTYPETEXTURE | rwRASTERFORMAT8888);
	if(gRaster == nil) return false;
	gTexture = RwTextureCreate(gRaster);
	if(gTexture == nil) {
		RwRasterDestroy(gRaster);
		gRaster = nil;
		return false;
	}
	RwTextureSetFilterMode(gTexture, rwFILTERNEAREST);
	gTextureDirty = true;
	return true;
}

void UploadPixelsIfDirty(const QuestPdaUi::RenderState &state) {
	const uint64_t hash = HashState(state);
	if(!gTextureDirty && hash == gLastContentHash) return;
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

void RenderBlenderCasing(const Plane &p, const Palette &pal, bool showResizeHighlight) {
	static std::vector<RwIm3DVertex> verts;
	static std::vector<RwImVertexIndex> idx;
	verts.resize(QuestPdaMesh::VertexCount);
	idx.resize(QuestPdaMesh::IndexCount);

	const Color metallic = { 172, 178, 184 };
	const bool resizeActive = showResizeHighlight && ((gGrab.active && gGrab.resizing) || gHover.kind == HitTarget::BezelResize);
	const Color roleColors[5] = {
		pal.bezelOuter,
		pal.bezelInner,
		pal.bezelAccent,
		metallic,
		resizeActive ? pal.laserEnd : pal.bezelAccent,
	};

	const float s = p.width;
	for(int i = 0; i < QuestPdaMesh::VertexCount; ++i) {
		const auto &src = QuestPdaMesh::kVertices[i];
		const CVector pos = p.origin + p.right * (src.x * s) + p.up * (src.y * s) + p.normal * (src.z * s);
		const Color base = roleColors[src.role < 5 ? src.role : 0];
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

void RenderScreenQuad(const Plane &p) {
	if(gTexture == nil || gRaster == nil) return;
	const float z = p.width * 0.0045f;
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

	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, gRaster);
	if(GameRender::BeginImmediate3D(verts, 4, nil,
	                                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV,
	                                GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
		GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, idx, 6);
		GameRender::EndImmediate3D();
	}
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
	// Opening via shortcut always starts unpinned floating right in front of the player.
	gHeldHand = -1;
	gHeldGripLatched = false;
	gAnchor.pinned = false;
	gHasPinnedPlane = false;
	gNeedsRecenter = true;
	gGrab = {};
	for(auto &t : gTouch) t.Reset();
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
	gConsumedOnFootA = false;
	for(auto &t : gTouch) t.Reset();
}

void Update(bool blocked) {
	LoadSettings();
	const auto &input = androidgame::GetPadInput();
	const double now = Now();

	// --- 0. Phase 2 Holster Grab & Handheld Release ---
	if(!blocked && CanUseWorldVr()) {
		// Check holster draw when not currently held in hand.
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
						androidgame::VrOpenPdaMenu();
						DMAudio.PlayFrontEndSound(SOUND_FRONTEND_MENU_NEW_PAGE, 0);
						std::snprintf(gNotice, sizeof(gNotice), "HANDHELD LOVEPAD | TAP WITH OTHER HAND OR PIN TO FLOAT");
						gTextureDirty = true;
						break;
					}
				}
			}
		} else if(gHeldHand >= 0) {
			// Check release / stow for the holding hand (respecting GripLock).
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
	} else if(gHeldHand >= 0) {
		gHeldHand = -1;
		gHeldGripLatched = false;
	}

	Plane plane;
	const bool available = !blocked && BuildPlane(plane);
	if(!available) {
		gInteracting = false;
		gInteractingHands = 0;
		gPointingHands = 0;
		gLaserActive = false;
		gHasPointer = false;
		gHover = {};
		gGrab = {};
		for(int h = 0; h < 2; ++h) {
			gTouch[h].Reset();
			gTriggerDown[h] = (h ? input.rightTrigger : input.leftTrigger) >= 0.55f;
			gGripDown[h] = (h ? input.rightGrip : input.leftGrip) >= 0.65f;
		}
		gLaserBtnDown = false;
		gConsumedOnFootA = false;
		return;
	}

	// Auto-close if pinned in world space and player walks/drives out of reach (> 15m).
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

	// Collect current rows so hit-testing knows which rows have < > steppers.
	QuestNativeSettings::Page nativePage;
	androidgame::VrCollectPdaSettingsPage(nativePage);
	std::vector<QuestPdaUi::RowView> rowViews;
	std::vector<int> sourceIndices;
	bool stepperFlags[RowsVisible] = {};
	BuildRowViews(nativePage, rowViews, sourceIndices, stepperFlags);
	const int visibleRows = std::min((int)rowViews.size() - gScrollOffset, RowsVisible);

	// Laser hold button: Hold A on foot (leaving X free for Jump), Hold X in vehicle (shared with Radio Board).
	const bool inVehicle = FindPlayerVehicle() != nil;
	const bool laserBtnHeld = inVehicle ? input.x : input.a;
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

	// --- 0b. Hand-to-hand transfer for handheld PDA (matches one-handed weapon pass) ---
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

	// --- 1. Handle active 1:1 bezel move / corner resize / two-hand resize (floating mode only) ---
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

	// --- 2. Dual-hand touch, bezel grab initiation, hand-to-hand pass, and Hold-A/X laser ---
	bool activated = false;
	for(int hand = 0; hand < 2; ++hand) {
		const bool trigger = (hand ? input.rightTrigger : input.leftTrigger) >= 0.55f;
		const bool grip = (hand ? input.rightGrip : input.leftGrip) >= 0.65f;
		const bool gripEdge = grip && !gGripDown[hand];
		const bool triggerEdge = trigger && !gTriggerDown[hand];

		// The hand currently holding the PDA cannot poke its own screen.
		if(gHeldHand == hand ||
		   OculusVR::IsImmersiveSteeringHandleGrabbed(hand) ||
		   OculusVR::IsTrackedWeaponHeld(hand)) {
			gTouch[hand].Reset();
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
		if(!gGrab.active && OculusVR::GetTrackedIndexTip(hand, &tip)) {
			const CVector delta = tip - plane.origin;
			const float ox = DotProduct(delta, plane.right);
			const float oy = DotProduct(delta, plane.up);
			const float oz = DotProduct(delta, plane.normal);
			HitTarget touchHover;
			float px = 0.0f, py = 0.0f;
			bool nearSurf = false;
			HitTarget press = gTouch[hand].Update(ox, oy, oz, plane.width, gActiveTopTab,
			                                      visibleRows, stepperFlags, touchHover, px, py, nearSurf);
			if(nearSurf) {
				gPointingHands |= (1u << hand);
				gInteractingHands |= (1u << hand);
				gHover = touchHover;
				gHasPointer = true;
				gPointerX = px;
				gPointerY = py;

				if(gHeldHand >= 0) {
					// Hand-to-hand pass: gripping the handheld PDA with the other free hand transfers it!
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
			}
			if(press.kind != HitTarget::None && !activated) {
				ActivateHit(press, sourceIndices);
				activated = true;
			}
		} else {
			gTouch[hand].Reset();
		}

		// B. Hold-A (on foot) / Hold-X (in vehicle, shared with Radio Board) laser pointer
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
					const HitTarget rayHit = HitTest(px, py, gActiveTopTab, visibleRows, stepperFlags);
					gHover = rayHit;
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
						ActivateHit(rayHit, sourceIndices);
						activated = true;
					}
				}
			}
		}

		gTriggerDown[hand] = trigger;
		gGripDown[hand] = grip;
	}

	gInteracting = (gInteractingHands != 0);
}

void Render() {
	LoadSettings();
	const Palette &pal = GetPalette(gTheme);

	const RwRenderState states[5] = {
		rwRENDERSTATETEXTURERASTER,
		rwRENDERSTATEVERTEXALPHAENABLE,
		rwRENDERSTATEZTESTENABLE,
		rwRENDERSTATEZWRITEENABLE,
		rwRENDERSTATECULLMODE
	};
	void *old[5] = {};
	for(int i = 0; i < 5; ++i) RwRenderStateGet(states[i], &old[i]);

	RwRenderStateSet(rwRENDERSTATETEXTURERASTER, nil);
	RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void*)FALSE);
	RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void*)TRUE);
	RwRenderStateSet(rwRENDERSTATECULLMODE, (void*)rwCULLMODECULLNONE);

	// 1. Render the physical holstered LovePad 2001 on the player's chest/waist when not held in hand.
	if(gHeldHand < 0 && gHolsterSlot != HolsterOff && gHolsterVisible) {
		Plane holsterPlane;
		if(BuildHolsterPlane(holsterPlane)) {
			RenderBlenderCasing(holsterPlane, pal, false);
			RenderPoweredOffScreen(holsterPlane, pal);
		}
	}

	// 2. Render the active LovePad 2001 (either Handheld or Floating).
	Plane p;
	if(BuildPlane(p)) {
		SyncTabsWithMenuPage();

		QuestNativeSettings::Page nativePage;
		androidgame::VrCollectPdaSettingsPage(nativePage);

		QuestPdaUi::RenderState ui;
		ui.theme = gTheme;
		ui.language = FrontEndMenuManager.m_PrefsLanguage;
		ui.activeTopTab = gActiveTopTab;
		ui.activeSubTab = gActiveSubTab;
		ui.scrollOffset = gScrollOffset;
		ui.clockHours = CClock::ms_nGameClockHours;
		ui.clockMinutes = CClock::ms_nGameClockMinutes;
		ui.pinned = gAnchor.pinned;
		ui.laserActive = gLaserActive;
		ui.hasPointer = gHasPointer;
		ui.pointerX = gPointerX;
		ui.pointerY = gPointerY;
		ui.hover = gHover;
		ui.pageHeading = nativePage.heading;
		if(!nativePage.rows.empty() && !nativePage.notes.empty()) {
			ui.statusLine = nativePage.notes.front();
		} else {
			ui.statusLine = gNotice;
		}
		std::vector<int> sourceIndices;
		bool stepperFlags[RowsVisible] = {};
		BuildRowViews(nativePage, ui.rows, sourceIndices, stepperFlags);

		UploadPixelsIfDirty(ui);

		RenderBlenderCasing(p, pal, gHeldHand < 0);
		RenderScreenQuad(p);

		// Laser pointer rays when Hold-A/X aiming or ray-dragging
		if(gLaserActive) {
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

	for(int i = 0; i < 5; ++i) RwRenderStateSet(states[i], old[i]);
}

void Shutdown() {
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
}

void MenuRow(int row, char *text, int length) {
	LoadSettings();
	switch(row) {
	case 0:  std::snprintf(text, length, "LOVEPAD THEME  < %s >", GetPalette(gTheme).name); break;
	case 1:  std::snprintf(text, length, "LOVEPAD HOLSTER  < %s >", HolsterSlotName(gHolsterSlot)); break;
	case 2:  std::snprintf(text, length, "HOLSTERED PDA  < %s >", gHolsterVisible ? "VISIBLE" : "HIDDEN"); break;
	case 3:  std::snprintf(text, length, "PDA GRAB DISTANCE  < %s >", GrabDistanceName(gHolsterGrabDist)); break;
	case 4:  std::snprintf(text, length, "FOLLOW MODE  < %s >", gAnchor.pinned ? "PINNED" : "FOLLOW PLAYER"); break;
	case 5:  std::snprintf(text, length, "RESET FLOATING POS & SIZE"); break;
	case 6:  std::snprintf(text, length, "HELD PDA X (SIDE)  < %+d MM >", gCalib.pdaXmm); break;
	case 7:  std::snprintf(text, length, "HELD PDA Y (UP)  < %+d MM >", gCalib.pdaYmm); break;
	case 8:  std::snprintf(text, length, "HELD PDA Z (DEPTH)  < %+d MM >", gCalib.pdaZmm); break;
	case 9:  std::snprintf(text, length, "HELD PDA PITCH  < %+d DEG >", gCalib.pdaPitchDeg); break;
	case 10: std::snprintf(text, length, "HELD PDA YAW  < %+d DEG >", gCalib.pdaYawDeg); break;
	case 11: std::snprintf(text, length, "HELD PDA ROLL  < %+d DEG >", gCalib.pdaRollDeg); break;
	case 12: std::snprintf(text, length, "HOLD HAND PITCH  < %+d DEG >", gCalib.holdHandPitchDeg); break;
	case 13: std::snprintf(text, length, "HOLD HAND YAW  < %+d DEG >", gCalib.holdHandYawDeg); break;
	case 14: std::snprintf(text, length, "HOLD HAND ROLL  < %+d DEG >", gCalib.holdHandRollDeg); break;
	case 15: std::snprintf(text, length, "POINT HAND PITCH  < %+d DEG >", gCalib.pointHandPitchDeg); break;
	case 16: std::snprintf(text, length, "POINT HAND YAW  < %+d DEG >", gCalib.pointHandYawDeg); break;
	case 17: std::snprintf(text, length, "POINT HAND ROLL  < %+d DEG >", gCalib.pointHandRollDeg); break;
	case 18: std::snprintf(text, length, "RESET HANDHELD CALIBRATION"); break;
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
		gHolsterSlot = (gHolsterSlot + HolsterCount + (direction < 0 ? -1 : 1)) % HolsterCount;
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "HOLSTER: %s", HolsterSlotName(gHolsterSlot));
		break;
	case 2:
		gHolsterVisible = !gHolsterVisible;
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "HOLSTERED PDA: %s", gHolsterVisible ? "VISIBLE" : "HIDDEN");
		break;
	case 3:
		gHolsterGrabDist = (gHolsterGrabDist + GrabCount + (direction < 0 ? -1 : 1)) % GrabCount;
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "PDA GRAB DISTANCE: %s", GrabDistanceName(gHolsterGrabDist));
		break;
	case 4: {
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
	case 5:
		gHeldHand = -1;
		gHeldGripLatched = false;
		gAnchor.Reset();
		RecenterToHead();
		SaveSettings();
		gTextureDirty = true;
		std::snprintf(gNotice, sizeof(gNotice), "LOVEPAD POSITION AND SIZE RESET");
		break;
	case 6:  adjMm(gCalib.pdaXmm); break;
	case 7:  adjMm(gCalib.pdaYmm); break;
	case 8:  adjMm(gCalib.pdaZmm); break;
	case 9:  adjDeg(gCalib.pdaPitchDeg); break;
	case 10: adjDeg(gCalib.pdaYawDeg); break;
	case 11: adjDeg(gCalib.pdaRollDeg); break;
	case 12: adjDeg(gCalib.holdHandPitchDeg); break;
	case 13: adjDeg(gCalib.holdHandYawDeg); break;
	case 14: adjDeg(gCalib.holdHandRollDeg); break;
	case 15: adjDeg(gCalib.pointHandPitchDeg); break;
	case 16: adjDeg(gCalib.pointHandYawDeg); break;
	case 17: adjDeg(gCalib.pointHandRollDeg); break;
	case 18:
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
