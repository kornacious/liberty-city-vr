#include "common.h"

#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "OculusVR.h"
#include "QuestWeaponCalibration.h"
#include "QuestRadio.h"
#include "QuestPda.h"
#include "QuestSurrender.h"
#include "CopPed.h"
#include "Pools.h"
#include "Wanted.h"
#include "VrBodyIK.h"
#include "VrHapticProfiles.h"
#include "VrAimSmoothing.h"
#include "VrWeaponReload.h"
#include "NetGameSession.h"
#include "VrWorldInteraction.h"
#include "VrWorldInteractionRuntime.h"
#include "VrOnboarding.h"
#include "VrRagdoll.h"
#include "Hud.h"
#include "Text.h"

#include "android.h"
#include "Camera.h"
#include "CutsceneMgr.h"
#include "Frontend.h"
#include "Pad.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "platform_android.h"
#include "ProjectileInfo.h"
#include "Timer.h"
#include "Vehicle.h"
#include "VRHandModel.h"
#include "WeaponInfo.h"
#include "WeaponType.h"
#include "QuestWeaponGrip.h"
#include "QuestDualWield.h"
#include "QuestScopeZoom.h"
#include "QuestWeaponFactoryDefaults.h"
#include "QuestTriPackWeaponFits.h"
#include "VrWeaponCalibrationMenu.h"
#include "World.h"
#include "Particle.h"
#include "ModelSets.h"
#include "Sprite.h"
#include "vulkan/rwvk.h"

#include "RuntimeLog.h"
#include <math.h>
#include <string.h>

extern bool gVrFirstPersonActive;
extern const char *GetVrWeaponName(int weaponType);

template<typename T, typename U, typename V>
static inline T clamp(T val, U low, V high) {
	return val < (T)low ? (T)low : (val > (T)high ? (T)high : val);
}

namespace OculusVR {
namespace {


enum {
	HOLSTER_WAIST_LEFT = 0,
	HOLSTER_WAIST_RIGHT,
	HOLSTER_CHEST_LEFT,
	HOLSTER_CHEST_RIGHT,
	HOLSTER_CHEST_CENTRE,
	HOLSTER_BACK_LEFT,
	HOLSTER_BACK_RIGHT,
	HOLSTER_POINT_COUNT
};

struct DroppedWeapon
{
	int slot;
	int copy = 1;
	CMatrix matrix;
	CVector velocity;
	CVector angularAxis;
	float angularSpeed;
	uint32 startTime;
	uint32 lastStepTime;
	bool resting;
	bool throwStunConsumed;

	DroppedWeapon() : slot(-1), velocity(0.0f, 0.0f, 0.0f),
		angularAxis(0.0f, 0.0f, 1.0f), angularSpeed(0.0f),
		startTime(0), lastStepTime(0), resting(false),
		throwStunConsumed(false)
	{}
};

struct MeleeStrike
{
	bool pending;
	int slot, weaponType;
	CVector tipStart, tipEnd;
	CVector rootStart, rootEnd;
	float speed, impactScale;
	uint32 frame;

	MeleeStrike() : pending(false), slot(-1), weaponType(-1),
		speed(0.0f), impactScale(0.0f), frame(0)
	{}
};

struct MeleeMotion
{
	bool valid, armed;
	int slot, weaponType;
	CVector previousTip, previousRoot;
	CVector previousTrackingTip, previousTrackingRoot;
	uint32 previousFrame, lastStrikeTime, calmSince;
	bool strikeInProgress;
	float swingTravel;
	uint32 strikeContinueUntil;

	MeleeMotion() : valid(false), armed(false), slot(-1), weaponType(-1),
		previousFrame(0), lastStrikeTime(0), calmSince(0),
		strikeInProgress(false), swingTravel(0.0f),
		strikeContinueUntil(0)
	{}
};

struct ManualReloadState
{
	bool active;
	bool requested;
	bool movedAwayFromSpot;
	bool startedFromEmpty;
	bool awaitingActionCycle;
	int weaponHand;
	int magazineHand;
	int actionHand;
	int slot;
	int weaponType;
	uint32 grabbedAt;
	VrWeaponReload::ActionCycleTracker actionTracker;

	ManualReloadState() : active(false), requested(false),
		movedAwayFromSpot(false), startedFromEmpty(false),
		awaitingActionCycle(false), weaponHand(-1), magazineHand(-1),
		actionHand(-1), slot(-1), weaponType(-1), grabbedAt(0)
	{}
};

static bool gPoseValid[VR_HAND_COUNT];
static CMatrix gGripMatrix[VR_HAND_COUNT];
static CMatrix gAimMatrix[VR_HAND_COUNT];
static CVector gHandVelocity[VR_HAND_COUNT];
static CVector gPreviousHandPosition[VR_HAND_COUNT];
static uint32 gPreviousPoseTime[VR_HAND_COUNT];
static float gGrip[VR_HAND_COUNT];
static float gTrigger[VR_HAND_COUNT];
static bool gTriggerPressed[VR_HAND_COUNT];
static bool gTriggerJustPressed[VR_HAND_COUNT];
static bool gTriggerJustReleased[VR_HAND_COUNT];
static bool gGripLatched[VR_HAND_COUNT];

static uint32 gWeaponHolsterMask;
static int gHolsterPointSlot[HOLSTER_POINT_COUNT] = {
	WEAPONSLOT_SUBMACHINEGUN, WEAPONSLOT_HANDGUN, WEAPONSLOT_SHOTGUN,
	WEAPONSLOT_MELEE, WEAPONSLOT_PROJECTILE, WEAPONSLOT_HEAVY,
	WEAPONSLOT_RIFLE
};
static int gHeldSlot[VR_HAND_COUNT] = { -1, -1 };
static int gHeldCopy[VR_HAND_COUNT] = { 0, 1 };
static int gHolsterSelection[VR_HAND_COUNT] = { -1, -1 };
static int gSupportHand[VR_HAND_COUNT] = { -1, -1 };
// Set while the weapon calibration page is open. The free hand takes the
// foregrip on its own there and keeps it, so the sockets being edited can
// be judged against a hand that is actually on them.
static bool gWeaponCalibrationPreview;
static CMatrix gWeaponRenderMatrix[VR_HAND_COUNT];
static int gWeaponRenderSlot[VR_HAND_COUNT] = { -1, -1 };
static CMatrix gWeaponContactMatrix[VR_HAND_COUNT];
static int gWeaponContactSlot[VR_HAND_COUNT] = { -1, -1 };
static int gWeaponContactType[VR_HAND_COUNT] = { -1, -1 };
static uint32 gWeaponContactFrame[VR_HAND_COUNT];
static DroppedWeapon gDropped[VR_HAND_COUNT];

static bool gSettingsLoaded;
static bool gHandsEnabled = true;
static bool gHolsterHighlights = true;
static bool gHolsteredWeaponsVisible = true;
// Metres from front holster anchors. Back/shoulder points keep the full reach.
static const float kHolsterGrabRadii[] = { 0.27f, 0.20f, 0.14f };
static int gHolsterGrabDistance = 0;
static bool gWeaponLaser;
static bool gManualReload;
static bool gPistolHoldToRepeat;
static bool gDualWieldPistol = true, gDualWieldSmg = true;
enum eScopeAimMode {
	SCOPE_AIM_OFF = 0,
	SCOPE_AIM_2D_OVERLAY = 1,
	SCOPE_AIM_3D_PHYSICAL = 2,
	SCOPE_AIM_MODE_COUNT = 3
};
static int gScopeAimMode = SCOPE_AIM_2D_OVERLAY;
static bool gGripLock;
static bool gRunWithoutLimits;
static CVector gBodyForward(0.0f, 1.0f, 0.0f);
static bool gBodyForwardValid;

// Baked LEFT-hand weapon position from the LAST completed calibration
// explicitly selected by the player. This is position-only and is not
// interactive at runtime.
// exactLeftCorrection=(0.0008,0.0344,0.0328)m
static const CVector kBakedLeftWeaponDeltaLocal(
	0.0008f, 0.0344f, 0.0328f);

static bool gActiveFire;
static int gActiveFireHand = -1;
static int gActiveFireWeaponType = -1;
static CVector gActiveFireSource;
static CVector gActiveFireDirection;
static bool gThrowablePreview[VR_HAND_COUNT];
static CVector gActiveThrowableSource;
static CVector gActiveThrowableVelocity;
static bool gActiveThrowable;

static MeleeStrike gMeleeStrike[VR_HAND_COUNT];
static MeleeMotion gMeleeMotion[VR_HAND_COUNT];

static int gScopeHand = -1;
static float gPhysicalScopeZoom = QuestScopeZoom::Default;
static int gScopeWeaponType = -1;
static int gScopeCandidateHand = -1;
static int gScopeCandidateType = -1;
static uint32 gScopeCandidateSince;
static uint32 gScopeReleaseSince;

static ManualReloadState gManualReloadState[VR_HAND_COUNT];
static bool gManualReloadGripDown[VR_HAND_COUNT];
static int gTrackedDetonatorHand = -1;
static bool gTrackedDetonatorWasActive[VR_HAND_COUNT];
static bool gTrackedDetonatorWaitForRelease[VR_HAND_COUNT];
static bool gTrackedDetonatorJustPressed[VR_HAND_COUNT];

static const char *kSettingsPath = ".\\vr_settings.ini";
static VrAimSmoothing::OneEuroDirectionFilter gAimFilter[VR_HAND_COUNT];
static VrAimSmoothing::RecoilKickSpring gRecoilSpring[VR_HAND_COUNT];
static uint32 gLastAimFilterMs[VR_HAND_COUNT];
static uint32 gTwoHandFilterFrame[VR_HAND_COUNT];
static int gTwoHandFilterWeapon[VR_HAND_COUNT] = { -1, -1 };
static CVector gTwoHandFilteredDir[VR_HAND_COUNT];
static uint32 gLastRecoilStepMs;

static bool IsTrackedDetonatorHandReserved(int hand);

#define QUEST_WEAPON_LOG(...) \
	__android_log_print(ANDROID_LOG_INFO, "LibertyVR", __VA_ARGS__)

static CVector
VectorFromArray(const float value[3])
{
	return CVector(value[0], value[1], value[2]);
}

static CVector
RotateAroundAxis(const CVector &value, CVector axis, float angle)
{
	if(axis.MagnitudeSqr() < 0.000001f || angle == 0.0f)
		return value;
	axis.Normalise();
	const float cosine = Cos(angle);
	const float sine = Sin(angle);
	return value*cosine + CrossProduct(axis, value)*sine +
		axis*(DotProduct(axis, value)*(1.0f-cosine));
}

static bool
PoseToMatrix(const androidgame::PadInput::Pose &pose, CMatrix *matrix)
{
	if(!matrix || !pose.valid)
		return false;
	float right[3], up[3], forward[3], position[3];
	if(!rw::vulkan::playPoseToFirstPersonWorld(
	   pose.position, pose.orientation, right, up, forward, position))
		return false;
	matrix->SetUnity();
	matrix->GetRight() = VectorFromArray(right);
	matrix->GetUp() = VectorFromArray(up);
	matrix->GetForward() = VectorFromArray(forward);
	matrix->GetPosition() = VectorFromArray(position);
	return true;
}

static bool
IsGameplayAvailable()
{
	CPlayerPed *player = FindPlayerPed();
	return gVrFirstPersonActive && player && !player->DyingOrDead() &&
		player->GetPedState() != PED_ARRESTED &&
		CWorld::Players[CWorld::PlayerInFocus].m_WBState == WBSTATE_PLAYING &&
		!androidgame::VrKnockdownPresentationActive() &&
		!FrontEndMenuManager.m_bMenuActive &&
		!CCutsceneMgr::IsRunning() && !CCutsceneMgr::IsCutsceneProcessing() &&
		!TheCamera.m_WideScreenOn && !CTimer::GetIsPaused() &&
		!(CPad::GetPad(0) != nil && CPad::GetPad(0)->DisablePlayerControls != 0);
}

static void
NormalizeDualWieldHolsters()
{
	static const char *keys[HOLSTER_POINT_COUNT] = {
		"HolsterWaistLeftSlot", "HolsterWaistRightSlot", "HolsterChestLeftSlot",
		"HolsterChestRightSlot", "HolsterChestCentreSlot", "HolsterBackLeftSlot", "HolsterBackRightSlot"
	};
	for(int point = 0; point < HOLSTER_POINT_COUNT; point++){
		const int slot = gHolsterPointSlot[point];
		if(slot != WEAPONSLOT_HANDGUN && slot != WEAPONSLOT_SUBMACHINEGUN) continue;
		const bool dual = slot == WEAPONSLOT_HANDGUN ? gDualWieldPistol : gDualWieldSmg;
		const bool left = point == HOLSTER_WAIST_LEFT || point == HOLSTER_CHEST_LEFT || point == HOLSTER_BACK_LEFT;
		for(int other = 0; other < point; other++){
			const bool otherLeft = other == HOLSTER_WAIST_LEFT || other == HOLSTER_CHEST_LEFT || other == HOLSTER_BACK_LEFT;
			if(gHolsterPointSlot[other] == slot && (!dual || left == otherLeft)){
				gHolsterPointSlot[point] = -1;
				WritePrivateProfileStringA("VR", keys[point], "-1", kSettingsPath);
				break;
			}
		}
	}
}

static void
LoadSettings()
{
	if(gSettingsLoaded)
		return;
	InvalidateQuestWeaponLaserOverrides();
	gHandsEnabled = GetPrivateProfileIntA("VR", "VrHands", 1,
		kSettingsPath) != 0;
	gWeaponLaser = GetPrivateProfileIntA("VR", "WeaponLaser", 0,
		kSettingsPath) != 0;
	gHolsterHighlights = GetPrivateProfileIntA("VR", "HolsterHighlights", 0,
		kSettingsPath) != 0;
	gHolsteredWeaponsVisible = GetPrivateProfileIntA("VR", "HolsteredWeaponsVisible", 1,
		kSettingsPath) != 0;
	gHolsterGrabDistance = clamp((int)(int32)GetPrivateProfileIntA(
		"VR", "HolsterGrabDistance", 0, kSettingsPath), 0,
		(int)ARRAY_SIZE(kHolsterGrabRadii)-1);
	gManualReload = GetPrivateProfileIntA("VR", "ManualReloading", 0,
		kSettingsPath) != 0;
	gPistolHoldToRepeat = GetPrivateProfileIntA("VR", "PistolHoldToRepeat", 0,
		kSettingsPath) != 0;
	gDualWieldPistol = GetPrivateProfileIntA("VR", "DualWieldPistol", 1, kSettingsPath) != 0;
	gDualWieldSmg = GetPrivateProfileIntA("VR", "DualWieldSmg", 1, kSettingsPath) != 0;
	const int storedScope = (int)(int32)GetPrivateProfileIntA("VR", "PhysicalScopeAim", 1,
		kSettingsPath);
	if(storedScope >= 0 && storedScope < SCOPE_AIM_MODE_COUNT)
		gScopeAimMode = storedScope;
	else
		gScopeAimMode = SCOPE_AIM_2D_OVERLAY;
	gGripLock = GetPrivateProfileIntA("VR", "WeaponGripLock", 0,
		kSettingsPath) != 0;
	gRunWithoutLimits = GetPrivateProfileIntA("VR", "RunWithoutLimits", 0,
		kSettingsPath) != 0;
	static const char *keys[HOLSTER_POINT_COUNT] = {
		"HolsterWaistLeftSlot", "HolsterWaistRightSlot",
		"HolsterChestLeftSlot", "HolsterChestRightSlot",
		"HolsterChestCentreSlot", "HolsterBackLeftSlot", "HolsterBackRightSlot"
	};
	for(int point = 0; point < HOLSTER_POINT_COUNT; point++){
		if(!keys[point])
			continue;
		const int stored = (int)(int32)GetPrivateProfileIntA("VR", keys[point],
			gHolsterPointSlot[point], kSettingsPath);
		if(stored >= -1 && stored < TOTAL_WEAPON_SLOTS)
			gHolsterPointSlot[point] = stored;
	}
	NormalizeDualWieldHolsters();
	// Keep the centre dedicated to throwables, including a saved empty point.
	if(gHolsterPointSlot[HOLSTER_CHEST_CENTRE] != -1 &&
	   gHolsterPointSlot[HOLSTER_CHEST_CENTRE] != WEAPONSLOT_GRENADE)
		gHolsterPointSlot[HOLSTER_CHEST_CENTRE] = WEAPONSLOT_PROJECTILE;
	gSettingsLoaded = true;
}

static bool
IsPhysicalGun(int weaponType)
{
	switch(weaponType){
	case WEAPONTYPE_COLT45:
	case WEAPONTYPE_UZI:
	case WEAPONTYPE_SHOTGUN:
	case WEAPONTYPE_AK47:
	case WEAPONTYPE_M16:
	case WEAPONTYPE_SNIPERRIFLE:
	case WEAPONTYPE_ROCKETLAUNCHER:
	case WEAPONTYPE_FLAMETHROWER:
		return true;
	default:
		return false;
	}
}

static bool
IsPhysicalMelee(int weaponType)
{
	return weaponType == WEAPONTYPE_UNARMED ||
		weaponType == WEAPONTYPE_BASEBALLBAT;
}

static bool
IsPhysicalThrowable(int weaponType)
{
	return weaponType == WEAPONTYPE_GRENADE ||
		weaponType == WEAPONTYPE_MOLOTOV;
}

static bool
IsTwoHanded(int weaponType)
{
	switch(weaponType){
	case WEAPONTYPE_BASEBALLBAT:
	case WEAPONTYPE_SHOTGUN:
	case WEAPONTYPE_AK47:
	case WEAPONTYPE_M16:
	case WEAPONTYPE_SNIPERRIFLE:
	case WEAPONTYPE_ROCKETLAUNCHER:
	case WEAPONTYPE_FLAMETHROWER:
		return true;
	default:
		return false;
	}
}

static float
GetOneHandAimSwayDegrees(int weaponType)
{
	switch(weaponType){
	case WEAPONTYPE_SHOTGUN: return 1.50f;
	case WEAPONTYPE_AK47:
	case WEAPONTYPE_M16: return 1.75f;
	case WEAPONTYPE_SNIPERRIFLE: return 2.25f;
	case WEAPONTYPE_ROCKETLAUNCHER: return 3.00f;
	case WEAPONTYPE_FLAMETHROWER: return 2.25f;
	default: return 0.0f;
	}
}

static bool
IsScopeWeapon(int weaponType)
{
	return weaponType == WEAPONTYPE_SNIPERRIFLE;
}

static bool
IsSupportHand(int hand)
{
	for(int primary = 0; primary < VR_HAND_COUNT; primary++)
		if(gSupportHand[primary] == hand)
			return true;
	return false;
}

static void
ClearSupportForHand(int hand)
{
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return;
	gSupportHand[hand] = -1;
	gAimFilter[hand].Reset();
	gLastAimFilterMs[hand] = 0;
	gTwoHandFilterFrame[hand] = 0;
	gTwoHandFilterWeapon[hand] = -1;
	for(int primary = 0; primary < VR_HAND_COUNT; primary++)
		if(gSupportHand[primary] == hand){
			gSupportHand[primary] = -1;
			gAimFilter[primary].Reset();
			gLastAimFilterMs[primary] = 0;
			gTwoHandFilterFrame[primary] = 0;
			gTwoHandFilterWeapon[primary] = -1;
		}
}

static bool
GetBodyFrame(CVector *origin, CVector *right, CVector *up,
	CVector *forward)
{
	CPlayerPed *player = FindPlayerPed();
	if(!player || !origin || !right || !up || !forward)
		return false;
	float vrRight[3], vrUp[3], vrAt[3], vrPosition[3];
	if(rw::vulkan::getFirstPersonViewFrame(
	   vrRight, vrUp, vrAt, vrPosition)){
		*origin = VectorFromArray(vrPosition);
		// Body sockets follow the HMD's yaw continuously and stay anchored to
		// the real room-space head position.  Ignore pitch/roll so looking up
		// cannot spin the belt or move it in front of the player.
		CVector headForward = VectorFromArray(vrAt);
		headForward.z = 0.0f;
		if(headForward.MagnitudeSqr() >= 0.0001f){
			headForward.Normalise();
			gBodyForward = headForward;
			gBodyForwardValid = true;
		}
		*forward = gBodyForwardValid ? gBodyForward :
			CVector(0.0f, 1.0f, 0.0f);
		*up = CVector(0.0f, 0.0f, 1.0f);
		*right = CrossProduct(*forward, *up);
		right->Normalise();
	}else{
		*right = player->GetRight();
		*up = player->GetUp();
		*forward = player->GetForward();
		if(right->MagnitudeSqr() < 0.0001f ||
		   up->MagnitudeSqr() < 0.0001f ||
		   forward->MagnitudeSqr() < 0.0001f)
			return false;
		right->Normalise();
		up->Normalise();
		forward->Normalise();
		*origin = player->GetPosition()+*up*1.55f;
	}
	return true;
}

static int
HolsterCopy(int point)
{
	return point == HOLSTER_WAIST_LEFT || point == HOLSTER_CHEST_LEFT ||
		point == HOLSTER_BACK_LEFT ? 0 : 1;
}

static bool
DualWieldSlot(int slot)
{
	return (slot == WEAPONSLOT_HANDGUN && gDualWieldPistol) ||
		(slot == WEAPONSLOT_SUBMACHINEGUN && gDualWieldSmg);
}

static bool
CopyInUse(int slot, int copy)
{
	for(int hand = 0; hand < VR_HAND_COUNT; hand++)
		if((gHeldSlot[hand] == slot && (!DualWieldSlot(slot) || gHeldCopy[hand] == copy)) ||
		   (gDropped[hand].slot == slot && (!DualWieldSlot(slot) || gDropped[hand].copy == copy)))
			return true;
	return false;
}

static int
FindHolsterPoint(int slot, int copy = -1)
{
	for(int point = 0; point < HOLSTER_POINT_COUNT; point++)
		if(gHolsterPointSlot[point] == slot &&
		   (copy < 0 || !DualWieldSlot(slot) || HolsterCopy(point) == copy))
			return point;
	if(slot == WEAPONSLOT_SNIPER){
		if(!OculusVR::IsVrWeaponSlotOwned(gHolsterPointSlot[HOLSTER_BACK_LEFT]))
			return HOLSTER_BACK_LEFT;
		if(!OculusVR::IsVrWeaponSlotOwned(gHolsterPointSlot[HOLSTER_BACK_RIGHT]))
			return HOLSTER_BACK_RIGHT;
		return HOLSTER_BACK_LEFT;
	}
	return -1;
}

static CVector
WeaponMatrixToLocalVector(const CVector &world, const CMatrix &basis)
{
	return CVector(
		DotProduct(world, basis.GetRight()),
		DotProduct(world, basis.GetForward()),
		DotProduct(world, basis.GetUp()));
}

static CVector
WeaponMatrixFromLocalVector(const CVector &local, const CMatrix &basis)
{
	return basis.GetRight()*local.x +
		basis.GetForward()*local.y +
		basis.GetUp()*local.z;
}

static bool
BuildLegacyTrackedWeaponHandBasis(int hand, CVector *position, CVector *right,
	CVector *up, CVector *forward)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || !position || !right || !up ||
	   !forward || !gPoseValid[hand])
		return false;

	*position = gGripMatrix[hand].GetPosition();
	*forward = gAimMatrix[hand].GetForward();
	if(forward->MagnitudeSqr() < 0.0001f)
		return false;
	forward->Normalise();

	const int modelHand = 1-hand;
	*up = gGripMatrix[hand].GetRight()*(modelHand == 0 ? 1.0f : -1.0f);
	*up -= *forward*DotProduct(*up, *forward);
	if(up->MagnitudeSqr() < 0.0001f)
		return false;
	up->Normalise();

	*right = CrossProduct(*up, *forward);
	if(right->MagnitudeSqr() < 0.0001f)
		return false;
	right->Normalise();

	if(DotProduct(*right, gGripMatrix[hand].GetForward()) < 0.0f)
		*right *= -1.0f;
	return true;
}

static bool
BuildLegacyWeaponModelMatrix(int hand, const WeaponCalibration &calibration,
	CMatrix *matrix)
{
	if(!matrix)
		return false;

	CVector position, right, up, forward;
	if(!BuildLegacyTrackedWeaponHandBasis(
	   hand, &position, &right, &up, &forward))
		return false;

	matrix->SetUnity();
	matrix->GetRight() = right*-1.0f;
	matrix->GetForward() = forward*-1.0f;
	matrix->GetUp() = up;
	matrix->GetPosition() = position+
		right*((float)calibration.offsetX/200.0f)+
		forward*((float)calibration.offsetY/200.0f)+
		up*((float)calibration.offsetZ/200.0f);

	CMatrix base, rotationX, rotationY, rotationZ;
	base.SetRotate(DEGTORAD(90.0f), 0.0f, DEGTORAD(-90.0f));
	rotationX.SetRotateX(DEGTORAD((float)calibration.rotationX/
		WEAPON_VALUE_SCALE));
	rotationY.SetRotateY(DEGTORAD((float)calibration.rotationY/
		WEAPON_VALUE_SCALE));
	rotationZ.SetRotateZ(DEGTORAD((float)calibration.rotationZ/
		WEAPON_VALUE_SCALE));

	*matrix = *matrix*base*rotationX*rotationY*rotationZ;
	return true;
}

static bool
BuildLegacyAimNoTwoHand(int hand, const WeaponCalibration &calibration,
	CVector *source, CVector *direction)
{
	if(!source || !direction || hand < 0 || hand >= VR_HAND_COUNT ||
	   !gPoseValid[hand])
		return false;

	CVector right = gAimMatrix[hand].GetRight();
	CVector up = gAimMatrix[hand].GetUp();
	CVector forward = gAimMatrix[hand].GetForward();
	if(right.MagnitudeSqr() < 0.0001f ||
	   up.MagnitudeSqr() < 0.0001f ||
	   forward.MagnitudeSqr() < 0.0001f)
		return false;

	forward.Normalise();
	up -= forward*DotProduct(up, forward);
	if(up.MagnitudeSqr() < 0.0001f)
		return false;
	up.Normalise();

	// Preserve the exact original non-IK lateral axis behavior.
	right -= forward*DotProduct(right, forward);
	right -= up*DotProduct(right, up);
	if(right.MagnitudeSqr() < 0.0001f)
		return false;
	right.Normalise();

	const float pitch =
		DEGTORAD((float)calibration.aimRotationX/WEAPON_VALUE_SCALE);
	const float yaw =
		DEGTORAD((float)calibration.aimRotationY/WEAPON_VALUE_SCALE);
	const float roll =
		DEGTORAD((float)calibration.aimRotationZ/WEAPON_VALUE_SCALE);

	if(pitch != 0.0f){
		forward = RotateAroundAxis(forward, right, pitch);
		up = RotateAroundAxis(up, right, pitch);
	}
	if(yaw != 0.0f){
		forward = RotateAroundAxis(forward, up, yaw);
		right = RotateAroundAxis(right, up, yaw);
	}
	if(roll != 0.0f){
		right = RotateAroundAxis(right, forward, roll);
		up = RotateAroundAxis(up, forward, roll);
	}

	forward.Normalise();
	*direction = forward;
	*source = gAimMatrix[hand].GetPosition() +
		right*((float)calibration.aimOffsetX/200.0f) +
		up*((float)calibration.aimOffsetY/200.0f) +
		forward*(0.18f+(float)calibration.aimOffsetZ/200.0f);
	return true;
}

static bool BuildWeaponModelMatrixBase(
	int hand, const WeaponCalibration &calibration, CMatrix *matrix);
static void ApplyBakedLeftWeaponPosition(int hand, CMatrix *matrix);

static bool
BuildTrackedWeaponHandBasis(int hand, CVector *position, CVector *right,
	CVector *up, CVector *forward)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || !position || !right || !up ||
	   !forward || !gPoseValid[hand])
		return false;
	if(VrBodyIK::WeaponOwnershipActive() &&
	   VrBodyIK::GetRigidWeaponHandBasis(
		   hand, position, right, up, forward))
		return true;
	*position = gGripMatrix[hand].GetPosition();
	*forward = gAimMatrix[hand].GetForward();
	forward->Normalise();
	const int modelHand = 1-hand;
	*up = gGripMatrix[hand].GetRight()*(modelHand == 0 ? 1.0f : -1.0f);
	*up -= *forward*DotProduct(*up, *forward);
	if(up->MagnitudeSqr() < 0.0001f)
		return false;
	up->Normalise();
	*right = CrossProduct(*up, *forward);
	if(right->MagnitudeSqr() < 0.0001f)
		return false;
	right->Normalise();
	if(DotProduct(*right, gGripMatrix[hand].GetForward()) < 0.0f)
		*right *= -1.0f;
	return true;
}

static bool
BuildWeaponModelMatrixBase(int hand, const WeaponCalibration &calibration,
	CMatrix *matrix)
{
	if(!matrix)
		return false;
	CVector position, right, up, forward;
	if(!BuildTrackedWeaponHandBasis(hand, &position, &right, &up, &forward))
		return false;
	matrix->SetUnity();
	matrix->GetRight() = right*-1.0f;
	matrix->GetForward() = forward*-1.0f;
	matrix->GetUp() = up;
	matrix->GetPosition() = position+
		right*((float)calibration.offsetX/200.0f)+
		forward*((float)calibration.offsetY/200.0f)+
		up*((float)calibration.offsetZ/200.0f);
	CMatrix rotation;
	GetWeaponModelRotation(calibration, &rotation);
	*matrix = *matrix*rotation;
	return true;
}

static bool
BuildWeaponModelMatrix(int hand, const WeaponCalibration &calibration,
	CMatrix *matrix)
{
	if(!BuildWeaponModelMatrixBase(hand, calibration, matrix))
		return false;

	// Position-only baked LEFT-hand correction selected from the player's
	// final completed calibration. No runtime calibration mode remains.
	ApplyBakedLeftWeaponPosition(hand, matrix);
	return true;
}

static CVector
WeaponHandLocalToWorld(const CVector &local, const CVector &right,
	const CVector &up, const CVector &forward)
{
	return right*local.x + forward*local.y + up*local.z;
}

static void
ApplyBakedLeftWeaponPosition(int hand, CMatrix *matrix)
{
	if(!matrix || hand != 0 ||
	   ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_WEAPONS) !=
	   ModelSets::MODEL_SET_MODERN)
		return;

	CVector handPosition, right, up, forward;
	if(!BuildTrackedWeaponHandBasis(
	   hand, &handPosition, &right, &up, &forward))
		return;

	matrix->GetPosition() += WeaponHandLocalToWorld(
		kBakedLeftWeaponDeltaLocal, right, up, forward);
}

static bool
BuildCanonicalSupportFrame(const CVector &forwardCandidate,
	const CVector &upCandidate, CVector *right, CVector *up,
	CVector *forward)
{
	if(!right || !up || !forward ||
	   !isfinite(forwardCandidate.x) || !isfinite(forwardCandidate.y) ||
	   !isfinite(forwardCandidate.z) || !isfinite(upCandidate.x) ||
	   !isfinite(upCandidate.y) || !isfinite(upCandidate.z))
		return false;
	*forward = forwardCandidate;
	if(forward->MagnitudeSqr() < 0.0001f)
		return false;
	forward->Normalise();
	*up = upCandidate-*forward*DotProduct(upCandidate, *forward);
	if(up->MagnitudeSqr() < 0.0001f)
		return false;
	up->Normalise();
	*right = CrossProduct(*forward, *up);
	if(right->MagnitudeSqr() < 0.0001f)
		return false;
	right->Normalise();
	*up = CrossProduct(*right, *forward);
	up->Normalise();
	return true;
}

static bool
IsHolsterWithinGrabDistance(int point, float distance)
{
	const bool behind = point == HOLSTER_BACK_LEFT || point == HOLSTER_BACK_RIGHT;
	return point >= 0 && point < HOLSTER_POINT_COUNT &&
		distance <= kHolsterGrabRadii[behind ? 0 : gHolsterGrabDistance];
}

static bool
BuildHolsterMatrix(int slot, CMatrix *matrix, int copy = -1)
{
	if(!matrix || slot <= WEAPONSLOT_UNARMED ||
	   slot >= TOTAL_WEAPON_SLOTS ||
	   (FindPlayerVehicle() &&
	    (!IsImmersiveDrivingActive() ||
	     !IsImmersiveVehicleSidearm(GetVrWeaponTypeForSlot(slot)))))
		return false;
	const int point = FindHolsterPoint(slot, copy);
	if(point < 0)
		return false;
	static const float lateral[HOLSTER_POINT_COUNT] = {
		-0.27f, 0.27f, -0.21f, 0.21f, 0.0f, -0.24f, 0.24f
	};
	static const float vertical[HOLSTER_POINT_COUNT] = {
		-0.58f, -0.58f, -0.30f, -0.30f, -0.36f, -0.14f, -0.14f
	};
	static const float depth[HOLSTER_POINT_COUNT] = {
		0.07f, 0.07f, 0.12f, 0.12f, 0.14f, -0.23f, -0.23f
	};
	CVector origin, right, up, forward;
	if(!GetBodyFrame(&origin, &right, &up, &forward))
		return false;
	const bool behind =
		point == HOLSTER_BACK_LEFT || point == HOLSTER_BACK_RIGHT;
	matrix->SetUnity();
	matrix->GetRight() = forward*(behind ? 1.0f : -1.0f);
	matrix->GetForward() = up;
	matrix->GetUp() = right*(behind ? 1.0f : -1.0f);
	matrix->GetPosition() = origin + right*lateral[point] +
		up*vertical[point] + forward*depth[point];
	return true;
}

static void
GetSupportModelAxes(int weaponType, const WeaponCalibration &calibration,
	const CMatrix &model, CVector *barrel, CVector *top)
{
	*barrel = model.GetRight();
	*top = calibration.supportPoseVersion >= SUPPORT_GRIP_POSE_VERSION ?
		model.GetUp() : model.GetForward();
	if(calibration.supportPoseVersion >= SUPPORT_GRIP_POSE_VERSION &&
	   weaponType == WEAPONTYPE_ROCKETLAUNCHER){
		// III's launcher tube rises diagonally along native Z, unlike its rifles.
		*barrel = model.GetRight()*-0.300706f+model.GetUp()*0.953717f;
		*top = model.GetRight()*-0.953717f-model.GetUp()*0.300706f;
	}else if(weaponType == WEAPONTYPE_BASEBALLBAT){
		// Baseball bat shaft runs along model +Z (MeleeModelTip z = 0.680).
		// Choose top = -model.GetRight() so lateral = +model.GetForward() (+W_right)
		// and visualForward = -top = +model.GetRight() (+W_fwd, knuckles forward).
		*barrel = model.GetUp();
		*top = model.GetRight() * -1.0f;
	}
}

static bool
BuildSupportVector(int primary, int weaponType, CVector *pivot,
	CVector *expected, CVector *frameRight = nil, CVector *frameUp = nil,
	CVector *frameForward = nil)
{
	if(primary < 0 || primary >= VR_HAND_COUNT || !pivot || !expected ||
	   !gPoseValid[primary] || !IsTwoHanded(weaponType) ||
	   ((frameRight || frameUp || frameForward) &&
	    (!frameRight || !frameUp || !frameForward)))
		return false;
	WeaponCalibration *calibration =
		GetCalibration(primary, weaponType);
	if(!calibration)
		return false;
	CVector rawRight, rawUp, rawForward;
	if(!BuildTrackedWeaponHandBasis(primary, pivot, &rawRight, &rawUp,
	   &rawForward))
		return false;
	CVector socketRight = rawRight;
	CVector socketUp = rawUp;
	CVector socketForward = rawForward;
	CVector visualRight = rawRight;
	CVector visualUp = rawUp;
	CVector visualForward = rawForward;
	CVector socketOrigin = *pivot;
	if(calibration->supportPoseVersion >= SUPPORT_GRIP_MODEL_BOUND_V5){
		CMatrix weaponModel;
		if(!BuildWeaponModelMatrix(primary, *calibration, &weaponModel))
			return false;
		CVector barrel, top;
		GetSupportModelAxes(weaponType, *calibration, weaponModel, &barrel, &top);
		CVector lateral;
		if(!BuildCanonicalSupportFrame(barrel, top,
		   &lateral, &top, &barrel))
			return false;
		socketRight = lateral;
		socketForward = barrel;
		socketUp = top;
		visualRight = barrel;
		visualUp = lateral*-1.0f;
		visualForward = top*-1.0f;
		socketOrigin = weaponModel.GetPosition();
	}
	const CVector socket = socketOrigin+
		socketRight*((float)calibration->supportX/200.0f)+
		socketForward*((float)calibration->supportY/200.0f)+
		socketUp*((float)calibration->supportZ/200.0f);
	*expected = socket-*pivot;
	if(frameRight){
		if(calibration->supportPoseVersion < SUPPORT_GRIP_MODEL_BOUND_V5 &&
		   !BuildCanonicalSupportFrame(visualForward, visualUp,
		   &visualRight, &visualUp, &visualForward))
			return false;
		*frameRight = visualRight;
		*frameUp = visualUp;
		*frameForward = visualForward;
	}
	return expected->MagnitudeSqr() > 0.0001f;
}

static bool
BuildTwoHandRotation(int primary, int weaponType, CVector *pivot,
	CVector *axis, float *angle)
{
	if(!pivot || !axis || !angle || primary < 0 ||
	   primary >= VR_HAND_COUNT)
		return false;
	const int support = gSupportHand[primary];
	if(support < 0 || support >= VR_HAND_COUNT || !gPoseValid[support])
		return false;
	CVector expected;
	if(!BuildSupportVector(primary, weaponType, pivot, &expected))
		return false;
	CVector actual = gGripMatrix[support].GetPosition()-*pivot;
	if(actual.MagnitudeSqr() < 0.0001f)
		return false;
	expected.Normalise();
	actual.Normalise();
	if(androidgame::VrVirtualStockEnabled() && weaponType != WEAPONTYPE_BASEBALLBAT){
		CVector bodyOrigin, bodyRight, bodyUp, bodyForward;
		if(GetBodyFrame(&bodyOrigin, &bodyRight, &bodyUp, &bodyForward)){
			const float sideSign = (primary == 1) ? 1.0f : -1.0f;
			const CVector shoulder = bodyOrigin +
				bodyRight * (0.14f * sideSign) -
				bodyUp * 0.16f -
				bodyForward * 0.04f;
			const CVector suppPos = gGripMatrix[support].GetPosition();
			const VrAimSmoothing::Vec3 stabilized = VrAimSmoothing::ApplyVirtualStock(
				{ actual.x, actual.y, actual.z },
				{ pivot->x, pivot->y, pivot->z },
				{ suppPos.x, suppPos.y, suppPos.z },
				{ shoulder.x, shoulder.y, shoulder.z });
			actual = CVector(stabilized.x, stabilized.y, stabilized.z);
			actual.Normalise();
		}
	}
	if(androidgame::VrAimSmoothingEnabled()){
		const uint32 frame = CTimer::GetFrameCounter();
		if(gTwoHandFilterFrame[primary] == frame &&
		   gTwoHandFilterWeapon[primary] == weaponType){
			actual = gTwoHandFilteredDir[primary];
		}else{
			const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
			const float dt = (gLastAimFilterMs[primary] != 0 && now > gLastAimFilterMs[primary]) ?
				(float)(now - gLastAimFilterMs[primary]) * 0.001f : 0.0138f;
			gLastAimFilterMs[primary] = now;
			const bool scopedSniper =
				(gScopeHand == primary && gScopeWeaponType == WEAPONTYPE_SNIPERRIFLE);
			const float minCutoff = scopedSniper ? 1.15f : 1.9f;
			const float beta = scopedSniper ? 14.0f : 22.0f;
			const VrAimSmoothing::Vec3 smoothed = gAimFilter[primary].Filter(
				{ actual.x, actual.y, actual.z }, dt, minCutoff, beta);
			actual = CVector(smoothed.x, smoothed.y, smoothed.z);
			actual.Normalise();
			gTwoHandFilterFrame[primary] = frame;
			gTwoHandFilterWeapon[primary] = weaponType;
			gTwoHandFilteredDir[primary] = actual;
		}
	}else{
		gAimFilter[primary].Reset();
		gLastAimFilterMs[primary] = 0;
		gTwoHandFilterFrame[primary] = 0;
		gTwoHandFilterWeapon[primary] = -1;
	}
	const float dot = clamp(DotProduct(expected, actual), -1.0f, 1.0f);
	*axis = CrossProduct(expected, actual);
	if(axis->MagnitudeSqr() < 0.000001f){
		*axis = CVector(0.0f, 0.0f, 1.0f);
		*angle = 0.0f;
		return true;
	}
	const float sine = axis->Magnitude();
	*axis *= 1.0f/sine;
	*angle = Min(Atan2(sine, dot), DEGTORAD(90.0f));
	return true;
}

static void
GiveWeaponToHand(int hand, int slot, int copy = -1)
{
	ClearSupportForHand(hand);
	gHeldSlot[hand] = slot;
	gHeldCopy[hand] = copy < 0 ? hand : copy;
	gHolsterSelection[hand] = slot;
	gWeaponRenderSlot[hand] = -1;
	gWeaponContactSlot[hand] = -1;
	gMeleeMotion[hand] = MeleeMotion();
	QUEST_WEAPON_LOG("[weapons] hand=%d grabbed slot=%d type=%d",
		hand, slot, GetVrWeaponTypeForSlot(slot));
}

static bool
BuildDroppedMatrix(int hand, CMatrix *matrix)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT ||
	   gDropped[hand].slot < 0)
		return false;
	const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
	const uint32 maxLifeMs = gDropped[hand].resting ? 8000U : 3500U;
	if(now - gDropped[hand].startTime > maxLifeMs)
		return false;
	*matrix = gDropped[hand].matrix;
	return true;
}

static void
StartDroppedWeapon(int hand, int slot)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || slot < 0)
		return;
	DroppedWeapon dropped;
	dropped.slot = slot;
	dropped.copy = gHeldCopy[hand];
	dropped.startTime = CTimer::GetTimeInMillisecondsNonClipped();
	dropped.lastStepTime = dropped.startTime;
	if(gWeaponRenderSlot[hand] == slot)
		dropped.matrix = gWeaponRenderMatrix[hand];
	else
		dropped.matrix = gGripMatrix[hand];
	dropped.velocity = gHandVelocity[hand];
	const float speed = dropped.velocity.Magnitude();
	if(speed > 7.5f)
		dropped.velocity *= 7.5f/speed;
	dropped.angularAxis =
		CrossProduct(gGripMatrix[hand].GetForward(),
			gAimMatrix[hand].GetForward());
	if(dropped.angularAxis.MagnitudeSqr() < 0.0001f)
		dropped.angularAxis = gGripMatrix[hand].GetRight();
	dropped.angularAxis.Normalise();
	dropped.angularSpeed = 4.5f+Min(speed, 4.0f);
	gDropped[hand] = dropped;
	gWeaponRenderSlot[hand] = -1;
	gWeaponContactSlot[hand] = -1;
}

static void
ExpireDroppedWeapons()
{
	const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
	CPlayerPed *player = FindPlayerPed();
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		DroppedWeapon &d = gDropped[hand];
		if(d.slot < 0)
			continue;
		const uint32 maxLifeMs = d.resting ? 8000U : 3500U;
		if(now - d.startTime > maxLifeMs){
			d = DroppedWeapon();
			continue;
		}
		if(d.resting)
			continue;
		const float dt = clamp((float)(now - d.lastStepTime) * 0.001f, 0.0f, 0.05f);
		d.lastStepTime = now;
		if(dt <= 1e-4f)
			continue;
		const CVector prevPos = d.matrix.GetPosition();
		d.velocity.z -= 9.81f * dt;
		const CVector nextPos = prevPos + d.velocity * dt;
		if(d.angularSpeed > 0.001f){
			const float angle = d.angularSpeed * dt;
			d.matrix.GetRight() = RotateAroundAxis(d.matrix.GetRight(), d.angularAxis, angle);
			d.matrix.GetUp() = RotateAroundAxis(d.matrix.GetUp(), d.angularAxis, angle);
			d.matrix.GetForward() = RotateAroundAxis(d.matrix.GetForward(), d.angularAxis, angle);
		}
		CColPoint hitPoint;
		CEntity *hitEntity = nil;
		CEntity *savedIgnore = CWorld::pIgnoreEntity;
		CWorld::pIgnoreEntity = player;
		const bool hit = CWorld::ProcessLineOfSight(
			prevPos, nextPos, hitPoint, hitEntity,
			true, true, true, true, false, false, false);
		CWorld::pIgnoreEntity = savedIgnore;
		if(hit){
			const float impactSpeed = d.velocity.Magnitude();
			if(!d.throwStunConsumed && hitEntity && hitEntity->IsPed() &&
			   VrWorldInteraction::ShouldThrowStunPed(impactSpeed)){
				CPed *ped = static_cast<CPed *>(hitEntity);
				if(ped != player && !ped->IsPlayer() && ped->CharCreatedBy == RANDOM_CHAR){
					d.throwStunConsumed = true;
					if(!VrRagdoll::ApplyHandShove(ped, hitPoint.point, d.velocity) &&
					   ped->IsPedInControl()){
						ped->SetFall(1800, ANIM_STD_KO_FRONT, false);
					}
				}
			}
			const auto res = VrWorldInteraction::ResolveDroppedWeaponImpact(
				{ hitPoint.point.x, hitPoint.point.y, hitPoint.point.z },
				{ hitPoint.normal.x, hitPoint.normal.y, hitPoint.normal.z },
				{ d.velocity.x, d.velocity.y, d.velocity.z },
				d.angularSpeed);
			d.matrix.GetPosition() = CVector(res.position.x, res.position.y, res.position.z);
			d.velocity = CVector(res.velocity.x, res.velocity.y, res.velocity.z);
			d.angularSpeed = res.angularSpeed;
			d.resting = res.resting;
		}else{
			d.matrix.GetPosition() = nextPos;
		}
	}
}

static bool
ManualReloadAvailable()
{
	LoadSettings();
	if(!gManualReload || !gHandsEnabled || !IsGameplayAvailable())
		return false;
	if(FindPlayerVehicle() != nil && !IsImmersiveDrivingActive())
		return false;
	return true;
}

static bool
IsMagazineHandInUse(int hand)
{
	for(int weaponHand = 0; weaponHand < VR_HAND_COUNT; weaponHand++)
		if(gManualReloadState[weaponHand].active &&
		   (gManualReloadState[weaponHand].magazineHand == hand ||
		    gManualReloadState[weaponHand].actionHand == hand))
			return true;
	return false;
}

static bool
BuildManualReloadSpotMatrix(int slot, CMatrix *matrix, int weaponHand)
{
	if(!matrix)
		return false;
	CVector origin, right, up, forward;
	if(!GetBodyFrame(&origin, &right, &up, &forward))
		return false;
	matrix->SetUnity();
	matrix->GetRight() = right;
	matrix->GetUp() = up;
	matrix->GetForward() = forward;
	if(FindPlayerVehicle() != nil){
		// Seated drive-by pouch positioned on the opposite side of the chest/lap
		// so the free hand can reload Colt45/Uzi comfortably inside a vehicle.
		const float sideSign = weaponHand == 0 ? 1.0f : -1.0f;
		matrix->GetPosition() = origin - up * 0.27f + forward * 0.18f + right * (0.12f * sideSign);
		return true;
	}
	CMatrix holster;
	const int copy = gHeldCopy[weaponHand];
	const bool assigned = BuildHolsterMatrix(slot, &holster, copy);
	matrix->GetPosition() = assigned ? holster.GetPosition() :
		origin-up*0.34f+forward*0.14f;
	return true;
}

static bool
BuildManualReloadHeldMatrix(int hand, CMatrix *matrix)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT ||
	   !gPoseValid[hand])
		return false;
	const CMatrix &pose = gGripMatrix[hand];
	matrix->SetUnity();
	matrix->GetRight() = pose.GetRight();
	matrix->GetUp() = pose.GetForward();
	matrix->GetForward() = pose.GetUp();
	matrix->GetPosition() = pose.GetPosition()+
		pose.GetForward()*0.035f-pose.GetUp()*0.015f;
	return true;
}

static bool
BuildManualReloadSocketPosition(int weaponHand, int weaponType, CVector *position)
{
	if(!position || weaponHand < 0 || weaponHand >= VR_HAND_COUNT ||
	   !gPoseValid[weaponHand])
		return false;
	const CMatrix &pose = gAimMatrix[weaponHand];
	CVector right = pose.GetRight();
	CVector up = pose.GetUp();
	CVector forward = pose.GetForward();
	right.Normalise();
	up.Normalise();
	forward.Normalise();
	float offR = 0.0f, offU = -0.060f, offF = 0.020f;
	VrWeaponReload::GetMagSocketOffset(weaponType, offR, offU, offF);
	*position = pose.GetPosition() + right * offR + up * offU + forward * offF;
	return true;
}

static bool
BuildManualReloadActionHandlePosition(int weaponHand, int weaponType,
                                      CVector *position, CVector *barrelFwdOut = nil)
{
	if(!position || weaponHand < 0 || weaponHand >= VR_HAND_COUNT ||
	   !gPoseValid[weaponHand])
		return false;
	const CMatrix &pose = gAimMatrix[weaponHand];
	CVector right = pose.GetRight();
	CVector up = pose.GetUp();
	CVector forward = pose.GetForward();
	right.Normalise();
	up.Normalise();
	forward.Normalise();
	float offR = 0.0f, offU = 0.0f, offF = 0.12f;
	VrWeaponReload::GetActionHandleOffset(weaponType, offR, offU, offF);
	*position = pose.GetPosition() + right * offR + up * offU + forward * offF;
	if(barrelFwdOut)
		*barrelFwdOut = forward;
	return true;
}

static void
ResetManualReloadState(ManualReloadState &state)
{
	state = ManualReloadState();
}

static void
UpdateManualReloadInput(bool blocked)
{
	const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
	if(!ManualReloadAvailable()){
		for(int weaponHand = 0; weaponHand < VR_HAND_COUNT; weaponHand++)
			ResetManualReloadState(gManualReloadState[weaponHand]);
		for(int hand = 0; hand < VR_HAND_COUNT; hand++)
			gManualReloadGripDown[hand] = gGrip[hand] >= 0.45f;
		return;
	}

	for(int weaponHand = 0; weaponHand < VR_HAND_COUNT; weaponHand++){
		ManualReloadState &reload = gManualReloadState[weaponHand];
		if(reload.active &&
		   (gHeldSlot[weaponHand] != reload.slot ||
		    !gPoseValid[weaponHand]))
			ResetManualReloadState(reload);
	}

	// Stage 2: Chambering action cycle (shotgun pump, AK/M16 charging handle,
	// sniper bolt) after inserting a fresh magazine/shell into an empty weapon.
	for(int weaponHand = 0; weaponHand < VR_HAND_COUNT; weaponHand++){
		ManualReloadState &reload = gManualReloadState[weaponHand];
		if(!reload.active || reload.requested || !reload.awaitingActionCycle)
			continue;
		if(blocked){
			reload.actionHand = -1;
			reload.actionTracker.Reset();
			continue;
		}
		CVector handlePos, barrelFwd;
		if(!BuildManualReloadActionHandlePosition(weaponHand, reload.weaponType,
		                                          &handlePos, &barrelFwd))
			continue;
		const int otherHand = 1 - weaponHand;
		if(reload.actionHand < 0){
			if(gPoseValid[otherHand] && gHeldSlot[otherHand] < 0 &&
			   !IsMagazineHandInUse(otherHand) &&
			   gGrip[otherHand] >= 0.65f && !gManualReloadGripDown[otherHand] &&
			   (gGripMatrix[otherHand].GetPosition() - handlePos).Magnitude() <= 0.175f){
				if(gSupportHand[weaponHand] == otherHand)
					gSupportHand[weaponHand] = -1;
				reload.actionHand = otherHand;
				gGripLatched[otherHand] = true;
				reload.actionTracker.Reset();
				const float proj = DotProduct(
					gGripMatrix[otherHand].GetPosition() - gAimMatrix[weaponHand].GetPosition(),
					barrelFwd);
				reload.actionTracker.Update(true, proj,
					VrWeaponReload::GetActionPullStroke(reload.weaponType));
				androidgame::TriggerHapticEvent(otherHand, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.7f);
			}
		}else{
			const int ah = reload.actionHand;
			if(!gPoseValid[ah] || gGrip[ah] <= 0.30f){
				reload.actionHand = -1;
				reload.actionTracker.Reset();
			}else{
				const float proj = DotProduct(
					gGripMatrix[ah].GetPosition() - gAimMatrix[weaponHand].GetPosition(),
					barrelFwd);
				if(reload.actionTracker.Update(true, proj,
				   VrWeaponReload::GetActionPullStroke(reload.weaponType))){
					reload.requested = true;
					reload.awaitingActionCycle = false;
					reload.actionHand = -1;
					androidgame::TriggerHapticEvent(weaponHand, VrHapticProfiles::HAPTIC_WEAPON_RELOAD, 1.15f);
					androidgame::TriggerHapticEvent(ah, VrHapticProfiles::HAPTIC_WEAPON_RELOAD, 1.0f);
					QUEST_WEAPON_LOG("[weapons] reload action cycled hand=%d slot=%d type=%d",
						weaponHand, reload.slot, reload.weaponType);
				}
			}
		}
	}

	// Stage 1: A held magazine/shell/warhead must first leave its pouch, then
	// enter the weapon's socket. This prevents instant reloads near holsters.
	for(int weaponHand = 0; weaponHand < VR_HAND_COUNT; weaponHand++){
		ManualReloadState &reload = gManualReloadState[weaponHand];
		const int magazineHand = reload.magazineHand;
		if(!reload.active || reload.requested || reload.awaitingActionCycle ||
		   magazineHand < 0 || blocked)
			continue;
		if(gGrip[magazineHand] <= 0.30f){
			reload.magazineHand = -1;
			reload.movedAwayFromSpot = false;
			reload.grabbedAt = 0;
			continue;
		}
		CMatrix heldMatrix, spotMatrix;
		CVector socketPosition;
		if(!BuildManualReloadHeldMatrix(magazineHand, &heldMatrix) ||
		   !BuildManualReloadSpotMatrix(reload.slot, &spotMatrix, weaponHand) ||
		   !BuildManualReloadSocketPosition(weaponHand, reload.weaponType, &socketPosition))
			continue;
		if((heldMatrix.GetPosition()-spotMatrix.GetPosition()).Magnitude() >=
		   0.075f)
			reload.movedAwayFromSpot = true;
		const float snapRadius = VrWeaponReload::GetSocketSnapRadius(reload.weaponType);
		if(reload.movedAwayFromSpot && now-reload.grabbedAt >= 150U &&
		   (heldMatrix.GetPosition()-socketPosition).Magnitude() <= snapRadius){
			androidgame::TriggerHapticEvent(weaponHand, VrHapticProfiles::HAPTIC_WEAPON_RELOAD, 1.0f);
			androidgame::TriggerHapticEvent(magazineHand, VrHapticProfiles::HAPTIC_WEAPON_RELOAD, 0.85f);
			if(reload.startedFromEmpty &&
			   VrWeaponReload::RequiresActionCycle(reload.weaponType)){
				reload.magazineHand = -1;
				reload.awaitingActionCycle = true;
				reload.actionHand = -1;
				reload.actionTracker.Reset();
				QUEST_WEAPON_LOG("[weapons] reload mag inserted (awaiting action cycle) hand=%d slot=%d type=%d",
					weaponHand, reload.slot, reload.weaponType);
			}else{
				reload.requested = true;
				QUEST_WEAPON_LOG("[weapons] reload inserted hand=%d slot=%d type=%d",
					weaponHand, reload.slot, reload.weaponType);
			}
		}
	}

	// A free hand grips the nearest available magazine/shell/warhead pouch.
	if(!blocked){
		for(int hand = 0; hand < VR_HAND_COUNT; hand++){
			if(IsMagazineHandInUse(hand) || IsSupportHand(hand) ||
			   IsTrackedDetonatorHandReserved(hand) ||
			   gHeldSlot[hand] >= 0 || !gPoseValid[hand] ||
			   gGrip[hand] < 0.65f || gManualReloadGripDown[hand])
				continue;
			float closestDistance = 0.22f;
			int closestWeaponHand = -1;
			for(int weaponHand = 0;
			    weaponHand < VR_HAND_COUNT; weaponHand++){
				ManualReloadState &reload =
					gManualReloadState[weaponHand];
				if(!reload.active || reload.requested ||
				   reload.awaitingActionCycle ||
				   reload.magazineHand >= 0 || hand == weaponHand)
					continue;
				CMatrix spotMatrix;
				if(!BuildManualReloadSpotMatrix(reload.slot,
				   &spotMatrix, weaponHand))
					continue;
				const float distance =
					(gGripMatrix[hand].GetPosition()-
					 spotMatrix.GetPosition()).Magnitude();
				if(distance < closestDistance){
					closestDistance = distance;
					closestWeaponHand = weaponHand;
				}
			}
			if(closestWeaponHand >= 0){
				ManualReloadState &reload =
					gManualReloadState[closestWeaponHand];
				if(gSupportHand[closestWeaponHand] >= 0)
					gSupportHand[closestWeaponHand] = -1;
				reload.magazineHand = hand;
				reload.movedAwayFromSpot = false;
				reload.grabbedAt = now;
				gGripLatched[hand] = true;
				androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_WEAPON_RELOAD, 0.75f);
				QUEST_WEAPON_LOG(
					"[weapons] reload magazine grabbed hand=%d slot=%d type=%d",
					hand, reload.slot, reload.weaponType);
			}
		}
	}

	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		if(gGrip[hand] <= 0.30f)
			gManualReloadGripDown[hand] = false;
		else if(gGrip[hand] >= 0.65f)
			gManualReloadGripDown[hand] = true;
	}
}

static bool
IsTrackedDetonatorHandReserved(int hand)
{
	(void)hand;
	return false;
}

static void
UpdateTrackedDetonatorInput(bool blocked)
{
	(void)blocked;
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		gTrackedDetonatorJustPressed[hand] = false;
		gTrackedDetonatorWasActive[hand] = false;
		gTrackedDetonatorWaitForRelease[hand] = false;
	}
}

static bool
IsAuxiliaryHandReserved(int hand)
{
	return IsMagazineHandInUse(hand);
}

static void
UpdatePoses(const androidgame::PadInput &input)
{
	const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		CMatrix gripMatrix, aimMatrix;
		const bool gripValid = PoseToMatrix(input.gripPose[hand], &gripMatrix);
		const bool aimValid = PoseToMatrix(input.aimPose[hand], &aimMatrix);
		gPoseValid[hand] = gripValid;
		if(!gripValid){
			gPreviousPoseTime[hand] = 0;
			gHandVelocity[hand] = CVector(0.0f, 0.0f, 0.0f);
			continue;
		}
		gGripMatrix[hand] = gripMatrix;
		gAimMatrix[hand] = aimValid ? aimMatrix : gripMatrix;
		if(gPreviousPoseTime[hand] != 0 && now > gPreviousPoseTime[hand]){
			const float dt =
				(float)(now-gPreviousPoseTime[hand])*0.001f;
			if(dt > 0.001f && dt < 0.12f)
				gHandVelocity[hand] =
					(gripMatrix.GetPosition()-
					 gPreviousHandPosition[hand])/dt;
			else
				gHandVelocity[hand] = CVector(0.0f, 0.0f, 0.0f);
		}
		gPreviousHandPosition[hand] = gripMatrix.GetPosition();
		gPreviousPoseTime[hand] = now;
	}
	if(gLastRecoilStepMs != 0 && now > gLastRecoilStepMs){
		const float recoilDt = (float)(now - gLastRecoilStepMs) * 0.001f;
		for(int hand = 0; hand < VR_HAND_COUNT; hand++)
			gRecoilSpring[hand].Step(recoilDt);
	}
	gLastRecoilStepMs = now;
	gGrip[0] = input.leftGrip;
	gGrip[1] = input.rightGrip;
	gTrigger[0] = input.leftTrigger;
	gTrigger[1] = input.rightTrigger;
}

static void
UpdateWeaponTriggerEdges(bool blocked, uint32 blockedHands,
	const androidgame::PadInput &input)
{
	const bool inVehicle = FindPlayerVehicle() != nil;
	const bool vehicleWeaponButtonAvailable =
		inVehicle && IsImmersiveDrivingActive();
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		const bool useVehicleWeaponButton =
			vehicleWeaponButtonAvailable && gHeldSlot[hand] >= 0;
		const bool pressed = !blocked &&
			(useVehicleWeaponButton ||
			 (blockedHands & (1u << hand)) == 0) &&
			!QuestPda::IsHeldInHand(hand) &&
			!QuestPda::ConsumesHandheldCameraControls(hand) &&
			gPoseValid[hand] &&
			(useVehicleWeaponButton ? input.b : !inVehicle &&
			 (gTriggerPressed[hand] ? gTrigger[hand] >= 0.45f :
			  gTrigger[hand] >= 0.55f));
		gTriggerJustPressed[hand] =
			pressed && !gTriggerPressed[hand];
		gTriggerJustReleased[hand] =
			!pressed && gTriggerPressed[hand] && gPoseValid[hand];
		gTriggerPressed[hand] = pressed;
	}
}

// The holster update below runs only during gameplay with no menu up, and
// the calibration page is a menu. The one thing that still has to happen
// there is the free hand taking the foregrip: that socket is exactly what
// the page edits, and it cannot be judged against a hand beside it.
static void
UpdateWeaponCalibrationSupportPreview(void)
{
	for(int primary = 0; primary < VR_HAND_COUNT; primary++){
		const int support = 1-primary;
		const int slot = gHeldSlot[primary];
		const int weaponType =
			slot >= 0 ? GetVrWeaponTypeForSlot(slot) : -1;
		if(slot < 0 || gHeldSlot[support] >= 0 ||
		   !IsTwoHanded(weaponType) || !gPoseValid[support]){
			if(gSupportHand[primary] == support)
				gSupportHand[primary] = -1;
			continue;
		}
		gSupportHand[primary] = support;
	}
}

static void
UpdateHolsterInput(uint32 blockedHands)
{
	ExpireDroppedWeapons();

	// Keep/release established support grips first. Releasing the primary while
	// the support hand remains closed naturally hands the weapon over.
	for(int primary = 0; primary < VR_HAND_COUNT; primary++){
		const int support = gSupportHand[primary];
		if(support < 0)
			continue;
		if((blockedHands & (1u << primary)) != 0 ||
		   (blockedHands & (1u << support)) != 0 ||
		   gHeldSlot[primary] < 0 || !gPoseValid[support] ||
		   IsAuxiliaryHandReserved(support)){
			gSupportHand[primary] = -1;
			continue;
		}
		if(!gWeaponCalibrationPreview){
			if(androidgame::VrForegripToggleEnabled()){
				// Toggle-grip mode: release on a fresh grip press or if the
				// support hand pulls well away from the foregrip.
				CVector pivot, expected;
				const int wt = GetVrWeaponTypeForSlot(gHeldSlot[primary]);
				const bool pulledAway =
					BuildSupportVector(primary, wt, &pivot, &expected) &&
					(gGripMatrix[support].GetPosition() - (pivot + expected)).Magnitude() > 0.36f;
				if(pulledAway || (gGrip[support] >= 0.65f && !gGripLatched[support])){
					gSupportHand[primary] = -1;
					if(gGrip[support] >= 0.65f)
						gGripLatched[support] = true;
					continue;
				}
			}else if(gGrip[support] <= 0.30f){
				gSupportHand[primary] = -1;
				continue;
			}
		}
		if(gGrip[primary] <= 0.30f && !gGripLock){
			const int slot = gHeldSlot[primary];
			gHeldSlot[primary] = -1;
			gSupportHand[primary] = -1;
			GiveWeaponToHand(support, slot, gHeldCopy[primary]);
		}
	}

	// A fresh grip near the saved foregrip becomes the support hand.
	for(int primary = 0; primary < VR_HAND_COUNT; primary++){
		const int support = 1-primary;
		const int slot = gHeldSlot[primary];
		const int weaponType =
			slot >= 0 ? GetVrWeaponTypeForSlot(slot) : -1;
		if((blockedHands & (1u << support)) != 0 ||
		   slot < 0 || gSupportHand[primary] >= 0 ||
		   gHeldSlot[support] >= 0 || IsSupportHand(support) ||
		   IsAuxiliaryHandReserved(support) ||
		   !IsTwoHanded(weaponType) || !gPoseValid[support])
			continue;
		if(gGrip[support] < 0.65f || gGripLatched[support])
			continue;
		CVector pivot, expected;
		if(BuildSupportVector(primary, weaponType, &pivot, &expected) &&
		   (gGripMatrix[support].GetPosition()-
		    (pivot+expected)).Magnitude() <= 0.18f){
			gSupportHand[primary] = support;
			gGripLatched[support] = true;
			androidgame::TriggerHapticEvent(support, VrHapticProfiles::HAPTIC_HOLSTER_SNAP, 0.75f);
		}
	}

	// Explicit hand-to-hand transfer at the gun body.
	for(int receiver = 0; receiver < VR_HAND_COUNT; receiver++){
		const int source = 1-receiver;
		if((blockedHands & (1u << receiver)) != 0 ||
		   gHeldSlot[receiver] >= 0 || gHeldSlot[source] < 0 ||
		   IsSupportHand(receiver) || !gPoseValid[receiver] ||
		   IsAuxiliaryHandReserved(receiver) ||
		   gGrip[receiver] < 0.65f || gGripLatched[receiver])
			continue;
		const CVector gunPosition =
			gWeaponRenderSlot[source] == gHeldSlot[source] ?
			gWeaponRenderMatrix[source].GetPosition() :
			gGripMatrix[source].GetPosition();
		if((gGripMatrix[receiver].GetPosition()-gunPosition).Magnitude() >
		   0.20f)
			continue;
		const int slot = gHeldSlot[source];
		ClearSupportForHand(source);
		gHeldSlot[source] = -1;
		GiveWeaponToHand(receiver, slot, gHeldCopy[source]);
		gGripLatched[receiver] = true;
	}

	// A dropped gun can be caught by either free closed hand.
	for(int receiver = 0; receiver < VR_HAND_COUNT; receiver++){
		if((blockedHands & (1u << receiver)) != 0 ||
		   gHeldSlot[receiver] >= 0 || IsSupportHand(receiver) ||
		   IsAuxiliaryHandReserved(receiver) ||
		   !gPoseValid[receiver] || gGrip[receiver] < 0.55f)
			continue;
		for(int source = 0; source < VR_HAND_COUNT; source++){
			CMatrix dropped;
			if(!BuildDroppedMatrix(source, &dropped) ||
			   (gGripMatrix[receiver].GetPosition()-
			    dropped.GetPosition()).Magnitude() > 0.22f)
				continue;
			const int slot = gDropped[source].slot;
			const int copy = gDropped[source].copy;
			gDropped[source] = DroppedWeapon();
			GiveWeaponToHand(receiver, slot, copy);
			gWeaponRenderMatrix[receiver] = dropped;
			gWeaponRenderSlot[receiver] = slot;
			gGripLatched[receiver] = true;
			break;
		}
	}

	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		if((blockedHands & (1u << hand)) != 0){
			gGripLatched[hand] = gGrip[hand] >= 0.45f;
			continue;
		}
		if(IsAuxiliaryHandReserved(hand)){
			if(gGrip[hand] <= 0.30f)
				gGripLatched[hand] = false;
			continue;
		}
		if(IsSupportHand(hand)){
			if(gGrip[hand] <= 0.30f)
				gGripLatched[hand] = false;
			continue;
		}
		// Neutral input after focus/tracking loss is not a physical release.
		if(gPoseValid[hand] && gHeldSlot[hand] >= 0 && gGrip[hand] <= 0.30f){
			const int slot = gHeldSlot[hand];
			CMatrix holster;
			const bool returnToHolster = gPoseValid[hand] &&
				BuildHolsterMatrix(slot, &holster, gHeldCopy[hand]) &&
				(gGripMatrix[hand].GetPosition()-holster.GetPosition()).Magnitude()
					<= 0.24f;
			if(gGripLock && !returnToHolster)
				continue;
			ClearSupportForHand(hand);
			gHeldSlot[hand] = -1;
			gHolsterSelection[hand] = -1;
			if(returnToHolster){
				androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_HOLSTER_SNAP, 0.85f);
			}else
				StartDroppedWeapon(hand, slot);
		}
		if(gHeldSlot[hand] < 0 && gPoseValid[hand] &&
		   gGrip[hand] >= 0.65f && !gGripLatched[hand]){
			float closestDistance = 1000.0f;
			int closestSlot = -1;
			int closestCopy = hand;
			for(int slot = WEAPONSLOT_MELEE; slot < TOTAL_WEAPON_SLOTS; slot++){
				if((gWeaponHolsterMask & (1u << slot)) == 0) continue;
				for(int index = 0; index < (DualWieldSlot(slot) ? 2 : 1); index++){
					const int copy = DualWieldSlot(slot) ? index : 1;
					if(CopyInUse(slot, copy)) continue;
					CMatrix holster;
					if(!BuildHolsterMatrix(slot, &holster, copy)) continue;
					const float distance = (gGripMatrix[hand].GetPosition()-holster.GetPosition()).Magnitude();
					if(!IsHolsterWithinGrabDistance(FindHolsterPoint(slot, copy), distance)) continue;
					if(distance < closestDistance){
						closestDistance = distance;
						closestSlot = slot;
						closestCopy = copy;
					}
				}
			}
			if(closestSlot >= 0){
				GiveWeaponToHand(hand, closestSlot, closestCopy);
				gGripLatched[hand] = true;
				androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_HOLSTER_SNAP, 1.0f);
			}
		}
		if(gGrip[hand] <= 0.30f)
			gGripLatched[hand] = false;
		else if(gGrip[hand] >= 0.65f)
			gGripLatched[hand] = true;
	}
}

static CVector
GetWeaponLocalMuzzle(int weaponType)
{
	if (ModelSets::IsTriPackWeaponsActive())
		if (const auto *fit = QuestTriPackWeaponFits::Find(weaponType))
			return fit->muzzle;
	switch(weaponType){
	case WEAPONTYPE_COLT45:
		return CVector(0.275f, 0.0004f, 0.0812f);
	case WEAPONTYPE_UZI:
		return CVector(0.241f, -0.0015f, 0.0817f);
	case WEAPONTYPE_SHOTGUN:
		return CVector(0.812f, -0.086f, 0.103f);
	case WEAPONTYPE_AK47:
		return CVector(0.638f, -0.047f, 0.083f);
	case WEAPONTYPE_M16:
		return CVector(0.741f, -0.066f, 0.137f);
	case WEAPONTYPE_SNIPERRIFLE:
		return CVector(0.770f, -0.0902f, 0.0902f);
	case WEAPONTYPE_ROCKETLAUNCHER:
		if(ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_WEAPONS) !=
		   ModelSets::MODEL_SET_MODERN)
			// Centre of the front opening, not an approximate point beside it.
			return CVector(-0.070460401f, 0.114642583f, 0.783905983f);
		return CVector(0.553f, 0.000f, 0.000f);
	case WEAPONTYPE_FLAMETHROWER:
		return CVector(0.780f, -0.058f, 0.095f);
	default:
		return CVector(0.250f, 0.0f, 0.080f);
	}
}

// Full native strength requires both speed at contact and a deliberate stroke.
// A fast tracking twitch or a slow follow-through cannot deliver full damage.
static float
MeleeImpactScale(float speed, float travel, bool fist)
{
	const float minimumSpeed = fist ? 0.35f : 0.30f;
	const float fullSpeed = fist ? 3.0f : 4.0f;
	const float fullTravel = fist ? 0.30f : 0.55f;
	const float velocity = Min(1.0f, Max(0.0f,
		(speed-minimumSpeed)/(fullSpeed-minimumSpeed)));
	const float distance = Min(1.0f, Max(0.0f, travel/fullTravel));
	return velocity*velocity*distance;
}

static CVector
MeleeModelTip(int weaponType)
{
	switch(weaponType){
	case WEAPONTYPE_BASEBALLBAT: return CVector(0.068f, -0.019f, 0.680f);
	default: return IsPhysicalGun(weaponType) ?
		GetWeaponLocalMuzzle(weaponType) : CVector(0.0f, 0.0f, 0.11f);
	}
}

static CVector
MeleeModelRoot(int weaponType)
{
	switch(weaponType){
	case WEAPONTYPE_BASEBALLBAT: return CVector(0.066f, 0.035f, 0.0f);
	default: return CVector(0.0f, 0.0f, 0.0f);
	}
}

// Express a world point relative to the first-person camera frame. Gesture
// speeds must come from this space: Tommy's locomotion, snap turns and
// anchor refreshes move the world-space blade at tens of metres per second,
// which kept the swing detector permanently above its calm threshold. The
// desktop implementation measures in the equivalent camera-relative space.
static CVector
ToMeleeTrackingSpace(const CVector &worldPoint)
{
	float right[3], up[3], at[3], position[3];
	if(!rw::vulkan::getFirstPersonViewFrame(right, up, at, position))
		return worldPoint;
	const CVector r = VectorFromArray(right);
	const CVector u = VectorFromArray(up);
	const CVector f = VectorFromArray(at);
	const CVector relative = worldPoint-VectorFromArray(position);
	return CVector(DotProduct(relative, r), DotProduct(relative, f),
		DotProduct(relative, u));
}

static void
UpdateMelee()
{
	const uint32 frame = CTimer::GetFrameCounter();
	const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
	const float dt = Max(0.001f, CTimer::GetTimeStepNonClippedInSeconds());
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		if(gMeleeStrike[hand].pending &&
		   frame-gMeleeStrike[hand].frame > 1U)
			gMeleeStrike[hand].pending = false;
		if(!IsGameplayAvailable() || FindPlayerVehicle() ||
		   NetGameSession::IsLocalPlayerPassenger() ||
		   !gPoseValid[hand] || IsSupportHand(hand) ||
		   QuestPda::IsHeldInHand(hand)){
			gMeleeStrike[hand].pending = false;
			gMeleeMotion[hand] = MeleeMotion();
			continue;
		}
		int slot = gHeldSlot[hand];
		int weaponType = -1;
		bool enabled = false;
		CVector root, tip;
		if(slot >= 0){
			weaponType = GetVrWeaponTypeForSlot(slot);
			enabled = IsPhysicalMelee(weaponType) || IsPhysicalGun(weaponType);
			if(!enabled){
				gMeleeStrike[hand].pending = false;
				gMeleeMotion[hand] = MeleeMotion();
				continue;
			}
			// Build the calibrated visible weapon from this input sample. The
			// render cache belongs to the previous frame and camera anchor; using
			// it here both delays a hit and measures old world points against the
			// new camera. Use the same full reach for collision as for rendering.
			CMatrix model;
			WeaponCalibration *calibration = GetCalibration(hand, weaponType);
			if(!calibration || !BuildWeaponModelMatrix(hand, *calibration, &model)){
				gMeleeStrike[hand].pending = false;
				gMeleeMotion[hand] = MeleeMotion();
				continue;
			}
			if(gSupportHand[hand] >= 0)
				ApplyTrackedWeaponTwoHandTransform(hand, weaponType, &model);
			root = model*MeleeModelRoot(weaponType);
			tip = model*MeleeModelTip(weaponType);
		}else{
			slot = WEAPONSLOT_UNARMED;
			weaponType = GetVrWeaponTypeForSlot(slot);
			enabled = IsPhysicalMelee(weaponType) &&
				gGrip[hand] >= 0.65f && gTrigger[hand] >= 0.45f;
			root = gGripMatrix[hand].GetPosition();
			tip = root+gAimMatrix[hand].GetForward()*0.11f;
		}
		if(!enabled){
			gMeleeStrike[hand].pending = false;
			gMeleeMotion[hand] = MeleeMotion();
			continue;
		}
		const CVector trackingRoot = ToMeleeTrackingSpace(root);
		const CVector trackingTip = ToMeleeTrackingSpace(tip);
		MeleeMotion &motion = gMeleeMotion[hand];
		if(!motion.valid || motion.slot != slot ||
		   motion.weaponType != weaponType ||
		   frame-motion.previousFrame > 2U || dt > 0.10f){
			gMeleeStrike[hand].pending = false;
			motion = MeleeMotion();
			motion.valid = true;
			// The first sample establishes a baseline and never hits. Permit a
			// deliberate swing on the next sample: requiring a perfectly calm
			// long blade before its first hit could leave it disarmed forever
			// when the player grabbed it directly into a series of swings.
			motion.armed = true;
			motion.slot = slot;
			motion.weaponType = weaponType;
			motion.previousRoot = root;
			motion.previousTip = tip;
			motion.previousTrackingRoot = trackingRoot;
			motion.previousTrackingTip = trackingTip;
			motion.previousFrame = frame;
			motion.calmSince = now;
			continue;
		}
		const float trackingTravel =
			(trackingTip-motion.previousTrackingTip).Magnitude();
		const float tipSpeed = trackingTravel/dt;
		const float rootSpeed =
			(trackingRoot-motion.previousTrackingRoot).Magnitude()/dt;
		const float threshold =
			slot == WEAPONSLOT_UNARMED ? 0.35f : 0.30f;
		const bool calm = slot == WEAPONSLOT_UNARMED ?
			tipSpeed <= 0.22f :
			tipSpeed <= 0.20f && rootSpeed <= 0.20f;
		if(calm){
			if(!motion.strikeInProgress) motion.swingTravel = 0.0f;
			if(motion.calmSince == 0)
				motion.calmSince = now;
			if(slot == WEAPONSLOT_UNARMED ||
			   now-motion.calmSince >= 70U)
				motion.armed = true;
		}else
			motion.calmSince = 0;
		if(!motion.armed && motion.lastStrikeTime &&
		   now-motion.lastStrikeTime >= 450U)
			motion.armed = true;
		// Large discontinuities are tracking loss or recenter events, never
		// superhuman attacks. Keep the new sample but require calm to rearm.
		if(trackingTravel > 0.65f){
			gMeleeStrike[hand].pending = false;
			motion.armed = false;
			motion.strikeInProgress = false;
			motion.swingTravel = 0.0f;
			motion.previousRoot = root;
			motion.previousTip = tip;
			motion.previousTrackingRoot = trackingRoot;
			motion.previousTrackingTip = trackingTip;
			motion.previousFrame = frame;
			continue;
		}
		const bool deliberate = slot == WEAPONSLOT_UNARMED ?
			rootSpeed >= 0.30f : rootSpeed >= 0.20f ||
			(trackingTip-trackingRoot-motion.previousTrackingTip+
			 motion.previousTrackingRoot).Magnitude()/dt >= 0.50f;
		if(motion.strikeInProgress && now > motion.strikeContinueUntil){
			motion.strikeInProgress = false;
			motion.swingTravel = 0.0f;
		}
		if(enabled && motion.armed && !calm)
			motion.swingTravel += trackingTravel;
		const bool fastStrikeSample = enabled && motion.armed &&
			tipSpeed >= threshold && deliberate &&
			now-motion.lastStrikeTime >= 220U;
		if(fastStrikeSample){
			motion.strikeInProgress = true;
			motion.strikeContinueUntil = now+180U;
		}
		// Once a genuine fast swing has started, keep publishing its slower
		// tail. The trigger frame's short sweep segment usually hasn't reached
		// the target yet; the weapon must keep dealing contact while it
		// travels. Without this a swing only landed when the player's own
		// movement carried the one-frame segment onto the target -- running
		// into someone worked, standing still and swinging a bat did not.
		// Contact ends the window immediately, so this cannot repeat-hit.
		const bool continuationSample =
			motion.strikeInProgress &&
			now <= motion.strikeContinueUntil && tipSpeed >= 0.08f;
		if(enabled && motion.armed &&
		   (fastStrikeSample || continuationSample) &&
		   !gMeleeStrike[hand].pending){
			MeleeStrike &strike = gMeleeStrike[hand];
			strike.pending = true;
			strike.slot = slot;
			strike.weaponType = weaponType;
			strike.tipStart = motion.previousTip;
			strike.tipEnd = tip;
			strike.rootStart = motion.previousRoot;
			strike.rootEnd = root;
			strike.speed = tipSpeed;
			strike.impactScale = MeleeImpactScale(tipSpeed, motion.swingTravel,
				slot == WEAPONSLOT_UNARMED);
			strike.frame = frame;
		}
		motion.previousRoot = root;
		motion.previousTip = tip;
		motion.previousTrackingRoot = trackingRoot;
		motion.previousTrackingTip = trackingTip;
		motion.previousFrame = frame;
	}
}

static CVector
GetWeaponLocalBarrelDirection(int weaponType)
{
	switch(weaponType){
	case WEAPONTYPE_COLT45:
		return CVector(0.9973f, -0.0734f, 0.0f);
	case WEAPONTYPE_UZI:
		return CVector(0.9974f, -0.0726f, 0.0f);
	case WEAPONTYPE_SHOTGUN:
		return CVector(0.9921f, -0.1255f, 0.0f);
	case WEAPONTYPE_AK47:
		return CVector(0.9934f, -0.1147f, 0.0f);
	case WEAPONTYPE_M16:
		return CVector(0.9925f, -0.1218f, 0.0068f);
	case WEAPONTYPE_SNIPERRIFLE:
		return CVector(0.9891f, -0.1477f, 0.0f);
	case WEAPONTYPE_ROCKETLAUNCHER:
		if(ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_WEAPONS) !=
		   ModelSets::MODEL_SET_MODERN)
			// Direction between the III mesh's rear and front tube centres.
			return CVector(-0.295286557f, 0.132528077f, 0.946172372f);
		return CVector(1.0f, 0.0f, 0.0f);
	case WEAPONTYPE_FLAMETHROWER:
		if (ModelSets::IsTriPackWeaponsActive())
			return CVector(0.995f, -0.100f, 0.0f);
		if(ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_WEAPONS) !=
		   ModelSets::MODEL_SET_MODERN)
			return CVector(0.9943f, -0.1063f, 0.0f);
		return CVector(1.0f, 0.0f, 0.0f);
	default:
		return CVector(1.0f, 0.0f, 0.0f);
	}
}

static bool
BuildWeaponMuzzleRay(const CMatrix &weaponMatrix, int weaponType,
	CVector *source, CVector *direction)
{
	const CVector localDir = GetWeaponLocalBarrelDirection(weaponType);
	*direction = weaponMatrix.GetRight() * localDir.x +
		weaponMatrix.GetForward() * localDir.y +
		weaponMatrix.GetUp() * localDir.z;
	if(direction->MagnitudeSqr() <= 0.0001f)
		return false;
	direction->Normalise();

	const CVector localMuzzle = GetWeaponLocalMuzzle(weaponType);
	*source = weaponMatrix.GetPosition() +
		weaponMatrix.GetRight()*localMuzzle.x +
		weaponMatrix.GetForward()*localMuzzle.y +
		weaponMatrix.GetUp()*localMuzzle.z;
	return true;
}

static bool
BuildCalibratedWeaponAim(const CMatrix &weaponMatrix, const CMatrix &aimMatrix,
	int weaponType, const WeaponCalibration &calibration,
	const WeaponCalibration &defaults, CVector *source, CVector *direction)
{
	if(!BuildWeaponMuzzleRay(weaponMatrix, weaponType, source, direction))
		return false;

	// The measured muzzle is the factory zero. Keep the existing aim-space
	// axes and half-centimetre units for saved per-hand adjustments.
	CVector offset = aimMatrix.GetRight()*((calibration.aimOffsetX-defaults.aimOffsetX)/200.0f) +
		aimMatrix.GetUp()*((calibration.aimOffsetY-defaults.aimOffsetY)/200.0f) +
		aimMatrix.GetForward()*((calibration.aimOffsetZ-defaults.aimOffsetZ)/200.0f);
	const int fullTurn = 360*WEAPON_VALUE_SCALE;
	const float pitch = DEGTORAD((float)((calibration.aimRotationX-defaults.aimRotationX)%fullTurn)/WEAPON_VALUE_SCALE);
	const float yaw = DEGTORAD((float)((calibration.aimRotationY-defaults.aimRotationY)%fullTurn)/WEAPON_VALUE_SCALE);
	const float roll = DEGTORAD((float)((calibration.aimRotationZ-defaults.aimRotationZ)%fullTurn)/WEAPON_VALUE_SCALE);
	if(pitch != 0.0f || yaw != 0.0f){
		const CVector right = aimMatrix.GetRight();
		const CVector up = RotateAroundAxis(aimMatrix.GetUp(), right, pitch);
		*direction = RotateAroundAxis(RotateAroundAxis(*direction, right, pitch), up, yaw);
		direction->Normalise();
		offset = RotateAroundAxis(RotateAroundAxis(offset, right, pitch), up, yaw);
	}
	// Roll moves the offset around the resulting aim axis.
	*source += RotateAroundAxis(offset, *direction, roll);
	return true;
}

static bool
BuildAim(int hand, int weaponType, CVector *source, CVector *direction)
{
	if(!source || !direction || hand < 0 || hand >= VR_HAND_COUNT ||
	   !gPoseValid[hand] || gHeldSlot[hand] < 0)
		return false;

	if(IsPhysicalThrowable(weaponType)){
		*direction = gAimMatrix[hand].GetForward();
		if(direction->MagnitudeSqr() <= 0.0001f)
			return false;
		direction->Normalise();
		*source = gAimMatrix[hand].GetPosition() + (*direction)*0.15f;
		return true;
	}

	const WeaponCalibration *calibration = GetCalibration(hand, weaponType);
	if(!calibration)
		return false;

	CMatrix weaponMatrix;
	bool haveMatrix = false;
	const uint32 frame = CTimer::GetFrameCounter();
	if(gWeaponContactFrame[hand] >= frame - 1U &&
	   gWeaponContactSlot[hand] == gHeldSlot[hand] &&
	   gWeaponContactType[hand] == weaponType){
		weaponMatrix = gWeaponContactMatrix[hand];
		haveMatrix = true;
	}else{
		if(BuildWeaponModelMatrix(hand, *calibration, &weaponMatrix)){
			if(!VrBodyIK::WeaponOwnershipActive()){
				CVector pivot, axis;
				float angle;
				if(BuildTwoHandRotation(hand, weaponType, &pivot, &axis, &angle)){
					weaponMatrix.GetRight() = RotateAroundAxis(weaponMatrix.GetRight(), axis, angle);
					weaponMatrix.GetUp() = RotateAroundAxis(weaponMatrix.GetUp(), axis, angle);
					weaponMatrix.GetForward() = RotateAroundAxis(weaponMatrix.GetForward(), axis, angle);
					weaponMatrix.GetPosition() = pivot + RotateAroundAxis(weaponMatrix.GetPosition() - pivot, axis, angle);
				}
			}
			haveMatrix = true;
		}
	}

	if(!haveMatrix)
		return false;

	CMatrix aimFrame = gAimMatrix[hand];
	if(IsTwoHanded(weaponType) && gSupportHand[hand] >= 0){
		CVector pivot, axis;
		float angle;
		if(BuildTwoHandRotation(hand, weaponType, &pivot, &axis, &angle)){
			aimFrame.GetRight() = RotateAroundAxis(aimFrame.GetRight(), axis, angle);
			aimFrame.GetUp() = RotateAroundAxis(aimFrame.GetUp(), axis, angle);
			aimFrame.GetForward() = RotateAroundAxis(aimFrame.GetForward(), axis, angle);
			aimFrame.GetPosition() = pivot + RotateAroundAxis(aimFrame.GetPosition() - pivot, axis, angle);
		}
	}
	WeaponCalibration defaults;
	GetDefaultCalibration(weaponType, hand, &defaults);
	return BuildCalibratedWeaponAim(weaponMatrix, aimFrame, weaponType,
		*calibration, defaults, source, direction);
}

static bool
BuildScopeCentreTarget(CVector *target)
{
	if(!target || !IsGameplayAvailable() || FindPlayerVehicle())
		return false;
	float viewRight[3], viewUp[3], viewAt[3], viewPosition[3];
	if(!rw::vulkan::getFirstPersonViewFrame(
	   viewRight, viewUp, viewAt, viewPosition))
		return false;

	const CVector origin = VectorFromArray(viewPosition);
	CVector forward = VectorFromArray(viewAt);
	if(forward.MagnitudeSqr() < 0.0001f)
		return false;
	forward.Normalise();

	// The scope/camera overlay is centred on the HMD view, so its centre ray is
	// authoritative while the optic is active. Converge the tracked muzzle on
	// the first world point under that ray, matching the desktop implementation.
	*target = origin+forward*150.0f;
	CColPoint point;
	CEntity *hitEntity = nil;
	CVehicle *ownVeh = FindPlayerVehicle();
	if(ownVeh == nil)
		NetGameSession::GetLocalPassengerVehicleAndSeat(&ownVeh, nullptr);
	bool ownVehRemoved = false;
	if(ownVeh != nil && ownVeh->m_entryInfoList.first != nil){
		ownVeh->Remove();
		ownVehRemoved = true;
	}
	CEntity *savedIgnoreEntity = CWorld::pIgnoreEntity;
	CWorld::pIgnoreEntity = FindPlayerPed();
	if(CWorld::ProcessLineOfSight(origin, *target, point, hitEntity,
	   true, true, true, true, true, false, false))
		*target = point.point;
	CWorld::pIgnoreEntity = savedIgnoreEntity;
	if(ownVehRemoved)
		ownVeh->Add();
	return true;
}

static void
UpdateScope()
{
	if(!IsGameplayAvailable() || FindPlayerVehicle()){
		gScopeHand = -1;
		gScopeWeaponType = -1;
		gScopeCandidateHand = -1;
		gScopeCandidateType = -1;
		gScopeCandidateSince = gScopeReleaseSince = 0;
		return;
	}
	float viewRight[3], viewUp[3], viewAt[3], viewPosition[3];
	if(!rw::vulkan::getFirstPersonViewFrame(
	   viewRight, viewUp, viewAt, viewPosition)){
		gScopeHand = -1;
		gScopeWeaponType = -1;
		return;
	}
	const CVector head = VectorFromArray(viewPosition);
	CVector headForward = VectorFromArray(viewAt);
	CVector headUp = VectorFromArray(viewUp);
	CVector headRight = VectorFromArray(viewRight);
	headForward.Normalise();
	headUp.Normalise();
	headRight.Normalise();
	const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
	int candidateHand = -1;
	int candidateType = -1;
	float candidateScore = 1000.0f;
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		const int slot = gHeldSlot[hand];
		const int weaponType =
			slot >= 0 ? GetVrWeaponTypeForSlot(slot) : -1;
		if(!IsScopeWeapon(weaponType) || !gPoseValid[hand] || gScopeAimMode == SCOPE_AIM_OFF)
			continue;
		const CVector relative =
			gAimMatrix[hand].GetPosition()-head;
		const float distance = relative.Magnitude();
		const float forward = DotProduct(relative, headForward);
		const float height = DotProduct(relative, headUp);
		const float lateral = DotProduct(relative, headRight);
		CVector aimSource, aim;
		if(!BuildAim(hand, weaponType, &aimSource, &aim))
			continue;
		aim.Normalise();
		const float alignment = DotProduct(headForward, aim);
		const bool physicalScope = (gScopeAimMode == SCOPE_AIM_3D_PHYSICAL);
		if(physicalScope){
			if(distance < 0.03f || distance > 1.15f ||
			   forward < -0.15f || forward > 1.05f ||
			   height < -0.50f || height > 0.35f ||
			   Abs(lateral) > 0.60f || alignment < 0.35f)
				continue;
		}else{
			if(distance < 0.04f || distance > 0.65f ||
			   forward < -0.03f || forward > 0.58f ||
			   height < -0.30f || height > 0.14f ||
			   Abs(lateral) > 0.30f || alignment < 0.70f)
				continue;
		}
		const float score = distance+Abs(lateral)*1.5f+
			(1.0f-alignment)*0.8f;
		if(score < candidateScore){
			candidateScore = score;
			candidateHand = hand;
			candidateType = weaponType;
		}
	}
	if(candidateHand >= 0){
		if(gScopeHand == candidateHand &&
		   gScopeWeaponType == candidateType){
			gScopeReleaseSince = 0;
			gScopeCandidateHand = candidateHand;
			gScopeCandidateType = candidateType;
			gScopeCandidateSince = 0;
			return;
		}
		if(gScopeCandidateHand != candidateHand ||
		   gScopeCandidateType != candidateType){
			gScopeCandidateHand = candidateHand;
			gScopeCandidateType = candidateType;
			gScopeCandidateSince = now;
		}
		if(gScopeCandidateSince == 0)
			gScopeCandidateSince = now;
		const uint32 activateDelayMs =
			(gScopeAimMode == SCOPE_AIM_3D_PHYSICAL) ? 0U : 120U;
		if(now-gScopeCandidateSince >= activateDelayMs){
			gScopeHand = candidateHand;
			gScopeWeaponType = candidateType;
			gScopeReleaseSince = 0;
		}
	}else{
		gScopeCandidateHand = -1;
		gScopeCandidateType = -1;
		gScopeCandidateSince = 0;
		if(gScopeHand >= 0){
			if(gScopeReleaseSince == 0)
				gScopeReleaseSince = now;
			if(now-gScopeReleaseSince >= 180U){
				gScopeHand = -1;
				gScopeWeaponType = -1;
				gScopeReleaseSince = 0;
			}
		}
	}
}

static void
UpdatePhysicalScopeZoom(CControllerState *state, const androidgame::PadInput &input,
    bool blocked)
{
	if(blocked || gScopeHand < 0 || gScopeAimMode != SCOPE_AIM_3D_PHYSICAL ||
	   gScopeWeaponType != WEAPONTYPE_SNIPERRIFLE)
		return;
	const float zoomStickY = androidgame::VrSouthpawEnabled() ? input.leftStickY : input.rightStickY;
	gPhysicalScopeZoom = QuestScopeZoom::Step(gPhysicalScopeZoom, zoomStickY,
		CTimer::GetTimeStepNonClippedInSeconds());
	// The vertical axis belongs to the optic while aiming, even at a zoom
	// limit. It must not also move the legacy camera or native sniper zoom.
	state->RightStickY = 0;
}

static void
ResetInteraction()
{
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		ClearSupportForHand(hand);
		gHeldSlot[hand] = -1;
		gHolsterSelection[hand] = -1;
		gWeaponRenderSlot[hand] = -1;
		gWeaponContactSlot[hand] = -1;
		gDropped[hand] = DroppedWeapon();
		gMeleeMotion[hand] = MeleeMotion();
		gMeleeStrike[hand] = MeleeStrike();
		gThrowablePreview[hand] = false;
		ResetManualReloadState(gManualReloadState[hand]);
		gManualReloadGripDown[hand] = gGrip[hand] >= 0.45f;
		gTrackedDetonatorWasActive[hand] = false;
		gTrackedDetonatorWaitForRelease[hand] = false;
		gTrackedDetonatorJustPressed[hand] = false;
	}
	gScopeHand = -1;
	gScopeWeaponType = -1;
	gScopeCandidateHand = -1;
	gScopeCandidateType = -1;
	gScopeCandidateSince = gScopeReleaseSince = 0;
}

static void
ResetKnockdownInteraction()
{
	// Return both hands to inventory holsters, not catchable thrown props.
	// Inventory/ammunition and loadout assignments are intentionally untouched.
	ResetInteraction();
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		// Holding grip through the fall must not count as a fresh holster grab.
		gGripLatched[hand] = gGrip[hand] >= 0.45f;
		gPreviousPoseTime[hand] = 0;
		gHandVelocity[hand] = CVector(0,0,0);
		gTriggerPressed[hand] = false;
		gTriggerJustPressed[hand] = false;
		gTriggerJustReleased[hand] = false;
	}
	gActiveFire = false;
	gActiveFireHand = -1;
	gActiveFireWeaponType = -1;
	gActiveThrowable = false;
	gBodyForwardValid = false;
}

#include "QuestSurrenderRuntime.h"

} // namespace

bool
ApplyTouchInput(CControllerState *state)
{
	if(!state)
		return false;
	LoadSettings();
	const androidgame::PadInput &input = androidgame::GetPadInput();
	UpdatePoses(input);
	const bool menu = androidgame::VrMenuConsumesInput();
	UpdateSurrender(menu || !IsGameplayAvailable());
	const bool gameplay = IsGameplayAvailable();
	// Passenger hands stay free even if a weapon was held when boarding.
	if(IsQuestTrainPassenger())
		ResetInteraction();
	const bool knockedDown = androidgame::VrKnockdownPresentationActive();
	if(knockedDown)
		ResetKnockdownInteraction();
	const bool shortcutModifier =
		input.leftGrip >= 0.75f && input.rightGrip >= 0.75f &&
		gHeldSlot[0] < 0 && gHeldSlot[1] < 0 &&
		!IsTrackedDetonatorHandReserved(0) &&
		!IsTrackedDetonatorHandReserved(1);
	const float cycleStickX = androidgame::VrSouthpawEnabled() ? input.leftStickX : input.rightStickX;
	const float cycleStickY = androidgame::VrSouthpawEnabled() ? input.leftStickY : input.rightStickY;
	const bool weaponStickHorizontal =
		fabsf(cycleStickX) >= 0.65f &&
		fabsf(cycleStickX) > fabsf(cycleStickY);
	// Desktop fallback for players who disable physical VR hands: both grips
	// turn the turn stick into one-shot previous/next weapon input instead of
	// camera rotation. CPad owns edge detection through its normal old/new
	// Shoulder2 states, so holding the stick cannot race through every slot.
	const bool weaponCycleLeft = gameplay && !menu && !gHandsEnabled &&
		!FindPlayerVehicle() && shortcutModifier &&
		weaponStickHorizontal && cycleStickX < 0.0f;
	const bool weaponCycleRight = gameplay && !menu && !gHandsEnabled &&
		!FindPlayerVehicle() && shortcutModifier &&
		weaponStickHorizontal && cycleStickX > 0.0f;
	const uint32 vehicleCapturedHands =
		UpdateQuestDrivingInput(state, menu || !gameplay);
	const bool inVehicle = FindPlayerVehicle() != nil;
	if(!inVehicle)
		UpdateWeaponTriggerEdges(menu || !gameplay, vehicleCapturedHands, input);
	UpdateTrackedDetonatorInput(menu || !gameplay || IsQuestTrainPassenger() || QuestRadio::Interacting() || QuestPda::Interacting());
	// Allow sidearm manual reload inside vehicles when immersive driving is active.
	UpdateManualReloadInput(menu || !gameplay || QuestRadio::Interacting() || QuestPda::Interacting());
	if(gameplay && !menu && !IsQuestTrainPassenger() &&
	   (!FindPlayerVehicle() || IsImmersiveDrivingActive()))
		UpdateHolsterInput(vehicleCapturedHands);
	else if(gameplay && !menu && inVehicle && !IsImmersiveDrivingActive() &&
	        !IsQuestTrainPassenger()){
		if(gHeldSlot[0] >= 0 || gHeldSlot[1] >= 0 ||
		   gSupportHand[0] >= 0 || gSupportHand[1] >= 0 ||
		   gScopeHand >= 0){
			ResetInteraction();
			for(int hand = 0; hand < VR_HAND_COUNT; hand++)
				gGripLatched[hand] = gGrip[hand] >= 0.45f;
		}
	}
	else if(gWeaponCalibrationPreview && gameplay)
		UpdateWeaponCalibrationSupportPreview();
	else if(!gameplay && !knockedDown)
		ResetInteraction();
	// A draw or holster can change which firing path owns B during this frame.
	if(inVehicle)
		UpdateWeaponTriggerEdges(menu || !gameplay || QuestRadio::Interacting() || QuestPda::Interacting(), vehicleCapturedHands, input);
	ApplyQuestVehicleButtonInput(state, menu || !gameplay);
	const bool vehicleWeaponButtonConsumed =
		gameplay && !menu && inVehicle && IsImmersiveDrivingActive() &&
		(gHeldSlot[0] >= 0 || gHeldSlot[1] >= 0);
	UpdateMelee();
	if(gameplay && !menu && !inVehicle && !IsQuestTrainPassenger()){
		const CVector handPos[2] = { gGripMatrix[0].GetPosition(), gGripMatrix[1].GetPosition() };
		unsigned int busy = vehicleCapturedHands;
		for(int h = 0; h < VR_HAND_COUNT; ++h){
			if(gHeldSlot[h] >= 0 || IsSupportHand(h) || IsAuxiliaryHandReserved(h) ||
			   QuestPda::IsHeldInHand(h) || QuestPda::Interacting() || QuestRadio::Interacting())
				busy |= (1u << h);
		}
		VrWorldInteractionRuntime::Update(handPos, gHandVelocity, gGrip, gPoseValid, busy);
	}else{
		VrWorldInteractionRuntime::Reset();
	}
	// Interactive 4-step in-world VR onboarding checklist (holster -> aim/fire -> PDA -> wheel).
	{
		static VrOnboarding::Progress gOnboarding;
		static int gLastShownStep = -1;
		if(androidgame::VrConsumeOnboardingStartRequest()){
			gOnboarding.Start();
			gLastShownStep = -1;
		}
		if(gOnboarding.active && gameplay && !menu){
			const bool weaponHeld = gHeldSlot[0] >= 0 || gHeldSlot[1] >= 0;
			const bool twoHandOrFired = gSupportHand[0] >= 0 || gSupportHand[1] >= 0 || gActiveFire;
			const bool pdaOpen = QuestPda::IsActive();
			const bool wheelGrabbed = IsImmersiveSteeringHandleGrabbed(0) || IsImmersiveSteeringHandleGrabbed(1);
			auto showHelpAscii = [](const char *msg) {
				wchar wbuf[128];
				size_t i = 0;
				for(; msg && msg[i] && i + 1 < ARRAY_SIZE(wbuf); ++i)
					wbuf[i] = (wchar)(unsigned char)msg[i];
				wbuf[i] = 0;
				CHud::SetHelpMessage(wbuf, true);
			};
			if(gOnboarding.Update(weaponHeld, twoHandOrFired, pdaOpen, wheelGrabbed)){
				androidgame::TriggerHapticEvent(0, VrHapticProfiles::HAPTIC_HOLSTER_SNAP, 1.0f);
				androidgame::TriggerHapticEvent(1, VrHapticProfiles::HAPTIC_HOLSTER_SNAP, 1.0f);
				gLastShownStep = -1;
				if(gOnboarding.completed){
					androidgame::VrMarkOnboardingCompleted();
					showHelpAscii("VR TUTORIAL COMPLETE - ENJOY LIBERTY CITY!");
				}
			}
			if(gOnboarding.active && gLastShownStep != gOnboarding.currentStep){
				gLastShownStep = gOnboarding.currentStep;
				showHelpAscii(gOnboarding.CurrentPrompt());
			}
		}
	}
	UpdateScope();
	UpdatePhysicalScopeZoom(state, input, !gameplay || menu || knockedDown);

	// CapturePad has to map triggers to classic acceleration/brake for vehicles.
	// On foot those same states must not become a second animation-driven shot:
	// retain the face buttons, but remove only the trigger contribution.
	// In Immersive/Motion driving B is consumed by the physically aimed weapon;
	// do not also pass it into the legacy vehicle action.
	if(vehicleWeaponButtonConsumed)
		state->Circle = 0;
	if(androidgame::VrKnockdownPresentationActive() && !menu){
		// Native attack/weapon cycling must not leak through while the
		// tracked path is suspended, especially during the recovery blend.
		androidgame::PadInput mappedInput = input;
		androidgame::VrApplyPadBindings(state, mappedInput, false);
		const int mode = CPad::GetPad(0)->GetMode();
		if(mode == 0 || mode == 1) state->Circle = 0;
		if(mode == 2) state->Cross = 0;
		if(mode == 3) state->RightShoulder1 = 0;
		state->LeftShoulder2 = state->RightShoulder2 = 0;
	}
	if(gameplay && !menu && !FindPlayerVehicle()){
		const int padMode = CPad::GetPad(0)->GetMode();
		// Rebuild the mapped buttons from the CONTROLS assignment without the
		// triggers. The attack button of the current pad mode then belongs to
		// the physically aimed weapon, whichever input reaches it.
		androidgame::PadInput mappedInput = input;
		androidgame::VrApplyPadBindings(state, mappedInput, false);
		if(padMode == 2)
			state->Cross = 0;
		if(padMode == 0 || padMode == 1)
			state->Circle = 0;
		if(gHeldSlot[0] >= 0 || IsSupportHand(0) ||
		   IsAuxiliaryHandReserved(0))
			state->LeftShoulder1 = 0;
		if(gHeldSlot[1] >= 0 || IsSupportHand(1) ||
		   IsAuxiliaryHandReserved(1) || padMode == 3)
			state->RightShoulder1 = 0;
		// Re-apply physical exterior car door pull pulse AFTER VrApplyPadBindings
		// so pulling a car door handle on foot is not wiped before CPad reads it.
		ApplyQuestPhysicalDoorPulseToPad(state);
		// While seated as a multiplayer passenger, keep on-foot stick/jump/sprint/Triangle
		// suppressed AFTER VrApplyPadBindings so B/Triangle never leaks into native single-player
		// EnterCar (which would trap CPlayerPed in PED_OPEN_DOOR/PED_ENTER_CAR and freeze controls).
		if(NetGameSession::IsLocalPlayerPassenger()){
			state->LeftStickX = 0;
			state->LeftStickY = 0;
			state->Square = 0;
			state->Cross = 0;
			state->Triangle = 0;
			if(CPlayerPed *paxPlayer = FindPlayerPed(); paxPlayer != nil){
				const eWeaponType wt = paxPlayer->GetWeapon()->m_eWeaponType;
				if(wt == WEAPONTYPE_UNARMED || wt == WEAPONTYPE_BASEBALLBAT)
					state->Circle = 0;
			}
		}
	}
	if(weaponCycleLeft || weaponCycleRight){
		state->RightStickX = 0;
		state->LeftShoulder1 = 0;
		state->RightShoulder1 = 0;
		if(weaponCycleLeft)
			state->LeftShoulder2 = Max(
				state->LeftShoulder2, (int16)255);
		if(weaponCycleRight)
			state->RightShoulder2 = Max(
				state->RightShoulder2, (int16)255);
	}
	return true;
}

bool AreTrackedHandsEnabled() { LoadSettings(); return gHandsEnabled && gVrFirstPersonActive && !IsQuestTrainCinematic() && !IsQuestXboxTrainTransition(); }
bool ShouldUseTrackedHands()
{
	return AreTrackedHandsEnabled() &&
		(IsQuestTrainPassenger() || !FindPlayerVehicle() || IsImmersiveDrivingActive());
}
bool IsTrackedHandReady(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT &&
		gPoseValid[hand] && ShouldUseTrackedHands();
}
// The calibration page has to show what is being calibrated, whatever the
// player has done with the highlights during ordinary play.
void
SetQuestWeaponCalibrationPreview(bool visible)
{
	gWeaponCalibrationPreview = visible;
}

bool AreWeaponHolsterHighlightsEnabled()
{
	LoadSettings();
	return gHolsterHighlights || gWeaponCalibrationPreview;
}
bool IsTrackedWeaponLaserEnabled() { LoadSettings(); return gWeaponLaser; }

bool IsTrackedScopeActive() { return gScopeHand >= 0 && gScopeAimMode != SCOPE_AIM_OFF; }
bool IsTrackedScopeActiveForHand(int hand) { return gScopeHand == hand && gScopeAimMode != SCOPE_AIM_OFF; }
bool IsTrackedScopeOverlayActive() { return IsTrackedScopeActive() && gScopeAimMode == SCOPE_AIM_2D_OVERLAY; }
bool IsTrackedScopeOverlayActiveForHand(int hand) { return IsTrackedScopeActiveForHand(hand) && gScopeAimMode == SCOPE_AIM_2D_OVERLAY; }
float GetTrackedPhysicalScopeZoom() { return gPhysicalScopeZoom; }
int GetTrackedScopeWeaponType() { return gScopeWeaponType; }

int GetQuestScopeAimMode() { LoadSettings(); return gScopeAimMode; }

const char *
GetQuestScopeAimModeName()
{
	LoadSettings();
	switch(gScopeAimMode){
	case SCOPE_AIM_2D_OVERLAY: return "2D OVERLAY";
	case SCOPE_AIM_3D_PHYSICAL: return "3D PHYSICAL";
	case SCOPE_AIM_OFF: return "OFF";
	default: return "UNKNOWN";
	}
}

void
CycleQuestScopeAimMode(int direction)
{
	LoadSettings();
	gScopeAimMode = (gScopeAimMode + (direction < 0 ? (SCOPE_AIM_MODE_COUNT - 1) : 1)) % SCOPE_AIM_MODE_COUNT;
	char buf[16];
	snprintf(buf, sizeof(buf), "%d", gScopeAimMode);
	WritePrivateProfileStringA("VR", "PhysicalScopeAim", buf, kSettingsPath);
	if(gScopeAimMode == SCOPE_AIM_OFF){
		gScopeHand = -1;
		gScopeWeaponType = -1;
	}
}

bool
GetTrackedScopeReticlePos(float *screenX, float *screenY, float *worldTarget)
{
	if(!screenX || !screenY)
		return false;
	*screenX = (float)RsGlobal.width * 0.5f;
	*screenY = (float)RsGlobal.height * 0.5f;
	if(gScopeHand < 0 || gScopeWeaponType < 0)
		return false;
	CVector source, direction;
	if(!GetTrackedWeaponAim(gScopeHand, gScopeWeaponType, &source, &direction))
		return false;
	direction.Normalise();
	CVector targetPoint = source + direction * CWeaponInfo::GetWeaponInfo((eWeaponType)gScopeWeaponType)->m_fRange;
	CColPoint point;
	CEntity *hitEntity = nil;
	CVehicle *ownVeh = FindPlayerVehicle();
	if(ownVeh == nil)
		NetGameSession::GetLocalPassengerVehicleAndSeat(&ownVeh, nullptr);
	bool ownVehRemoved = false;
	if(ownVeh != nil && ownVeh->m_entryInfoList.first != nil){
		ownVeh->Remove();
		ownVehRemoved = true;
	}
	CEntity *savedIgnoreEntity = CWorld::pIgnoreEntity;
	CWorld::pIgnoreEntity = FindPlayerPed();
	if(CWorld::ProcessLineOfSight(source, targetPoint, point, hitEntity,
	   true, true, true, true, true, true, false))
		targetPoint = point.point;
	CWorld::pIgnoreEntity = savedIgnoreEntity;
	if(ownVehRemoved)
		ownVeh->Add();
	if(worldTarget){
		worldTarget[0] = targetPoint.x;
		worldTarget[1] = targetPoint.y;
		worldTarget[2] = targetPoint.z;
	}
	RwV3d targetRw = { targetPoint.x, targetPoint.y, targetPoint.z };
	RwV3d screenPos;
	float szx, szy;
	if(CSprite::CalcScreenCoors(targetRw, &screenPos, &szx, &szy, false) && screenPos.z > 0.0f){
		const float maxOffsetX = (float)RsGlobal.width * 0.28f;
		const float maxOffsetY = (float)RsGlobal.height * 0.28f;
		const float midX = (float)RsGlobal.width * 0.5f;
		const float midY = (float)RsGlobal.height * 0.5f;
		*screenX = Clamp(screenPos.x, midX - maxOffsetX, midX + maxOffsetX);
		*screenY = Clamp(screenPos.y, midY - maxOffsetY, midY + maxOffsetY);
		return true;
	}
	return false;
}

bool
ShouldUseTrackedWeapon(int hand)
{
	return !IsQuestTrainPassenger() && hand >= 0 && hand < VR_HAND_COUNT &&
		gHeldSlot[hand] >= 0 && gPoseValid[hand] &&
		IsGameplayAvailable() &&
		(!FindPlayerVehicle() || IsImmersiveDrivingActive());
}

bool IsTrackedWeaponTriggerPressed(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT &&
		gTriggerPressed[hand] &&
		(!FindPlayerVehicle() || IsImmersiveDrivingActive());
}
bool IsTrackedWeaponTriggerJustPressed(int hand)
{
	return IsTrackedWeaponTriggerPressed(hand) &&
		gTriggerJustPressed[hand];
}

static int
GetTrackedWeaponFireTriggerHand(int hand, int weaponType)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || gHeldSlot[hand] < 0 ||
	   !gPoseValid[hand] || !IsGameplayAvailable())
		return -1;
	if(weaponType != WEAPONTYPE_ROCKETLAUNCHER)
		return hand;
	const int opposite = 1-hand;
	// Rockets require a live two-hand grip, including when grip-lock keeps
	// the launcher in the primary hand or the player is in a vehicle.
	if(gSupportHand[hand] != opposite || !gPoseValid[opposite] ||
	   gGrip[hand] <= 0.30f || gGrip[opposite] <= 0.30f)
		return -1;
	if(FindPlayerVehicle())
		return hand;
	// The RPG model is shouldered from the support side: right-held uses L2,
	// left-held uses R2. Never steal a trigger from another gun/detonator.
	if(gHeldSlot[opposite] >= 0 || IsTrackedDetonatorActive(opposite))
		return -1;
	return opposite;
}

bool IsTrackedWeaponFireTriggerPressed(int hand, int weaponType)
{
	const int triggerHand = GetTrackedWeaponFireTriggerHand(hand, weaponType);
	return triggerHand >= 0 && gTriggerPressed[triggerHand];
}

bool IsTrackedWeaponFireTriggerJustPressed(int hand, int weaponType)
{
	const int triggerHand = GetTrackedWeaponFireTriggerHand(hand, weaponType);
	return triggerHand >= 0 && gTriggerPressed[triggerHand] &&
		gTriggerJustPressed[triggerHand];
}
bool IsTrackedWeaponTriggerJustReleased(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT &&
		gTriggerJustReleased[hand] &&
		(!FindPlayerVehicle() || IsImmersiveDrivingActive());
}
bool IsTrackedDetonatorActive(int hand) { return !IsQuestTrainPassenger() && IsTrackedDetonatorHandReserved(hand) && gPoseValid[hand]; }
bool IsTrackedDetonatorTriggerJustPressed(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT &&
		IsTrackedDetonatorActive(hand) &&
		gTrackedDetonatorJustPressed[hand];
}
void NotifyTrackedDetonatorActivated(int hand)
{
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return;
	gTrackedDetonatorJustPressed[hand] = false;
	gTrackedDetonatorWaitForRelease[hand] = true;
}

bool
IsManualReloadWeaponType(int weaponType)
{
	return VrWeaponReload::IsManualReloadWeapon(weaponType, FindPlayerVehicle() != nil);
}

void
SetManualReloadWeaponState(int weaponHand, int slot, int weaponType,
	bool available, bool fromEmpty)
{
	if(weaponHand < 0 || weaponHand >= VR_HAND_COUNT)
		return;
	ManualReloadState &reload = gManualReloadState[weaponHand];
	available = available && ManualReloadAvailable() &&
		IsManualReloadWeaponType(weaponType) &&
		slot > WEAPONSLOT_UNARMED && slot < TOTAL_WEAPON_SLOTS &&
		gHeldSlot[weaponHand] == slot;
	if(!available){
		ResetManualReloadState(reload);
		return;
	}
	if(!reload.active || reload.slot != slot ||
	   reload.weaponType != weaponType){
		ResetManualReloadState(reload);
		reload.active = true;
		reload.startedFromEmpty = fromEmpty;
		reload.weaponHand = weaponHand;
		reload.slot = slot;
		reload.weaponType = weaponType;
	}else if(fromEmpty && !reload.awaitingActionCycle){
		reload.startedFromEmpty = true;
	}
}
bool ShouldUseManualReload() { return ManualReloadAvailable(); }
bool
ConsumeManualReloadRequest(int weaponHand, int slot, int weaponType)
{
	if(weaponHand < 0 || weaponHand >= VR_HAND_COUNT)
		return false;
	ManualReloadState &reload = gManualReloadState[weaponHand];
	const bool requested = reload.active && reload.requested &&
		reload.weaponHand == weaponHand && reload.slot == slot &&
		reload.weaponType == weaponType &&
		gHeldSlot[weaponHand] == slot;
	if(requested)
		ResetManualReloadState(reload);
	return requested;
}
bool
GetManualReloadMagazineMatrix(int weaponHand, CMatrix *matrix,
	int *weaponType, bool *held)
{
	if(!matrix || weaponHand < 0 || weaponHand >= VR_HAND_COUNT)
		return false;
	ManualReloadState &reload = gManualReloadState[weaponHand];
	if(!reload.active || reload.requested || reload.awaitingActionCycle ||
	   !ManualReloadAvailable())
		return false;
	const bool magazineHeld = reload.magazineHand >= 0;
	const bool ready = magazineHeld ?
		BuildManualReloadHeldMatrix(reload.magazineHand, matrix) :
		BuildManualReloadSpotMatrix(reload.slot, matrix, weaponHand);
	if(!ready)
		return false;
	if(weaponType)
		*weaponType = reload.weaponType;
	if(held)
		*held = magazineHeld;
	return true;
}
bool
GetManualReloadActionHandlePosition(int weaponHand, CVector *position, bool *grabbed)
{
	if(!position || weaponHand < 0 || weaponHand >= VR_HAND_COUNT)
		return false;
	const ManualReloadState &reload = gManualReloadState[weaponHand];
	if(!reload.active || reload.requested || !reload.awaitingActionCycle ||
	   !ManualReloadAvailable())
		return false;
	if(!BuildManualReloadActionHandlePosition(weaponHand, reload.weaponType, position))
		return false;
	if(grabbed)
		*grabbed = reload.actionHand >= 0;
	return true;
}
bool
IsManualReloadHandActive(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT && IsMagazineHandInUse(hand);
}

void
SetWeaponHolsterMask(uint32 mask)
{
	gWeaponHolsterMask = mask;
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		if(gHeldSlot[hand] >= 0 &&
		   (mask & (1u << gHeldSlot[hand])) == 0){
			ClearSupportForHand(hand);
			gHeldSlot[hand] = -1;
			gWeaponRenderSlot[hand] = -1;
		}
		if(gDropped[hand].slot >= 0 &&
		   (mask & (1u << gDropped[hand].slot)) == 0)
			gDropped[hand] = DroppedWeapon();
	}
}

bool
ConsumeWeaponHolsterSelection(int hand, int *slot)
{
	if(!slot || hand < 0 || hand >= VR_HAND_COUNT)
		return false;
	*slot = gHolsterSelection[hand];
	gHolsterSelection[hand] = -1;
	return *slot >= 0;
}

bool
GetWeaponHolsterMatrix(int slot, CMatrix *matrix, int copy)
{
	// Rendering only: input and returns use BuildHolsterMatrix directly so
	// hidden weapons remain grabbable at their assigned body points.
	LoadSettings();
	if(!gHolsteredWeaponsVisible || VrBodyIK::VehicleTransitionActive() ||
	   IsQuestTrainPassenger() || !AreTrackedHandsEnabled() ||
	   (FindPlayerVehicle() && !IsImmersiveDrivingActive()) ||
	   (gWeaponHolsterMask & (1u << slot)) == 0)
		return false;
	if(copy < 0) copy = 1;
	if(CopyInUse(slot, copy)) return false;
	return BuildHolsterMatrix(slot, matrix, copy);
}

bool IsPhysicalGunType(int weaponType) { return IsPhysicalGun(weaponType); }
bool IsPhysicalMeleeType(int weaponType) { return IsPhysicalMelee(weaponType); }
bool IsPhysicalThrowableType(int weaponType) { return IsPhysicalThrowable(weaponType); }
bool IsPhysicalWeaponType(int weaponType) { return IsPhysicalGun(weaponType) || IsPhysicalMelee(weaponType) || IsPhysicalThrowable(weaponType) || weaponType == WEAPONTYPE_DETONATOR; }
bool IsPhysicalWeaponInteractionActive() { return AreTrackedHandsEnabled() && IsGameplayAvailable() && !FindPlayerVehicle(); }
bool IsQuestFirstPersonOnFoot() { return gVrFirstPersonActive && !FindPlayerVehicle(); }
bool IsTrackedWeaponHeld(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT &&
		gHeldSlot[hand] >= 0 &&
		(!FindPlayerVehicle() || IsImmersiveDrivingActive());
}
int GetHeldWeaponCopy(int hand) { return hand >= 0 && hand < VR_HAND_COUNT ? gHeldCopy[hand] : 1; }
int GetHeldWeaponSlot(int hand) { return hand >= 0 && hand < VR_HAND_COUNT ? gHeldSlot[hand] : -1; }

void
ApplyBakedLeftWeaponPositionToMatrix(int hand, CMatrix *matrix)
{
	LoadSettings();
	ApplyBakedLeftWeaponPosition(hand, matrix);
}

bool IsRunWithoutLimitsEnabled()
{
	LoadSettings();
	return gRunWithoutLimits;
}

void SetRunWithoutLimitsEnabled(bool enabled)
{
	LoadSettings();
	gRunWithoutLimits = enabled;
	WritePrivateProfileStringA("VR", "RunWithoutLimits",
		enabled ? "1" : "0", kSettingsPath);
}

bool
IsQuestDrivingHandUnavailable(int hand)
{
	return hand < 0 || hand >= VR_HAND_COUNT ||
		gHeldSlot[hand] >= 0 || IsSupportHand(hand) ||
		IsAuxiliaryHandReserved(hand);
}

void
RestrictQuestVehicleWeaponsToSidearms()
{
	if(NetGameSession::IsLocalPlayerPassenger())
		return;
	CPlayerPed *player = FindPlayerPed();
	if(!player)
		return;
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		const int slot = gHeldSlot[hand];
		const int weaponType =
			slot >= 0 ? GetVrWeaponTypeForSlot(slot) : -1;
		if(slot >= 0 && !IsImmersiveVehicleSidearm(weaponType)){
			ClearSupportForHand(hand);
			gHeldSlot[hand] = -1;
			gHolsterSelection[hand] = -1;
			gWeaponRenderSlot[hand] = -1;
			gWeaponContactSlot[hand] = -1;
			gDropped[hand] = DroppedWeapon();
		}
	}
	uint32 mask = 0;
	for(int slot = WEAPONSLOT_HANDGUN;
	    slot <= WEAPONSLOT_SUBMACHINEGUN; slot++){
		if(player->HasWeaponSlot(slot) &&
		   IsImmersiveVehicleSidearm(GetVrWeaponTypeForSlot(slot)))
			mask |= 1u << slot;
	}
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		if(gHeldSlot[hand] >= 0 && !DualWieldSlot(gHeldSlot[hand]))
			mask &= ~(1u << gHeldSlot[hand]);
		if(gDropped[hand].slot >= 0 && !DualWieldSlot(gDropped[hand].slot))
			mask &= ~(1u << gDropped[hand].slot);
	}
	gWeaponHolsterMask = mask;
}

void
ReleaseTrackedWeaponAfterUse(int hand, int slot)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || gHeldSlot[hand] != slot)
		return;
	ClearSupportForHand(hand);
	gHeldSlot[hand] = -1;
	gHolsterSelection[hand] = -1;
	gWeaponRenderSlot[hand] = -1;
	gWeaponContactSlot[hand] = -1;
	gGripLatched[hand] = true;
}

void
SetTrackedWeaponRenderMatrix(int hand, int slot, int weaponType,
	const CMatrix *matrix, const CMatrix *contactMatrix)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || !matrix)
		return;
	gWeaponRenderMatrix[hand] = *matrix;
	gWeaponRenderSlot[hand] = slot;
	if(contactMatrix){
		gWeaponContactMatrix[hand] = *contactMatrix;
		gWeaponContactSlot[hand] = slot;
		gWeaponContactType[hand] = weaponType;
		gWeaponContactFrame[hand] = CTimer::GetFrameCounter();
	}
}

bool
GetTrackedWeaponContactMatrix(int hand, CMatrix *matrix, int *weaponTypeOut)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT || !gPoseValid[hand])
		return false;
	const int slot = gHeldSlot[hand];
	if(slot < 0)
		return false;
	const int weaponType = GetVrWeaponTypeForSlot(slot);
	if(weaponType <= WEAPONTYPE_UNARMED)
		return false;
	const uint32 frame = CTimer::GetFrameCounter();
	if(gWeaponContactSlot[hand] == slot &&
	   gWeaponContactType[hand] == weaponType &&
	   frame - gWeaponContactFrame[hand] <= 2U){
		*matrix = gWeaponContactMatrix[hand];
		if(weaponTypeOut) *weaponTypeOut = weaponType;
		return true;
	}
	const WeaponCalibration *calibration = GetCalibration(hand, weaponType);
	if(!calibration)
		return false;
	CMatrix built;
	if(!BuildWeaponModelMatrix(hand, *calibration, &built))
		return false;
	if(!VrBodyIK::WeaponOwnershipActive()){
		CVector pivot, axis;
		float angle;
		if(BuildTwoHandRotation(hand, weaponType, &pivot, &axis, &angle)){
			built.GetRight() = RotateAroundAxis(built.GetRight(), axis, angle);
			built.GetUp() = RotateAroundAxis(built.GetUp(), axis, angle);
			built.GetForward() = RotateAroundAxis(built.GetForward(), axis, angle);
			built.GetPosition() = pivot + RotateAroundAxis(built.GetPosition() - pivot, axis, angle);
		}
	}
	*matrix = built;
	if(weaponTypeOut) *weaponTypeOut = weaponType;
	return true;
}

int GetDroppedWeaponSlot(int hand) { return hand >= 0 && hand < VR_HAND_COUNT ? gDropped[hand].slot : -1; }

bool
GetDroppedWeaponMatrix(int slot, CMatrix *matrix, int copy)
{
	for(int hand = 0; hand < VR_HAND_COUNT; hand++)
		if(gDropped[hand].slot == slot &&
		   (copy < 0 || !DualWieldSlot(slot) || gDropped[hand].copy == copy)){
			if(BuildDroppedMatrix(hand, matrix))
				return true;
			gDropped[hand] = DroppedWeapon();
		}
	return false;
}

void GetTrackedWeaponOffset(float *x, float *y, float *z) { GetTrackedWeaponOffsetForType(1, GetVrWeaponTypeForSlot(Max(gHeldSlot[1], 0)), x, y, z); }
void GetTrackedWeaponRotation(float *x, float *y, float *z) { GetTrackedWeaponRotationForType(1, GetVrWeaponTypeForSlot(Max(gHeldSlot[1], 0)), x, y, z); }

void
GetTrackedWeaponOffsetForType(int hand, int weaponType,
	float *x, float *y, float *z)
{
	WeaponCalibration *calibration = GetCalibration(hand, weaponType);
	const float recoilBack = (hand >= 0 && hand < VR_HAND_COUNT && gHeldSlot[hand] >= 0) ?
		gRecoilSpring[hand].backMeters : 0.0f;
	if(x) *x = calibration ? (float)calibration->offsetX/200.0f : 0.0f;
	if(y) *y = (calibration ? (float)calibration->offsetY/200.0f : 0.0f) - recoilBack;
	if(z) *z = calibration ? (float)calibration->offsetZ/200.0f : 0.0f;
}

void
GetTrackedWeaponRotationForType(int hand, int weaponType,
	float *x, float *y, float *z)
{
	WeaponCalibration *calibration = GetCalibration(hand, weaponType);
	const float recoilPitchDeg = (hand >= 0 && hand < VR_HAND_COUNT && gHeldSlot[hand] >= 0) ?
		RADTODEG(gRecoilSpring[hand].pitchRad) : 0.0f;
	if(x) *x = calibration ? (float)calibration->rotationX/WEAPON_VALUE_SCALE : 0.0f;
	if(y) *y = (calibration ? (float)calibration->rotationY/WEAPON_VALUE_SCALE : 0.0f) - recoilPitchDeg;
	if(z) *z = calibration ? (float)calibration->rotationZ/WEAPON_VALUE_SCALE : 0.0f;
}

bool
ApplyTrackedWeaponTwoHandTransform(int hand, int weaponType,
	CMatrix *matrix)
{
	if(VrBodyIK::WeaponOwnershipActive())
		return false;
	if(!matrix)
		return false;
	CVector pivot, axis;
	float angle;
	if(!BuildTwoHandRotation(hand, weaponType, &pivot, &axis, &angle))
		return false;
	matrix->GetRight() =
		RotateAroundAxis(matrix->GetRight(), axis, angle);
	matrix->GetUp() =
		RotateAroundAxis(matrix->GetUp(), axis, angle);
	matrix->GetForward() =
		RotateAroundAxis(matrix->GetForward(), axis, angle);
	matrix->GetPosition() = pivot+
		RotateAroundAxis(matrix->GetPosition()-pivot, axis, angle);
	return true;
}

bool
GetTrackedWeaponSupportAnchor(int hand, int weaponType,
	CVector *position, bool *engaged)
{
	if(!position || hand < 0 || hand >= VR_HAND_COUNT ||
	   gHeldSlot[hand] < 0)
		return false;
	CVector pivot, expected;
	if(!BuildSupportVector(hand, weaponType, &pivot, &expected))
		return false;
	const int support = gSupportHand[hand] >= 0 ?
		gSupportHand[hand] : 1-hand;
	if(gSupportHand[hand] < 0){
		if(!gPoseValid[support] || gHeldSlot[support] >= 0 ||
		   (gGripMatrix[support].GetPosition()-
		    (pivot+expected)).Magnitude() > 0.45f)
			return false;
	}else{
		CVector axis;
		float angle;
		if(BuildTwoHandRotation(hand, weaponType, &pivot, &axis, &angle))
			expected = RotateAroundAxis(expected, axis, angle);
	}
	*position = pivot+expected;
	if(engaged)
		*engaged = gSupportHand[hand] == support;
	return true;
}

bool
GetTrackedWeaponAim(int hand, int weaponType, CVector *source,
	CVector *direction)
{
	if(!BuildAim(hand, weaponType, source, direction))
		return false;
	if(IsTwoHanded(weaponType) && gSupportHand[hand] < 0){
		const float amplitude =
			GetOneHandAimSwayDegrees(weaponType)*1.5f;
		if(amplitude > 0.0f){
			CVector aimUp = gAimMatrix[hand].GetUp();
			aimUp -= *direction*DotProduct(aimUp, *direction);
			if(aimUp.MagnitudeSqr() < 0.0001f)
				aimUp = CVector(0.0f, 0.0f, 1.0f);
			aimUp.Normalise();
			CVector aimRight = CrossProduct(aimUp, *direction);
			aimRight.Normalise();
			const float time = (float)(
				CTimer::GetTimeInMillisecondsNonClipped() %
				120000U)*0.001f;
			const float phase = weaponType*0.731f+hand*2.173f;
			const float yaw = DEGTORAD(amplitude*(
				0.68f*sinf(3.35f*time+phase)+
				0.32f*sinf(8.91f*time+1.73f*phase+0.4f)));
			const float pitch = DEGTORAD(0.78f*amplitude*(
				0.62f*sinf(2.87f*time+1.31f*phase+1.2f)+
				0.38f*sinf(7.43f*time+0.77f*phase)));
			CVector swayedRight =
				RotateAroundAxis(aimRight, aimUp, yaw);
			*direction =
				RotateAroundAxis(*direction, aimUp, yaw);
			*direction =
				RotateAroundAxis(*direction, swayedRight, pitch);
			direction->Normalise();
		}
	}
	const bool twoHandEngaged = IsTwoHanded(weaponType) && gSupportHand[hand] >= 0;
	const bool scoped2DOverlay =
		(gScopeHand == hand && gScopeWeaponType == WEAPONTYPE_SNIPERRIFLE &&
		 gScopeAimMode == SCOPE_AIM_2D_OVERLAY);
	if(androidgame::VrAimSmoothingEnabled() && !twoHandEngaged && scoped2DOverlay){
		const uint32 now = CTimer::GetTimeInMillisecondsNonClipped();
		const float dt = (gLastAimFilterMs[hand] != 0 && now > gLastAimFilterMs[hand]) ?
			(float)(now - gLastAimFilterMs[hand]) * 0.001f : 0.0138f;
		gLastAimFilterMs[hand] = now;
		const VrAimSmoothing::Vec3 smoothed = gAimFilter[hand].Filter(
			{ direction->x, direction->y, direction->z }, dt, 1.15f, 14.0f);
		*direction = CVector(smoothed.x, smoothed.y, smoothed.z);
		direction->Normalise();
	}else if(!twoHandEngaged && hand >= 0 && hand < VR_HAND_COUNT){
		gAimFilter[hand].Reset();
		gLastAimFilterMs[hand] = 0;
		gTwoHandFilterFrame[hand] = 0;
		gTwoHandFilterWeapon[hand] = -1;
	}
	if(gScopeHand != hand || gScopeWeaponType != weaponType)
		return true;

	// Both scope modes fire along the calibrated weapon aim.
	return true;
}

bool
GetTrackedWeaponLocalBore(int weaponType, CVector *localMuzzle,
	CVector *localDirection)
{
	if(!localMuzzle || !localDirection)
		return false;
	*localMuzzle = GetWeaponLocalMuzzle(weaponType);
	*localDirection = GetWeaponLocalBarrelDirection(weaponType);
	if(localDirection->MagnitudeSqr() <= 0.0001f)
		return false;
	localDirection->Normalise();
	return true;
}

bool
GetTrackedThrowableLaunch(int hand, int weaponType, CVector *source,
	CVector *velocity)
{
	CVector direction;
	if(!IsPhysicalThrowable(weaponType) ||
	   !BuildAim(hand, weaponType, source, &direction))
		return false;
	float viewRight[3], viewUp[3], viewAt[3], viewPosition[3];
	if(rw::vulkan::getFirstPersonViewFrame(
	   viewRight, viewUp, viewAt, viewPosition)){
		const CVector anchor = VectorFromArray(viewPosition);
		CVector reach = *source-anchor;
		const float requestedDistance = reach.Magnitude();
		if(requestedDistance > 0.001f){
			reach *= 1.0f/requestedDistance;
			CColPoint point;
			CEntity *hitEntity = nil;
			CVehicle *ownVeh = FindPlayerVehicle();
			if(ownVeh == nil)
				NetGameSession::GetLocalPassengerVehicleAndSeat(&ownVeh, nullptr);
			bool ownVehRemoved = false;
			if(ownVeh != nil && ownVeh->m_entryInfoList.first != nil){
				ownVeh->Remove();
				ownVehRemoved = true;
			}
			CEntity *savedIgnoreEntity = CWorld::pIgnoreEntity;
			CWorld::pIgnoreEntity = FindPlayerPed();
			const bool hit = CWorld::ProcessLineOfSight(anchor, *source,
				point, hitEntity, true, true, true, true, true, false,
				false);
			CWorld::pIgnoreEntity = savedIgnoreEntity;
			if(ownVehRemoved)
				ownVeh->Add();
			if(hit){
				const float safeDistance = Max(0.0f,
					(point.point-anchor).Magnitude()-0.08f);
				*source = anchor+reach*safeDistance;
			}
		}
	}
	direction.Normalise();
	const CVector handVel = (hand >= 0 && hand < VR_HAND_COUNT) ?
		gHandVelocity[hand] : CVector(0.0f, 0.0f, 0.0f);
	const VrAimSmoothing::Vec3 launched = VrAimSmoothing::ComputeThrowLaunchVelocity(
		{ direction.x, direction.y, direction.z },
		{ handVel.x, handVel.y, handVel.z }, 0.46f);
	*velocity = CVector(launched.x, launched.y, launched.z);
	return true;
}

void SetTrackedThrowablePreviewActive(int hand, bool active) { if(hand >= 0 && hand < VR_HAND_COUNT) gThrowablePreview[hand] = active; }
bool IsTrackedThrowablePreviewActive(int hand)
{
	return hand >= 0 && hand < VR_HAND_COUNT &&
		gThrowablePreview[hand] && gTriggerPressed[hand];
}

static int32 gFireIgnorePaxVehRef = -1;
static bool gFireIgnorePaxRemoved = false;
static bool gFireIgnorePaxBulletProof = false;
static bool gFireIgnorePaxCanBeDamaged = true;

static void
RestorePassengerFireVehicleCollision()
{
	if(gFireIgnorePaxVehRef < 0)
		return;
	if(CVehiclePool *vPool = CPools::GetVehiclePool()){
		if(CVehicle *veh = vPool->GetAt(gFireIgnorePaxVehRef)){
			veh->bBulletProof = gFireIgnorePaxBulletProof;
			veh->bCanBeDamaged = gFireIgnorePaxCanBeDamaged;
			if(gFireIgnorePaxRemoved && veh->m_entryInfoList.first == nil)
				veh->Add();
		}
	}
	gFireIgnorePaxVehRef = -1;
	gFireIgnorePaxRemoved = false;
}

void
BeginTrackedWeaponFire(int hand, int weaponType, const CVector &source,
	const CVector &direction)
{
	RestorePassengerFireVehicleCollision();
	gActiveFire = true;
	gActiveFireHand = hand;
	// Differentiated weapon-class recoil envelope (light pistol/SMG vs rifle vs shotgun/sniper/launcher),
	// plus Touch Pro localized trigger kick, support-hand recoil, and visual recoil kickback spring.
	{
		const VrHapticProfiles::HapticEvent profileId =
			VrHapticProfiles::ClassifyWeaponHaptic(weaponType);
		const VrHapticProfiles::HapticPulse pulse =
			VrHapticProfiles::GetHapticPulse(profileId);
		androidgame::TriggerHapticEvent(hand, profileId, 1.0f);
		androidgame::TriggerLocalizedHapticPulse(hand, 1 /* HAPTIC_LOCATION_TRIGGER */,
			pulse.amplitude * 0.7f, pulse.frequencyHz * 1.15f, pulse.durationMs * 0.65f);
		const bool twoHanded = (hand >= 0 && hand < VR_HAND_COUNT && gSupportHand[hand] >= 0);
		if(twoHanded){
			androidgame::TriggerHapticEvent(gSupportHand[hand], profileId, 0.65f);
		}
		if(hand >= 0 && hand < VR_HAND_COUNT && IsPhysicalGun(weaponType)){
			float kickMeters = 0.014f;
			float kickPitch = 0.045f;
			if(profileId == VrHapticProfiles::HAPTIC_WEAPON_HEAVY){
				kickMeters = 0.032f;
				kickPitch = 0.115f;
			}else if(profileId == VrHapticProfiles::HAPTIC_WEAPON_MEDIUM){
				kickMeters = 0.020f;
				kickPitch = 0.068f;
			}
			gRecoilSpring[hand].Trigger(kickMeters, kickPitch, twoHanded);
		}
	}
	gActiveFireWeaponType = weaponType;
	gActiveFireSource = source;
	gActiveFireDirection = direction;
	if(IsPhysicalThrowable(weaponType)){
		gActiveThrowable = GetTrackedThrowableLaunch(hand, weaponType,
			&gActiveThrowableSource, &gActiveThrowableVelocity);
	}else
		gActiveThrowable = false;
	NetGameSession::OnLocalWeaponFired(
		hand, weaponType,
		source.x, source.y, source.z,
		direction.x, direction.y, direction.z);

	// Temporarily unlink the shooter's own vehicle (driver OR passenger) from CSector collision
	// lists and mark it immune for the synchronous duration of trackedWeapon.Fire(...) so bullets,
	// shotgun pellets, sniper, flamethrower, RPG muzzle-clear checks, and melee swings pass
	// cleanly out of the car without colliding with or exploding the vehicle from within.
	// Grenades and Molotovs are excluded so close-range thrown explosives still damage the car.
	if(!IsPhysicalThrowable(weaponType)){
		CVehicle *ownVeh = FindPlayerVehicle();
		if(ownVeh == nil)
			NetGameSession::GetLocalPassengerVehicleAndSeat(&ownVeh, nullptr);
		if(ownVeh != nil){
			gFireIgnorePaxVehRef = CPools::GetVehicleRef(ownVeh);
			gFireIgnorePaxBulletProof = ownVeh->bBulletProof;
			gFireIgnorePaxCanBeDamaged = ownVeh->bCanBeDamaged;
			ownVeh->bBulletProof = true;
			ownVeh->bCanBeDamaged = false;
			if(ownVeh->m_entryInfoList.first != nil){
				ownVeh->Remove();
				gFireIgnorePaxRemoved = true;
			}
		}
	}
}

void
EndTrackedWeaponFire()
{
	RestorePassengerFireVehicleCollision();
	gActiveFire = false;
	gActiveFireHand = -1;
	gActiveFireWeaponType = -1;
	gActiveThrowable = false;
}

void
NotifyTrackedWeaponDryFire(int hand, int weaponType)
{
	(void)weaponType;
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return;
	androidgame::TriggerHapticPulse(hand, 0.26f, 185.0f, 18.0f);
	androidgame::TriggerLocalizedHapticPulse(hand, 1 /* HAPTIC_LOCATION_TRIGGER */,
		0.55f, 220.0f, 16.0f);
}

bool
GetActiveTrackedWeaponAim(CVector *source, CVector *direction)
{
	if(!gActiveFire || !source || !direction)
		return false;
	*source = gActiveFireSource;
	*direction = gActiveFireDirection;
	return true;
}

// The aim ray of whichever tracked weapon the player is holding, in world
// space, or false when nothing is in hand. Worked out once a frame and kept:
// the threat scan asks for it from every ped that might be looking down the
// barrel, and none of them should pay for it twice.
bool
GetHeldTrackedWeaponAim(CVector *source, CVector *direction)
{
	static uint32 computedFrame = ~0u;
	static bool held;
	static CVector heldSource, heldDirection;

	const uint32 frame = CTimer::GetFrameCounter();
	if(frame != computedFrame){
		computedFrame = frame;
		held = false;
		CPlayerPed *player = FindPlayerPed();
		for(int hand = 0; player != nil && hand < 2 && !held; hand++){
			if(!IsTrackedWeaponHeld(hand))
				continue;
			const int slot = GetHeldWeaponSlot(hand);
			if(slot < 0 || slot >= TOTAL_WEAPON_SLOTS)
				continue;
			const int weaponType = GetVrWeaponTypeForSlot(slot);
			if(weaponType < 0)
				continue;
			CWeapon *weapon = &player->GetWeapon(weaponType);
			// The same list the laser draws for: something with a barrel,
			// pointed where the hand points.
			if(weapon == nil ||
			   !IsPhysicalGunType(weapon->m_eWeaponType))
				continue;
			if(!GetTrackedWeaponAim(hand, weapon->m_eWeaponType,
			   &heldSource, &heldDirection))
				continue;
			heldDirection.Normalise();
			held = true;
		}
	}
	if(!held || source == nil || direction == nil)
		return false;
	*source = heldSource;
	*direction = heldDirection;
	return true;
}

bool
GetActiveTrackedThrowableLaunch(CVector *source, CVector *velocity)
{
	if(!gActiveFire || !gActiveThrowable || !source || !velocity)
		return false;
	*source = gActiveThrowableSource;
	*velocity = gActiveThrowableVelocity;
	return true;
}

bool
GetQuestRawTrackedHandMatrix(int hand, CMatrix *matrix,
	float *grip, float *trigger)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT || !gPoseValid[hand])
		return false;
	*matrix = gGripMatrix[hand];
	if(grip) *grip = gGrip[hand];
	if(trigger) *trigger = gTrigger[hand];
	return true;
}

void
RefreshQuestTrackedHandWorldPosesForRender()
{
	if(!gVrFirstPersonActive)
		return;

	const androidgame::PadInput &input = androidgame::GetPadInput();
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		// ApplyTouchInput sampled this pose before CWorld::Process. The player
		// or vehicle can move substantially during that process, while the
		// first-person anchor is intentionally refreshed afterwards. Convert
		// the same OpenXR sample against that final anchor so the rendered
		// hands and weapons share the camera's simulation frame.
		CMatrix gripMatrix;
		if(!gPoseValid[hand] ||
		   !PoseToMatrix(input.gripPose[hand], &gripMatrix))
			continue;

		CMatrix aimMatrix;
		const bool aimValid =
			PoseToMatrix(input.aimPose[hand], &aimMatrix);
		gGripMatrix[hand] = gripMatrix;
		gAimMatrix[hand] = aimValid ? aimMatrix : gripMatrix;
	}
}

bool
GetQuestRawTrackedHandAimMatrix(int hand, CMatrix *matrix)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT || !gPoseValid[hand])
		return false;
	*matrix = gAimMatrix[hand];
	return true;
}

static bool
ApplyTwoHandVisualHandLock(int hand, CMatrix *handMatrix,
	CVector *aimOrigin, CVector *aimDirection, float *grip, float *trigger,
	bool useCurrentWeaponSocket = false, bool isBodyIkBasis = false)
{
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return false;
	int primary = -1;
	int support = -1;
	int primarySlot = -1;
	int weaponType = -1;
	for(int candidate = 0; candidate < VR_HAND_COUNT; candidate++){
		const int slot = gHeldSlot[candidate];
		const int candidateSupport = gSupportHand[candidate];
		if(slot < 0 || candidateSupport < 0 ||
		   candidateSupport >= VR_HAND_COUNT)
			continue;
		const int candidateType = GetVrWeaponTypeForSlot(slot);
		if(!IsTwoHanded(candidateType) ||
		   (hand != candidate && hand != candidateSupport))
			continue;
		primary = candidate;
		support = candidateSupport;
		primarySlot = slot;
		weaponType = candidateType;
		break;
	}
	if(primary < 0)
		return false;

	CVector pivot, axis;
	float angle;
	if(!BuildTwoHandRotation(primary, weaponType, &pivot, &axis, &angle))
		return false;
	if(hand == primary){
		if(handMatrix && angle != 0.0f){
			handMatrix->GetRight() = RotateAroundAxis(
				handMatrix->GetRight(), axis, angle);
			handMatrix->GetUp() = RotateAroundAxis(
				handMatrix->GetUp(), axis, angle);
			handMatrix->GetForward() = RotateAroundAxis(
				handMatrix->GetForward(), axis, angle);
			handMatrix->GetPosition() = pivot+RotateAroundAxis(
				handMatrix->GetPosition()-pivot, axis, angle);
		}
		if(aimOrigin && angle != 0.0f)
			*aimOrigin = pivot+RotateAroundAxis(*aimOrigin-pivot, axis, angle);
		if(aimDirection && angle != 0.0f){
			*aimDirection = RotateAroundAxis(*aimDirection, axis, angle);
			aimDirection->Normalise();
		}
		return true;
	}

	CVector rawPivot, weaponRight, weaponUp, weaponForward, expected;
	if(hand != support || !BuildSupportVector(primary, weaponType,
	   &rawPivot, &expected, &weaponRight, &weaponUp, &weaponForward))
		return false;
	// On the normal floating-hand path, rotate the support target by the
	// same delta used for the primary weapon hand. Body IK has a second pass
	// after solving the primary wrist; in that pass BuildSupportVector already
	// describes the current rendered gun, so rotating this socket again would
	// move the skinned hand away from the actual gun grip.
	if(angle != 0.0f && !useCurrentWeaponSocket){
		expected = RotateAroundAxis(expected, axis, angle);
		weaponRight = RotateAroundAxis(weaponRight, axis, angle);
		weaponUp = RotateAroundAxis(weaponUp, axis, angle);
		weaponForward = RotateAroundAxis(weaponForward, axis, angle);
	}
	const CVector lockedSocket = pivot+expected;
	WeaponCalibration *calibration = GetCalibration(primary, weaponType);
	if(calibration &&
	   calibration->supportPoseVersion >= SUPPORT_GRIP_MODEL_BOUND_V5 &&
	   gWeaponContactSlot[primary] == primarySlot &&
	   gWeaponContactType[primary] == weaponType &&
	   gWeaponContactFrame[primary] == CTimer::GetFrameCounter()){
		CVector barrel, top;
		GetSupportModelAxes(weaponType, *calibration,
			gWeaponContactMatrix[primary], &barrel, &top);
		CVector lateral;
		if(BuildCanonicalSupportFrame(barrel, top,
		   &lateral, &top, &barrel)){
			weaponRight = barrel;
			weaponUp = lateral*-1.0f;
			weaponForward = top*-1.0f;
		}
	}
	if(weaponType == WEAPONTYPE_BASEBALLBAT){
		// Both hands grip a baseball bat cylindrically along the same shaft
		// (thumbs toward the barrel, pinkies toward the knob, knuckles aligned
		// forward). weaponRight is the bat shaft (+knob->barrel) and
		// weaponForward is the primary hand's knuckle-forward direction.
		CVector batShaft = weaponRight;
		CVector batForward = weaponForward;
		if(batShaft.MagnitudeSqr() < 0.0001f ||
		   batForward.MagnitudeSqr() < 0.0001f)
			return false;
		batShaft.Normalise();
		batForward -= batShaft*DotProduct(batForward, batShaft);
		if(batForward.MagnitudeSqr() < 0.0001f)
			return false;
		batForward.Normalise();
		CVector batRight = CrossProduct(batForward, batShaft);
		if(batRight.MagnitudeSqr() < 0.0001f)
			return false;
		batRight.Normalise();
		const float rotationX = DEGTORAD((float)(calibration ?
			calibration->supportRotationX : 0)/WEAPON_VALUE_SCALE);
		const float rotationY = DEGTORAD((float)(calibration ?
			calibration->supportRotationY : 0)/WEAPON_VALUE_SCALE);
		const float rotationZ = DEGTORAD((float)(calibration ?
			calibration->supportRotationZ : 0)/WEAPON_VALUE_SCALE);
		if(rotationX != 0.0f){
			batRight = RotateAroundAxis(batRight, batShaft, rotationX);
			batForward = RotateAroundAxis(batForward, batShaft, rotationX);
		}
		if(rotationY != 0.0f){
			batShaft = RotateAroundAxis(batShaft, batRight, rotationY);
			batForward = RotateAroundAxis(batForward, batRight, rotationY);
		}
		if(rotationZ != 0.0f){
			batShaft = RotateAroundAxis(batShaft, batForward, rotationZ);
			batRight = RotateAroundAxis(batRight, batForward, rotationZ);
		}
		batForward.Normalise();
		batShaft -= batForward*DotProduct(batShaft, batForward);
		if(batShaft.MagnitudeSqr() < 0.0001f)
			return false;
		batShaft.Normalise();
		batRight = CrossProduct(batForward, batShaft);
		batRight.Normalise();
		if(handMatrix){
			if(isBodyIkBasis){
				// VrBodyIK presentation basis matches GetFloatingHandPresentationPose:
				// Right = shaft/thumb-up, Up = world-right (RenderVrTrackedHand flips
				// Up for left hand), Forward = wrist->knuckles.
				handMatrix->GetRight() = batShaft;
				handMatrix->GetUp() = batRight;
				handMatrix->GetForward() = batForward;
			}else{
				// Floating-hand grip matrix convention unpacked by RenderVrTrackedHand:
				// up = GetRight() * (hand==1 ? +1 : -1), forward = aimDirection = GetUp(),
				// right = Cross(up, forward) aligned with GetForward().
				handMatrix->GetRight() = batRight;
				handMatrix->GetUp() = batForward;
				handMatrix->GetForward() = batShaft;
			}
			handMatrix->GetPosition() = lockedSocket;
		}
		if(aimOrigin)
			*aimOrigin = lockedSocket;
		if(aimDirection)
			*aimDirection = batForward;
		if(grip)
			*grip = 1.0f;
		if(trigger)
			*trigger = 1.0f;
		return true;
	}
	if(!BuildCanonicalSupportFrame(weaponForward, weaponUp,
	   &weaponRight, &weaponUp, &weaponForward))
		return false;
	const int gripType = calibration ? calibration->supportGripType :
		SUPPORT_GRIP_MAGAZINE;
	const float palmSign = support == 0 ? -1.0f : 1.0f;
	CVector encodedPalmAxis = gripType == SUPPORT_GRIP_FROM_BELOW ?
		weaponUp*(-palmSign) : weaponRight;
	encodedPalmAxis.Normalise();
	CVector handUp = encodedPalmAxis*palmSign;
	CVector handForward = weaponForward;
	handForward.Normalise();
	CVector handRight = CrossProduct(handUp, handForward);
	if(handRight.MagnitudeSqr() < 0.0001f)
		return false;
	handRight.Normalise();
	const float rotationX = DEGTORAD((float)(calibration ?
		calibration->supportRotationX : 0)/WEAPON_VALUE_SCALE);
	const float rotationY = DEGTORAD((float)(calibration ?
		calibration->supportRotationY : 0)/WEAPON_VALUE_SCALE);
	const float rotationZ = DEGTORAD((float)(calibration ?
		calibration->supportRotationZ : 0)/WEAPON_VALUE_SCALE);
	if(rotationX != 0.0f){
		handUp = RotateAroundAxis(handUp, handRight, rotationX);
		handForward = RotateAroundAxis(handForward, handRight, rotationX);
	}
	if(rotationY != 0.0f){
		handRight = RotateAroundAxis(handRight, handUp, rotationY);
		handForward = RotateAroundAxis(handForward, handUp, rotationY);
	}
	if(rotationZ != 0.0f){
		handRight = RotateAroundAxis(handRight, handForward, rotationZ);
		handUp = RotateAroundAxis(handUp, handForward, rotationZ);
	}
	handForward.Normalise();
	handUp -= handForward*DotProduct(handUp, handForward);
	if(handUp.MagnitudeSqr() < 0.0001f)
		return false;
	handUp.Normalise();
	handRight = CrossProduct(handUp, handForward);
	handRight.Normalise();
	// The UltimateXR LEFT mesh was canonicalised during conversion and needs
	// this one visual roll; RIGHT is already in the authored support basis.
	if(support == 0){
		handUp *= -1.0f;
		handRight *= -1.0f;
	}
	encodedPalmAxis = handUp*palmSign;
	if(handMatrix){
		handMatrix->GetRight() = encodedPalmAxis;
		handMatrix->GetUp() = handForward;
		handMatrix->GetForward() = handRight*(support == 0 ? -1.0f : 1.0f);
		handMatrix->GetPosition() = lockedSocket;
	}
	if(aimOrigin)
		*aimOrigin = lockedSocket;
	if(aimDirection)
		*aimDirection = handForward;
	if(grip)
		*grip = (weaponType == WEAPONTYPE_BASEBALLBAT || gripType != SUPPORT_GRIP_FROM_BELOW) ? 1.0f : 0.55f;
	if(trigger)
		*trigger = (weaponType == WEAPONTYPE_BASEBALLBAT || gripType != SUPPORT_GRIP_FROM_BELOW) ? 1.0f : 0.65f;
	return true;
}

bool
ApplyTrackedWeaponSupportHandLock(int hand, CMatrix *handMatrix,
	bool useCurrentWeaponSocket)
{
	if(!handMatrix || hand < 0 || hand >= VR_HAND_COUNT)
		return false;

	// A two-handed weapon is one rigid visual assembly around the primary
	// grip pivot. Body IK must rotate BOTH wrists from the same constraint:
	// locking only the support wrist lets it sweep around the socket while the
	// weapon stays aligned to the unrotated primary wrist. The primary branch
	// rotates its basis about the same pivot, which carries the attached gun's
	// front toward the support controller; the support branch places the offhand
	// on the correspondingly rotated grip socket.
	bool weaponHandActive = false;
	for(int candidate = 0; candidate < VR_HAND_COUNT; candidate++){
		const int slot = gHeldSlot[candidate];
		const int support = gSupportHand[candidate];
		if(slot < 0 || (candidate != hand && support != hand) ||
		   support < 0 || support >= VR_HAND_COUNT || support == candidate)
			continue;
		const int weaponType = GetVrWeaponTypeForSlot(slot);
		if(IsTwoHanded(weaponType)){
			weaponHandActive = true;
			break;
		}
	}
	if(!weaponHandActive)
		return false;

	return ApplyTwoHandVisualHandLock(
		hand, handMatrix, nil, nil, nil, nil,
		useCurrentWeaponSocket, true);
}

bool
GetCarWheelHandVisualBasis(int hand, CVector *right, CVector *up,
	CVector *forward)
{
	if(hand != 0 || !right || !up || !forward || !IsImmersiveCarDrivingActive() ||
	   !IsImmersiveSteeringHandleGrabbed(hand))
		return false;
	// The rim is a position/steering constraint, not a controller quaternion.
	// Use the same authored mesh conversion as the free tracked hand. The
	// converted assets rely on its handedness signs; imposing an orthonormal
	// wheel basis here turns the left mesh into the wrong anatomical hand.
	CVector unusedPosition, trackedRight, trackedUp, trackedForward;
	if(!BuildLegacyTrackedWeaponHandBasis(
	   hand, &unusedPosition, &trackedRight, &trackedUp, &trackedForward))
		return false;
	*right = trackedRight;
	*up = trackedUp;
	*forward = trackedForward;
	return true;
}

bool
GetTrackedHandMatrix(int hand, CMatrix *matrix, float *grip, float *trigger)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT || !gPoseValid[hand])
		return false;
	if(IsImmersiveCarDrivingActive() &&
	   IsImmersiveSteeringHandleGrabbed(hand) &&
	   GetImmersiveSteeringHandleMatrix(hand, matrix)){
		// The interaction anchor remains exactly on the authoritative rim. Move
		// only the rendered palm a little outward, then close every finger around
		// the rim; the marker, radius and steering maths are deliberately unchanged.
		const float side = hand == 0 ? -1.0f : 1.0f;
		matrix->GetPosition() += matrix->GetRight()*(side*0.025f);
		const float wheelGrip = Max(gGrip[hand], 0.90f);
		if(grip) *grip = wheelGrip;
		if(trigger) *trigger = Max(gTrigger[hand], wheelGrip);
		return true;
	}
	if(IsImmersiveSteeringHandleGrabbed(hand) &&
	   GetImmersiveSteeringHandleMatrix(hand, matrix)){
		if(grip) *grip = gGrip[hand];
		if(trigger) *trigger = gTrigger[hand];
		return true;
	}
	return GetQuestRawTrackedHandMatrix(hand, matrix, grip, trigger);
}

static void
ApplyBikeVisualGripAlignment(int hand, CMatrix *matrix)
{
	if(!matrix || hand < 0 || hand >= VR_HAND_COUNT)
		return;
	// The calibrated socket axis runs along the cylindrical handlebar grip, but
	// the rendered fingers must wrap across it. Convert only the visual wrist;
	// interaction sockets, steering and saved calibration remain authoritative.
	const float angle = DEGTORAD(-90.0f);
	matrix->GetForward() = RotateAroundAxis(matrix->GetForward(),
		matrix->GetRight(), angle);
	matrix->GetUp() = RotateAroundAxis(matrix->GetUp(),
		matrix->GetRight(), angle);
	matrix->GetForward().Normalise();
	matrix->GetUp().Normalise();
	// A round grip has no intrinsic forward hemisphere. Resolve that ambiguity
	// deterministically against the bike so tiny pose noise cannot flip the hand
	// by 180 degrees from one frame to the next.
	CVehicle *vehicle = FindPlayerVehicle();
	if(vehicle && vehicle->IsBike() &&
	   DotProduct(matrix->GetForward(), vehicle->GetForward()) < 0.0f){
		matrix->GetForward() *= -1.0f;
		matrix->GetUp() *= -1.0f;
	}
}

static bool
BuildTrackedHandMatrixUnclamped(int hand, CMatrix *matrix, float *grip, float *trigger)
{
	if(!GetTrackedHandMatrix(hand, matrix, grip, trigger))
		return false;
	if(IsImmersiveBikeHandleGrabbed(hand))
		ApplyBikeVisualGripAlignment(hand, matrix);
	ApplyTwoHandVisualHandLock(hand, matrix, nil, nil, grip, trigger);
	// Last, over whatever produced the pose: the rendered hand only, never
	// the anchor the wheel maths and the grab test run against.
	ApplyQuestWheelHandPullBack(hand, matrix);
	if(QuestPda::IsHeldInHand(hand)){
		if(grip) *grip = 0.78f;
		if(trigger) *trigger = 0.55f;
	}else if(QuestPda::IsPointingHand(hand) || QuestRadio::IsPointingHand(hand)){
		if(grip) *grip = 1.0f;
		if(trigger) *trigger = 0.0f;
	}
	return true;
}

static bool
ComputeIndexTipFromMatrix(int hand, const CMatrix &matrix, float grip, float trigger, CVector *tip, bool useIkWrist = true)
{
	if(!tip || hand < 0 || hand >= VR_HAND_COUNT) return false;
	// Match RenderVrTrackedHand's basis and optional body-IK wrist exactly.
	CVector up = matrix.GetRight() * (hand == 1 ? 1.f : -1.f), origin, forward;
	if(!GetTrackedVisualHandAimRay(hand, &origin, &forward)) forward = matrix.GetUp();
	if(forward.MagnitudeSqr() < .0001f) return false;
	forward.Normalise(); up -= forward * DotProduct(up, forward);
	if(up.MagnitudeSqr() < .0001f) up = matrix.GetRight() * (hand == 1 ? 1.f : -1.f);
	up.Normalise(); CVector right = CrossProduct(up, forward); right.Normalise();
	if(DotProduct(right, matrix.GetForward()) < 0) right *= -1.f;
	CVector position = matrix.GetPosition();
	if(useIkWrist && VrBodyIK::WeaponOwnershipActive() &&
	   VrBodyIK::GetRigidWeaponHandBasis(hand, &position, &right, &up, &forward) && hand == 0) up *= -1.f;
	return VRHandModel::IndexTip(hand, position, right, up, forward, grip, trigger, tip);
}

bool
GetTrackedVisualHandMatrix(int hand, CMatrix *matrix, float *grip,
	float *trigger)
{
	float g = 0.0f, t = 0.0f;
	if(!BuildTrackedHandMatrixUnclamped(hand, matrix, &g, &t))
		return false;
	if(grip) *grip = g;
	if(trigger) *trigger = t;
	CVector rawTip;
	if(AreTrackedHandsEnabled() &&
	   !IsTrackedWeaponHeld(hand) && !IsTrackedDetonatorActive(hand) &&
	   !IsImmersiveSteeringHandleGrabbed(hand) && !IsImmersiveBikeHandleGrabbed(hand) &&
	   ComputeIndexTipFromMatrix(hand, *matrix, g, t, &rawTip, false)){
		QuestPda::ApplyFingerCollision(hand, matrix->GetPosition(), rawTip);
	}
	return true;
}

bool
GetTrackedHandAimRay(int hand, CVector *origin, CVector *direction)
{
	if(!origin || !direction || hand < 0 ||
	   hand >= VR_HAND_COUNT || !gPoseValid[hand])
		return false;
	CMatrix handle;
	if(IsImmersiveSteeringHandleGrabbed(hand) &&
	   GetImmersiveSteeringHandleMatrix(hand, &handle)){
		*origin = handle.GetPosition();
		*direction = handle.GetForward();
		direction->Normalise();
		return true;
	}
	*origin = gAimMatrix[hand].GetPosition();
	*direction = gAimMatrix[hand].GetForward();
	direction->Normalise();
	return true;
}

bool
GetTrackedRawIndexTip(int hand, CVector *tip)
{
	if(!tip || hand<0 || hand>=VR_HAND_COUNT || !AreTrackedHandsEnabled() || !gPoseValid[hand] ||
	   IsTrackedWeaponHeld(hand) || IsTrackedDetonatorActive(hand) ||
	   IsImmersiveSteeringHandleGrabbed(hand) || IsImmersiveBikeHandleGrabbed(hand)) return false;
	CMatrix matrix; float grip=0,trigger=0;
	if(!BuildTrackedHandMatrixUnclamped(hand,&matrix,&grip,&trigger)) return false;
	return ComputeIndexTipFromMatrix(hand, matrix, grip, trigger, tip, false);
}

bool
GetTrackedIndexTip(int hand, CVector *tip)
{
    if(!tip || hand<0 || hand>=VR_HAND_COUNT || !AreTrackedHandsEnabled() || !gPoseValid[hand] ||
       IsTrackedWeaponHeld(hand) || IsTrackedDetonatorActive(hand) ||
       IsImmersiveSteeringHandleGrabbed(hand) || IsImmersiveBikeHandleGrabbed(hand)) return false;
    CMatrix matrix; float grip=0,trigger=0;
    if(!GetTrackedVisualHandMatrix(hand,&matrix,&grip,&trigger)) return false;
    return ComputeIndexTipFromMatrix(hand, matrix, grip, trigger, tip);
}

bool
GetQuestHolsterBodyFrame(CVector *origin, CVector *right, CVector *up, CVector *forward)
{
	return GetBodyFrame(origin, right, up, forward);
}

bool
IsHandNearHeldWeaponSupportOrBody(int hand)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || !gPoseValid[hand])
		return false;
	const int other = 1 - hand;
	const int slot = gHeldSlot[other];
	if(slot < 0)
		return false;
	const CVector handPos = gGripMatrix[hand].GetPosition();
	const int weaponType = GetVrWeaponTypeForSlot(slot);
	if(IsTwoHanded(weaponType)){
		CVector pivot, expected;
		if(BuildSupportVector(other, weaponType, &pivot, &expected) &&
		   (handPos - (pivot + expected)).Magnitude() <= 0.22f)
			return true;
	}
	const CVector gunPos =
		gWeaponRenderSlot[other] == slot ?
		gWeaponRenderMatrix[other].GetPosition() :
		gGripMatrix[other].GetPosition();
	return (handPos - gunPos).Magnitude() <= 0.22f;
}

bool
GetTrackedVisualHandAimRay(int hand, CVector *origin, CVector *direction)
{
	if(!origin || !direction)
		return false;
	if(IsImmersiveBikeHandleGrabbed(hand)){
		CMatrix visualHandle;
		if(GetImmersiveSteeringHandleMatrix(hand, &visualHandle)){
			ApplyBikeVisualGripAlignment(hand, &visualHandle);
			*origin = visualHandle.GetPosition();
			*direction = visualHandle.GetForward();
			direction->Normalise();
			return true;
		}
	}
	if(!GetTrackedHandAimRay(hand, origin, direction))
		return false;
	ApplyTwoHandVisualHandLock(hand, nil, origin, direction, nil, nil);
	return true;
}

bool ConsumePhysicalMeleeStrike(int hand, int *slot, int *weaponType,
	CVector *sweepStart, CVector *sweepEnd, float *speed,
	CVector *rootStart, CVector *rootEnd, float *impactScale)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || !slot || !weaponType ||
	   !sweepStart || !sweepEnd || !gMeleeStrike[hand].pending)
		return false;
	MeleeStrike &strike = gMeleeStrike[hand];
	if(NetGameSession::IsLocalPlayerPassenger() ||
	   CTimer::GetFrameCounter()-strike.frame > 1U){
		strike.pending = false;
		return false;
	}
	*slot = strike.slot;
	*weaponType = strike.weaponType;
	*sweepStart = strike.tipStart;
	*sweepEnd = strike.tipEnd;
	if(rootStart) *rootStart = strike.rootStart;
	if(rootEnd) *rootEnd = strike.rootEnd;
	if(speed) *speed = strike.speed;
	if(impactScale) *impactScale = strike.impactScale;
	strike.pending = false;
	return true;
}

void
ResolvePhysicalMeleeStrike(int hand, bool contact)
{
	if(!contact || hand < 0 || hand >= VR_HAND_COUNT)
		return;
	// A miss leaves the swing live so its continuation segments can still
	// reach the target; a real contact latches until the hand slows down.
	gMeleeMotion[hand].armed = false;
	gMeleeMotion[hand].strikeInProgress = false;
	gMeleeMotion[hand].swingTravel = 0.0f;
	gMeleeMotion[hand].strikeContinueUntil = 0;
	gMeleeMotion[hand].lastStrikeTime =
		CTimer::GetTimeInMillisecondsNonClipped();
	gMeleeMotion[hand].calmSince = 0;
	androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_WEAPON_MEDIUM, 0.95f);
}

void
ResolvePhysicalMeleeWorldStrike(int hand, float speed,
	const CVector &impactPoint, const CVector &impactNormal)
{
	if(hand < 0 || hand >= VR_HAND_COUNT)
		return;
	gMeleeMotion[hand].armed = false;
	gMeleeMotion[hand].strikeInProgress = false;
	gMeleeMotion[hand].swingTravel = 0.0f;
	gMeleeMotion[hand].strikeContinueUntil = 0;
	gMeleeMotion[hand].lastStrikeTime = CTimer::GetTimeInMillisecondsNonClipped();
	gMeleeMotion[hand].calmSince = 0;
	const float scale = VrWorldInteraction::ComputeMeleeSurfaceHapticScale(speed);
	androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_VEHICLE_IMPACT, scale);
	if(gSupportHand[hand] >= 0)
		androidgame::TriggerHapticEvent(gSupportHand[hand], VrHapticProfiles::HAPTIC_VEHICLE_IMPACT, scale * 0.7f);
	CParticle::AddParticle(PARTICLE_SPARK_SMALL, impactPoint, impactNormal * 0.08f + CVector(0.0f, 0.0f, 0.14f));
	CParticle::AddParticle(PARTICLE_SPARK, impactPoint, impactNormal * 0.12f);
}

int
GetQuestWeaponSettingCount()
{
	return 7;
}

const char *
GetQuestWeaponSettingName(int setting)
{
	static const char *names[] = {
		"VR HANDS", "WEAPON LASER", "HOLSTER HIGHLIGHTS",
		"MANUAL RELOADING", "SCOPE AIM",
		"WEAPON GRIP LOCK", "PISTOL FIRE"
	};
	return setting >= 0 && setting < (int)ARRAY_SIZE(names) ?
		names[setting] : "UNKNOWN";
}

bool
GetQuestWeaponSetting(int setting)
{
	LoadSettings();
	switch(setting){
	case 0: return gHandsEnabled;
	case 1: return gWeaponLaser;
	case 2: return gHolsterHighlights;
	case 3: return gManualReload;
	case 4: return gScopeAimMode != SCOPE_AIM_OFF;
	case 5: return gGripLock;
	case 6: return gPistolHoldToRepeat;
	default: return false;
	}
}

void
ToggleQuestWeaponSetting(int setting)
{
	LoadSettings();
	if(setting == 4){
		CycleQuestScopeAimMode(1);
		return;
	}
	bool *value = nil;
	const char *key = nil;
	switch(setting){
	case 0: value = &gHandsEnabled; key = "VrHands"; break;
	case 1: value = &gWeaponLaser; key = "WeaponLaser"; break;
	case 2: value = &gHolsterHighlights; key = "HolsterHighlights"; break;
	case 3: value = &gManualReload; key = "ManualReloading"; break;
	case 5: value = &gGripLock; key = "WeaponGripLock"; break;
	case 6: value = &gPistolHoldToRepeat; key = "PistolHoldToRepeat"; break;
	default: return;
	}
	*value = !*value;
	WritePrivateProfileStringA("VR", key, *value ? "1" : "0",
		kSettingsPath);
	if(setting == 3 && !gManualReload)
		for(int hand = 0; hand < VR_HAND_COUNT; hand++)
			ResetManualReloadState(gManualReloadState[hand]);
}

bool
IsQuestPistolHoldToRepeatEnabled()
{
	LoadSettings();
	return gPistolHoldToRepeat;
}

int
GetQuestCalibrationWeaponType(int hand)
{
	if(hand >= 0 && hand < VR_HAND_COUNT && gHeldSlot[hand] >= 0)
		return GetVrWeaponTypeForSlot(gHeldSlot[hand]);
	for(int other = 0; other < VR_HAND_COUNT; other++)
		if(gHeldSlot[other] >= 0)
			return GetVrWeaponTypeForSlot(gHeldSlot[other]);
	CPlayerPed *player = FindPlayerPed();
	return player ? player->GetWeapon()->m_eWeaponType :
		WEAPONTYPE_UNARMED;
}

bool IsQuestDualWieldEligible(int type)
{
	return type == WEAPONTYPE_COLT45 || type == WEAPONTYPE_UZI;
}

bool IsQuestDualWieldEnabled(int type)
{
	LoadSettings();
	return type == WEAPONTYPE_COLT45 ? gDualWieldPistol :
		type == WEAPONTYPE_UZI ? gDualWieldSmg : false;
}

void ToggleQuestDualWield(int type)
{
	LoadSettings();
	if(!IsQuestDualWieldEligible(type)) return;
	bool &enabled = type == WEAPONTYPE_COLT45 ? gDualWieldPistol : gDualWieldSmg;
	enabled = !enabled;
	QuestDualWield::Reset(type);
	WritePrivateProfileStringA("VR", type == WEAPONTYPE_COLT45 ? "DualWieldPistol" : "DualWieldSmg",
		enabled ? "1" : "0", kSettingsPath);
	if(enabled) return;
	const int slot = type == WEAPONTYPE_COLT45 ? WEAPONSLOT_HANDGUN : WEAPONSLOT_SUBMACHINEGUN;
	NormalizeDualWieldHolsters();
	// Keep the native inventory copy; release any second held/dropped copy.
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		if(gHeldSlot[hand] == slot && gHeldCopy[hand] == 0){
			ClearSupportForHand(hand);
			gHeldSlot[hand] = gHolsterSelection[hand] = -1;
			gWeaponRenderSlot[hand] = gWeaponContactSlot[hand] = -1;
			gManualReloadState[hand] = ManualReloadState();
		}
		if(gDropped[hand].slot == slot && gDropped[hand].copy == 0)
			gDropped[hand] = DroppedWeapon();
	}
}


const char *
GetQuestHolsterGrabDistanceName()
{
	LoadSettings();
	static const char *names[] = { "FAR", "MEDIUM", "CLOSE" };
	return names[gHolsterGrabDistance];
}

bool
AreQuestHolsteredWeaponsVisible()
{
	LoadSettings();
	return gHolsteredWeaponsVisible;
}

void
ToggleQuestHolsteredWeaponsVisible()
{
	LoadSettings();
	gHolsteredWeaponsVisible = !gHolsteredWeaponsVisible;
	WritePrivateProfileStringA("VR", "HolsteredWeaponsVisible",
		gHolsteredWeaponsVisible ? "1" : "0", kSettingsPath);
}

void
CycleQuestHolsterGrabDistance(int direction)
{
	LoadSettings();
	const int count = (int)ARRAY_SIZE(kHolsterGrabRadii);
	gHolsterGrabDistance = (gHolsterGrabDistance + (direction < 0 ? count-1 : 1)) % count;
	char value[16];
	sprintf(value, "%d", gHolsterGrabDistance);
	WritePrivateProfileStringA("VR", "HolsterGrabDistance", value, kSettingsPath);
}

int
GetQuestHolsterPointCount()
{
	return HOLSTER_POINT_COUNT;
}

const char *
GetQuestHolsterPointName(int point)
{
	static const char *names[HOLSTER_POINT_COUNT] = {
		"WAIST LEFT", "WAIST RIGHT", "CHEST LEFT", "CHEST RIGHT",
		"CHEST CENTER THROWABLE", "BACK LEFT", "BACK RIGHT"
	};
	return point >= 0 && point < HOLSTER_POINT_COUNT ?
		names[point] : "UNKNOWN";
}

int
GetQuestHolsterPointSlot(int point)
{
	LoadSettings();
	return point >= 0 && point < HOLSTER_POINT_COUNT ?
		gHolsterPointSlot[point] : -1;
}

void
CycleQuestHolsterPointSlot(int point, int direction)
{
	LoadSettings();
	if(point < 0 || point >= HOLSTER_POINT_COUNT || direction == 0)
		return;
	static const int choices[] = {
		-1, WEAPONSLOT_MELEE, WEAPONSLOT_HANDGUN,
		WEAPONSLOT_SHOTGUN, WEAPONSLOT_SUBMACHINEGUN,
		WEAPONSLOT_RIFLE, WEAPONSLOT_HEAVY, WEAPONSLOT_SNIPER,
		WEAPONSLOT_OTHER, WEAPONSLOT_AK47, WEAPONSLOT_ROCKET,
		WEAPONSLOT_PROJECTILE, WEAPONSLOT_GRENADE
	};
	int choice = 0;
	for(int index = 0; index < (int)ARRAY_SIZE(choices); index++)
		if(choices[index] == gHolsterPointSlot[point])
			choice = index;
	for(int attempts = 0; attempts < (int)ARRAY_SIZE(choices);
	    attempts++){
		choice = (choice+(direction < 0 ? -1 : 1)+
			(int)ARRAY_SIZE(choices))%(int)ARRAY_SIZE(choices);
		const int candidate = choices[choice];
		if(point == HOLSTER_CHEST_CENTRE && candidate != -1 && candidate != WEAPONSLOT_PROJECTILE &&
		   candidate != WEAPONSLOT_GRENADE)
			continue;
		bool used = false;
		if(candidate >= 0)
			for(int other = 0; other < HOLSTER_POINT_COUNT; other++)
				if(other != point &&
				   gHolsterPointSlot[other] == candidate &&
				   (!DualWieldSlot(candidate) || HolsterCopy(other) == HolsterCopy(point)))
					used = true;
		if(!used){
			gHolsterPointSlot[point] = candidate;
			break;
		}
	}
	static const char *keys[HOLSTER_POINT_COUNT] = {
		"HolsterWaistLeftSlot", "HolsterWaistRightSlot",
		"HolsterChestLeftSlot", "HolsterChestRightSlot", "HolsterChestCentreSlot",
		"HolsterBackLeftSlot", "HolsterBackRightSlot"
	};
	if(keys[point]){
		char value[16];
		sprintf(value, "%d", gHolsterPointSlot[point]);
		WritePrivateProfileStringA("VR", keys[point], value,
			kSettingsPath);
	}
}

bool CanSkipDesktopGameplayRender() { return IsPhysicalWeaponInteractionActive(); }

void
PrepareForGameShutdown()
{
	ReleaseAllVrHolsterWeapons();
	InvalidateQuestWeaponLaserOverrides();
	QuestDualWield::Reset(WEAPONTYPE_COLT45);
	QuestDualWield::Reset(WEAPONTYPE_UZI);
	for(int hand = 0; hand < VR_HAND_COUNT; hand++){
		gPoseValid[hand] = false;
		gGrip[hand] = 0.0f;
		gTrigger[hand] = 0.0f;
		gTriggerPressed[hand] = false;
		gTriggerJustPressed[hand] = false;
		gTriggerJustReleased[hand] = false;
		gGripLatched[hand] = false;
		gHeldSlot[hand] = -1;
		gHolsterSelection[hand] = -1;
		gSupportHand[hand] = -1;
		gWeaponRenderSlot[hand] = -1;
		gWeaponContactSlot[hand] = -1;
		gWeaponContactType[hand] = -1;
		gWeaponContactFrame[hand] = 0;
		gDropped[hand] = DroppedWeapon();
		ResetManualReloadState(gManualReloadState[hand]);
		gManualReloadGripDown[hand] = false;
		gMeleeMotion[hand] = MeleeMotion();
		gMeleeStrike[hand] = MeleeStrike();
		gThrowablePreview[hand] = false;
		gTrackedDetonatorWasActive[hand] = false;
		gTrackedDetonatorWaitForRelease[hand] = false;
		gTrackedDetonatorJustPressed[hand] = false;
	}
	gWeaponHolsterMask = 0;
	gTrackedDetonatorHand = -1;
	gActiveFire = false;
	gActiveFireHand = -1;
	gActiveFireWeaponType = -1;
	gActiveThrowable = false;
	gScopeHand = -1;
	gScopeWeaponType = -1;
	gScopeCandidateHand = -1;
	gScopeCandidateType = -1;
	gBodyForward = CVector(0.0f, 1.0f, 0.0f);
	gBodyForwardValid = false;
	VRHandModel::Shutdown();
	QuestPda::Shutdown();
	QuestRadio::Shutdown();
}

} // namespace OculusVR

#endif
