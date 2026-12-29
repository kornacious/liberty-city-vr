#include "common.h"

#include "VrBodyIK.h"
#include "VrRemoteBodyIK.h"
#include "VrRagdoll.h"
#include <unordered_map>
#include "Bones.h"
#include "OculusVR.h"
#include "Ped.h"
#include "PlayerInfo.h"
#include "World.h"
#include "ColPoint.h"
#include "PlayerPed.h"
#include "Vehicle.h"
#include "RwHelper.h"
#include "android.h"
#include "main.h"
#include "Timer.h"
#include "Camera.h"
#include "CutsceneMgr.h"
#include "Pad.h"
#include "ModelSets.h"
#include "ModelInfo.h"

extern bool gVrFirstPersonActive;
extern void VrUpdateFirstPersonAnchor(bool postPhysics);

#include "RuntimeLog.h"
#include <math.h>
#include "QuestHeadAttachment.h"
#include "QuestBodyPosture.h"
#include "QuestPda.h"
#include "NetGameSession.h"
#include "WorldSession.h"
#ifdef RW_VULKAN
#include "vulkan/rwvk.h"
#endif

// First stage of the body solver: controller-driven arms on the real player
// skeleton. The weapon system remains authoritative and completely untouched.
// We only READ its final visual hand poses so Claude's wrists follow the same
// tracked hands that are already being rendered.
namespace VrBodyIK
{

static bool gVehicleTransitionActive;

bool
VehicleTransitionActive(void)
{
	return gVehicleTransitionActive;
}

bool
UsesOutfitHands(void)
{
	CPlayerPed *player = FindPlayerPed();
	if(player == nil)
		return false;
	// Skinned entry/exit poses retain their native animated skeleton in Apply.
	// Render its hands too, instead of suppressing them for tracked VR meshes.
	if(VehicleTransitionActive() && player->GetClump() != nil &&
	   IsClumpSkinned(player->GetClump()))
		return true;
	if(!WeaponOwnershipActive())
		return false;
	if(WorldSession::vrHandStyle != 0)
		return true;
	// Special player models reuse the player slot. Inspect its live streamed
	// name so changing out of the jumpsuit immediately restores the VR mesh,
	// for both Classic rigid and Original Xbox skinned models.
	return strcmp(CModelInfo::GetModelInfo(player->GetModelIndex())->GetModelName(),
		"playerp") == 0;
}

static QuestHeadAttachment::Snapshot gNativeCameraHead;
static bool gNativeCameraHeadFromPreRender;

enum { MAX_SELFIE_BONES = 128 };
static RwMatrix gSelfiePoseMatrices[MAX_SELFIE_BONES];
static RwMatrix gSelfieBackupMatrices[MAX_SELFIE_BONES];
static int gSelfiePoseCount = 0;
static bool gSelfieBackupActive = false;
static CPed *gSelfiePosePed = nil;
static RpClump *gSelfiePoseClump = nil;
static uint32 gSelfiePoseFrame = 0;

static void CaptureSelfieSkinnedPose(CPed *ped)
{
#if defined(RW_VULKAN) && defined(PED_SKIN)
	if(!rw::vulkan::isPdaCameraCaptureActive() &&
	   rw::vulkan::getSunShadowActiveRange() <= 0.0f)
		return;
	if(ped == nil || !ped->IsPlayer() || ped->GetClump() == nil ||
	   !IsClumpSkinned(ped->GetClump()))
		return;
	RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(ped->GetClump());
	RwMatrix *matrices = hier ? RpHAnimHierarchyGetMatrixArray(hier) : nil;
	if(hier == nil || matrices == nil || hier->numNodes <= 0 ||
	   hier->numNodes > MAX_SELFIE_BONES)
		return;
	memcpy(gSelfiePoseMatrices, matrices,
		(size_t)hier->numNodes * sizeof(RwMatrix));
	gSelfiePoseCount = hier->numNodes;
	gSelfiePosePed = ped;
	gSelfiePoseClump = ped->GetClump();
	gSelfiePoseFrame = CTimer::GetFrameCounter();
#else
	(void)ped;
#endif
}

static bool UsesNativeCameraHead(CPed *ped)
{
	return ModelSets::IsModernActive() && ped != nil && ped->IsPlayer() &&
		ped->m_rwObject != nil && IsClumpSkinned(ped->GetClump());
}

static void CaptureNativeCameraHead(CPed *ped, bool beforePresentation = true)
{
	if(!UsesNativeCameraHead(ped)) return;
	RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(ped->GetClump());
	if(hier == nil) return;
	const int head = RpHAnimIDGetIndex(hier, BONE_head);
	RwMatrix *matrices = RpHAnimHierarchyGetMatrixArray(hier);
	if(head < 0 || head >= hier->numNodes || matrices == nil) return;
	gNativeCameraHead.Capture(ped, ped->GetClump(), CTimer::GetFrameCounter(),
		ped->GetMatrix(), matrices[head]);
	gNativeCameraHeadFromPreRender = beforePresentation;
}

bool GetCameraHeadPose(CPed *ped, CVector *position, CVector *right,
	CVector *up, CVector *forward, bool postPhysics)
{
	if(!UsesNativeCameraHead(ped) || position == nil || right == nil ||
	   up == nil || forward == nil) return false;
	if(!gNativeCameraHead.Matches(ped, ped->GetClump(), CTimer::GetFrameCounter()) ||
	   (postPhysics && !gNativeCameraHeadFromPreRender)){
		// CapturePad can precede PreRender, especially on the boarding frame.
		// Rebuild native matrices once, never sample last frame's hidden head.
		ped->UpdateRwFrame();
		ped->UpdateRpHAnim();
		if(VrRagdoll::Owns(ped)) VrRagdoll::Apply(ped);
		CaptureNativeCameraHead(ped, false);
	}
	QuestHeadAttachment::Pose pose;
	if(!gNativeCameraHead.Matches(ped, ped->GetClump(), CTimer::GetFrameCounter()) ||
	   !gNativeCameraHead.Read(ped->GetMatrix(), pose)) return false;
	*position = pose.position; *right = pose.right;
	*up = pose.up; *forward = pose.forward;
	return true;
}

bool
Enabled(void)
{
	if(NetGameSession::IsLocalPlayerPassenger())
		return VehicleEnabled();
	return androidgame::VrBodyIKEnabled();
}

bool
VehicleEnabled(void)
{
	// Third-person vehicle views keep the native occupant/steering animation.
	// gVrFirstPersonActive also covers their stereo rendering, so it cannot
	// decide whether tracked hands should own the seated player's skeleton.
	if(OculusVR::IsQuestTrainPassenger())
		return Enabled() && OculusVR::AreTrackedHandsEnabled() && OculusVR::IsQuestTrainInterior();
	return androidgame::VrVehicleBodyIKEnabled() &&
		!OculusVR::IsQuestVehicleThirdPerson();
}

void
SetVehicleTransition(bool active)
{
	gVehicleTransitionActive = active;
}

static bool
BodyIKGameplayContext(void)
{
	CPed *player = FindPlayerPed();
	if(OculusVR::IsQuestTrainCinematic() ||
	   player == nil || player->m_fHealth <= 0.0f ||
	   CWorld::Players[CWorld::PlayerInFocus].m_WBState != WBSTATE_PLAYING ||
	   VrRagdoll::Owns(player) || androidgame::VrKnockdownPresentationActive())
		return false;

	// These animations own the entire skeleton. Pinning the torso to the HMD
	// while the hips follow a fall/death/arrest tears the body apart. Ped state
	// changes can precede PlayerInfo's Wasted/Busted restart sequence.
	switch(player->m_nPedState){
	case PED_FALL:
	case PED_GETUP:
	case PED_STAGGER:
	case PED_DIVE_AWAY:
	case PED_DIE:
	case PED_DEAD:
	case PED_HANDS_UP:
	case PED_ARRESTED:
	case PED_DRAG_FROM_CAR:
		return false;
	default:
		break;
	}

	// Stereo cutscenes deliberately run through the first-person rendering path,
	// so gVrFirstPersonActive by itself is NOT proof that gameplay IK should run.
	// Native cutscene/scripted animation must own the player while those sequences
	// play (including pre-cutscene script-driven walks where DisablePlayerControls != 0).
	const bool scriptDrivenControls =
		(CPad::GetPad(0) != nil && CPad::GetPad(0)->DisablePlayerControls != 0);
	return !scriptDrivenControls &&
		!CCutsceneMgr::IsRunning() &&
		!CCutsceneMgr::IsCutsceneProcessing() &&
		!TheCamera.m_WideScreenOn &&
		androidgame::VrCutsceneCameraActor() == nil;
}

bool
WeaponOwnershipActive(void)
{
	if(!BodyIKGameplayContext())
		return false;

	CPlayerPed *player = FindPlayerPed();
	if(NetGameSession::IsLocalPlayerPassenger())
		return VehicleEnabled() && ::gVrFirstPersonActive && player != nil;

	if(Enabled() && (OculusVR::IsQuestFirstPersonOnFoot() ||
	   (::gVrFirstPersonActive && gVehicleTransitionActive)))
		return true;

	return VehicleEnabled() && ::gVrFirstPersonActive &&
		player != nil && player->InVehicle() &&
		player->m_pMyVehicle != nil;
}

namespace
{
#define IKCALLOG(...) __android_log_print(ANDROID_LOG_INFO, "LibertyVR", __VA_ARGS__)

struct WristCalibration
{
	bool valid;
	bool frozen;
	bool clickDown;
	bool lastPoseValid;
	CVector positionLocal;
	CVector rightLocal;
	CVector upLocal;
	CVector atLocal;
	CMatrix frozenPose;
	CMatrix lastPose;
};

struct ArmBones
{
	int upper;
	int forearm;
	int hand;
};

struct ShoulderAnchor
{
	bool valid;
	CVector upperPosLocal;
};

struct UpperBodyBones
{
	int waist;
	int mid;
	int torso;
	int head;
	int leftHip=-1,leftKnee=-1,leftFoot=-1;
	int rightHip=-1,rightKnee=-1,rightFoot=-1;
};

struct UpperBodyAnchor
{
	bool valid;
	QuestBodyPosture::Balance balance;
	CVector midPosLocal, torsoPosLocal;
	CVector nativeTorsoPosLocal;

	CVector midRightLocal, midUpLocal, midAtLocal;
	CVector torsoRightLocal, torsoUpLocal, torsoAtLocal;

	CVector headFromTorsoLocal;
	CVector headRightLocal, headUpLocal, headAtLocal;

	bool lowerValid;
	bool lowerStandingCaptured;
	CVector waistPosLocal;
	CVector waistRightLocal, waistUpLocal, waistAtLocal;
	CVector hipPosLocal[2], kneePosLocal[2], footPosLocal[2];
	CVector hipRightLocal[2], hipUpLocal[2], hipAtLocal[2];
	CVector kneeRightLocal[2], kneeUpLocal[2], kneeAtLocal[2];
	CVector footRightLocal[2], footUpLocal[2], footAtLocal[2];
};

struct ArmSolveAnchor
{
	bool valid;
	float upperLen;
	float lowerLen;
	CVector upperDirLocal;
	CVector lowerDirLocal;
	CVector elbowOffsetLocal;
	CVector upperRightLocal, upperUpLocal, upperAtLocal;
	CVector foreRightLocal, foreUpLocal, foreAtLocal;
};

struct RigidWeaponHandLink
{
	bool valid;
	CVector positionLocal;
	CVector rightLocal;
	CVector upLocal;
	CVector forwardLocal;
};

static WristCalibration gWrist[2];
static ShoulderAnchor gShoulder[2];
static UpperBodyAnchor gUpperBody;
static ArmSolveAnchor gArmSolve[2];
static RigidWeaponHandLink gRigidWeaponLink[2];
static CMatrix gSolvedHandWorld[2];
static bool gSolvedHandValid[2];
static CVector gSolvedForearmDir[2];
static bool gSolvedForearmValid[2];

static bool gVehicleNeckValid;
static CVehicle *gVehicleNeckVehicle;
static CVector gVehicleNeckWorld;

static CVehicle *gBikeBodyVehicle;
static bool gBikeBodyRootValid;
static CVector gBikeBodyRootLocal;

static bool gBikeBodyLateralValid;
static float gBikeBodyLateral;
static float gBikeBodyLateralLast;
static float gBikeBodyLateralAccum;
static int gBikeBodyLateralStableFrames;

enum { MAX_BODY_IK_NODES = 96 };
static QuestBodyPosture::Stance gTrackedStance;
static float gIdleLowerBlend = 0.0f;
static bool gClassicHeadLocalValid = false;
static bool gClassicHeadStandingCaptured = false;
static RwMatrix gClassicHeadLocal;

struct HandDescendantPose
{
	bool valid;
	bool nodeValid[MAX_BODY_IK_NODES];
	CVector posLocal[MAX_BODY_IK_NODES];
	CVector rightLocal[MAX_BODY_IK_NODES];
	CVector upLocal[MAX_BODY_IK_NODES];
	CVector atLocal[MAX_BODY_IK_NODES];
};

static HandDescendantPose gHandPose[2];

static const float gHandPoseOpenDeg[2] = { -40.0f, -40.0f };
static const float gHandPoseHoldDeg[2] = { -25.0f, -20.0f };

static float
ResolveHandPoseDeg(int handIndex, float grip)
{
	return gHandPoseOpenDeg[handIndex] +
		(gHandPoseHoldDeg[handIndex]-gHandPoseOpenDeg[handIndex])*grip;
}

static CPed *gLastPlayer;
static RpClump *gLastClump;

struct ClassicStandingAnatomy
{
	bool valid = false;
	int32 modelIndex = -1;
	RpClump *templateClump = nil;
	char modelName[32]{};
	float eyeHeight = 0.68f;
	CVector midPosLocal = CVector(0.0004f, 0.0348f, -0.068f);
	CVector torsoPosLocal = CVector(0.0004f, 0.2182f, -0.068f);
};
static ClassicStandingAnatomy gClassicStand;

static bool ComputeTemplateFrameLocalPos(RpClump *clump, RwFrame *frame, CVector &outPos)
{
	if(clump == nil || frame == nil)
		return false;
	RwFrame *root = RpClumpGetFrame(clump);
	if(root == nil)
		return false;
	RwV3d p = { 0.0f, 0.0f, 0.0f };
	int guard = 0;
	for(RwFrame *cur = frame; cur != nil && cur != root && guard < 32; cur = RwFrameGetParent(cur), ++guard){
		RwV3d next;
		RwV3dTransformPoints(&next, &p, 1, RwFrameGetMatrix(cur));
		p = next;
	}
	if(guard >= 32)
		return false;
	outPos = CVector(p.x, p.y, p.z);
	return isfinite(outPos.x) && isfinite(outPos.y) && isfinite(outPos.z);
}

static const ClassicStandingAnatomy &ResolveClassicStandingAnatomy(CPed *ped)
{
	static const ClassicStandingAnatomy kDefault{};
	if(ped == nil || ped->GetModelIndex() < 0)
		return kDefault;
#ifdef PED_SKIN
	if(ped->GetClump() != nil && IsClumpSkinned(ped->GetClump()))
		return kDefault;
#endif
	const int32 miId = ped->GetModelIndex();
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(miId);
	if(mi == nil || mi->GetRwObject() == nil)
		return kDefault;
	RpClump *tmpl = (RpClump *)mi->GetRwObject();
	const char *name = mi->GetModelName() ? mi->GetModelName() : "";

	if(gClassicStand.valid && gClassicStand.modelIndex == miId &&
	   gClassicStand.templateClump == tmpl &&
	   strcmp(gClassicStand.modelName, name) == 0){
		return gClassicStand;
	}

	ClassicStandingAnatomy next{};
	next.valid = true;
	next.modelIndex = miId;
	next.templateClump = tmpl;
	snprintf(next.modelName, sizeof(next.modelName), "%s", name);

	RwFrame *headFrame = CClumpModelInfo::GetFrameFromId(tmpl, PED_HEAD);
	RwFrame *midFrame = CClumpModelInfo::GetFrameFromId(tmpl, PED_MID);
	RwFrame *torsoFrame = headFrame ? RwFrameGetParent(headFrame) : nil;

	CVector headPos(0.0f, 0.0456f, 0.6553f);
	const bool hasHead = ComputeTemplateFrameLocalPos(tmpl, headFrame, headPos);
	if(hasHead){
		const float eyeH = headPos.z + 0.025f;
		if(eyeH >= 0.35f && eyeH <= 0.95f)
			next.eyeHeight = eyeH < 0.42f ? 0.42f : (eyeH > 0.85f ? 0.85f : eyeH);
	}

	CVector midPos(0.0004f, -0.0481f, 0.0340f);
	const bool hasMid = ComputeTemplateFrameLocalPos(tmpl, midFrame, midPos);
	if(hasMid){
		float midFwd = midPos.y - 0.020f;
		if(midFwd < -0.10f) midFwd = -0.10f;
		if(midFwd > -0.025f) midFwd = -0.025f;
		next.midPosLocal = CVector(0.0f, midPos.z, midFwd);
	}

	CVector torsoPos(0.0004f, -0.0518f, 0.2425f);
	if(ComputeTemplateFrameLocalPos(tmpl, torsoFrame, torsoPos)){
		float neckScale = 1.0f;
		if(hasHead){
			neckScale = (headPos.z - torsoPos.z) / 0.41f;
			if(neckScale < 0.4f) neckScale = 0.4f;
			if(neckScale > 1.0f) neckScale = 1.0f;
		}
		float torsoY = torsoPos.z - 0.024f * neckScale;
		if(hasMid && midFrame != torsoFrame && torsoY < next.midPosLocal.y + 0.04f)
			torsoY = next.midPosLocal.y + 0.04f;
		float torsoFwd = torsoPos.y - 0.020f;
		if(torsoFwd < -0.10f) torsoFwd = -0.10f;
		if(torsoFwd > -0.025f) torsoFwd = -0.025f;
		next.torsoPosLocal = CVector(0.0f, torsoY, torsoFwd);
	}

	gClassicStand = next;
	return gClassicStand;
}

static float ClampF(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static CVector Unit(const CVector &v, const CVector &fallback)
{
	const float len2 = v.MagnitudeSqr();
	if(len2 <= 1.0e-8f)
		return fallback;
	return v * (1.0f / sqrtf(len2));
}

static CVector RotateAroundAxis(const CVector &v, const CVector &axis, float angle)
{
	const float c = cosf(angle);
	const float s = sinf(angle);
	return v*c + CrossProduct(axis, v)*s + axis*(DotProduct(axis, v)*(1.0f-c));
}

static CVector SwingVector(const CVector &fromIn, const CVector &toIn,
	const CVector &value, const CVector &fallbackAxis)
{
	const CVector from = Unit(fromIn, CVector(0.0f, 1.0f, 0.0f));
	const CVector to = Unit(toIn, from);
	const float dot = ClampF(DotProduct(from, to), -1.0f, 1.0f);
	if(dot > 0.99999f)
		return value;
	CVector axis = CrossProduct(from, to);
	if(axis.MagnitudeSqr() <= 1.0e-8f){
		axis = CrossProduct(from, fallbackAxis);
		if(axis.MagnitudeSqr() <= 1.0e-8f)
			axis = CrossProduct(from, CVector(0.0f, 0.0f, 1.0f));
	}
	axis = Unit(axis, CVector(1.0f, 0.0f, 0.0f));
	return RotateAroundAxis(value, axis, acosf(dot));
}

static void Orthonormalise(RwMatrix &m)
{
	CVector at = Unit(m.at, CVector(0.0f, 1.0f, 0.0f));
	CVector right = m.right - at*DotProduct(m.right, at);
	right = Unit(right, CVector(1.0f, 0.0f, 0.0f));
	CVector up = CrossProduct(at, right);
	up = Unit(up, CVector(0.0f, 0.0f, 1.0f));
	right = Unit(CrossProduct(up, at), right);
	m.right = right;
	m.up = up;
	m.at = at;
	m.flags = 0;
}

static CVector ToBasisLocal(const CVector &world, const CMatrix &basis)
{
	return CVector(DotProduct(world, basis.GetRight()),
		DotProduct(world, basis.GetUp()),
		DotProduct(world, basis.GetForward()));
}

static CVector FromBasisLocal(const CVector &local, const CMatrix &basis)
{
	return basis.GetRight()*local.x + basis.GetUp()*local.y +
		basis.GetForward()*local.z;
}

static bool BuildBikeCarrierBasis(CVehicle *bike, const CMatrix &nativeBody,
	CMatrix &out)
{
	if(bike == nil || !bike->IsBike())
		return false;

	out = nativeBody;
	CVector forward = bike->GetForward();
	CVector up = bike->GetUp();
	if(forward.MagnitudeSqr() <= 1.0e-8f ||
	   up.MagnitudeSqr() <= 1.0e-8f)
		return false;

	forward.Normalise();
	up.Normalise();
	CVector right = CrossProduct(forward, up);
	if(right.MagnitudeSqr() <= 1.0e-8f)
		return false;
	right.Normalise();
	up = CrossProduct(right, forward);
	if(up.MagnitudeSqr() <= 1.0e-8f)
		return false;
	up.Normalise();

	out.GetRight() = right;
	out.GetUp() = up;
	out.GetForward() = forward;
	return true;
}

static void CaptureRigidWeaponLink(int hand, const CMatrix &solvedHand,
	const CMatrix &weaponHandBasis)
{
	if(hand < 0 || hand > 1)
		return;

	RigidWeaponHandLink &link = gRigidWeaponLink[hand];
	link.positionLocal = ToBasisLocal(
		weaponHandBasis.GetPosition()-solvedHand.GetPosition(), solvedHand);
	link.rightLocal = ToBasisLocal(weaponHandBasis.GetRight(), solvedHand);
	link.upLocal = ToBasisLocal(weaponHandBasis.GetUp(), solvedHand);
	link.forwardLocal = ToBasisLocal(weaponHandBasis.GetForward(), solvedHand);
	link.valid = true;
}

static bool RebuildRigidWeaponBasis(int hand, CVector *position,
	CVector *right, CVector *up, CVector *forward)
{
	if(hand < 0 || hand > 1 || !position || !right || !up || !forward ||
	   !WeaponOwnershipActive() ||
	   !gSolvedHandValid[hand] || !gRigidWeaponLink[hand].valid)
		return false;

	const CMatrix &wrist = gSolvedHandWorld[hand];
	const RigidWeaponHandLink &link = gRigidWeaponLink[hand];

	*right = FromBasisLocal(link.rightLocal, wrist);
	*up = FromBasisLocal(link.upLocal, wrist);
	*forward = FromBasisLocal(link.forwardLocal, wrist);

	if(right->MagnitudeSqr() <= 1.0e-8f ||
	   up->MagnitudeSqr() <= 1.0e-8f ||
	   forward->MagnitudeSqr() <= 1.0e-8f)
		return false;

	right->Normalise();
	up->Normalise();
	forward->Normalise();

	*position = wrist.GetPosition() +
		FromBasisLocal(link.positionLocal, wrist);

	return true;
}

static void OrthonormaliseBasis(CMatrix &m)
{
	CVector at = Unit(m.GetForward(), CVector(0.0f, 1.0f, 0.0f));
	CVector right = m.GetRight() - at*DotProduct(m.GetRight(), at);
	right = Unit(right, CVector(1.0f, 0.0f, 0.0f));
	CVector up = Unit(CrossProduct(at, right), CVector(0.0f, 0.0f, 1.0f));
	right = Unit(CrossProduct(up, at), right);
	m.GetRight() = right;
	m.GetUp() = up;
	m.GetForward() = at;
}

static CMatrix ApplyCalibration(const CMatrix &raw, const WristCalibration &cal)
{
	CMatrix out;
	out.GetPosition() = raw.GetPosition() + FromBasisLocal(cal.positionLocal, raw);
	out.GetRight() = FromBasisLocal(cal.rightLocal, raw);
	out.GetUp() = FromBasisLocal(cal.upLocal, raw);
	out.GetForward() = FromBasisLocal(cal.atLocal, raw);
	OrthonormaliseBasis(out);
	return out;
}

#include "VrCrouchAlignment.h"

static bool BuildGroundedVisualBody(CPed *ped,
	RpHAnimHierarchy *hier, RwMatrix *mats, CMatrix &visualBody)
{
	visualBody = ped->GetMatrix();
	const CVector nativeRoot = ped->GetPosition();
	visualBody.GetPosition() = nativeRoot;

	float eyePosRaw[3];
	float rightRaw[3], upRaw[3], forwardRaw[3];
	if(androidgame::VrGetViewBasis(
	       eyePosRaw, rightRaw, upRaw, forwardRaw)){
		CVector up = visualBody.GetUp();
		up = Unit(up, CVector(0.0f, 0.0f, 1.0f));

		CVector forward(forwardRaw[0], forwardRaw[1], forwardRaw[2]);
		if(UsesNativeCameraHead(ped))
			forward=QuestBodyPosture::Heading(forward,CVector(rightRaw[0],rightRaw[1],rightRaw[2]),up,visualBody.GetForward());
		forward -= up*DotProduct(forward, up);
		if(forward.MagnitudeSqr() > 1.0e-8f){
			forward.Normalise();

			CVector right = CrossProduct(forward, up);
			if(right.MagnitudeSqr() > 1.0e-8f){
				right.Normalise();

				const float yawCorrection = DEGTORAD(UsesNativeCameraHead(ped) ?
					androidgame::VrXboxBodyYawDegrees() : -6.0f);
				const float cy = cosf(yawCorrection);
				const float sy = sinf(yawCorrection);

				CVector correctedForward =
					forward*cy + right*sy;
				correctedForward -=
					up*DotProduct(correctedForward, up);
				correctedForward =
					Unit(correctedForward, forward);

				CVector correctedRight =
					CrossProduct(correctedForward, up);
				correctedRight =
					Unit(correctedRight, right);
				up = CrossProduct(
					correctedRight, correctedForward);
				up.Normalise();

				visualBody.GetRight() = correctedRight;
				visualBody.GetUp() = up;
				visualBody.GetForward() = correctedForward;
			}
		}

		float anchorRaw[3];
		if(androidgame::VrGetOnFootBodyAnchor(anchorRaw)){
			const CVector eye(
				eyePosRaw[0], eyePosRaw[1], eyePosRaw[2]);
			const CVector anchor(
				anchorRaw[0], anchorRaw[1], anchorRaw[2]);

			CVector delta = eye-anchor;
			delta.z = 0.0f;

			const float horizontal =
				sqrtf(delta.x*delta.x + delta.y*delta.y);

			if(horizontal > 0.0001f){
				const float maxFollow = 2.0f;
				const float scale = (horizontal > maxFollow) ? (maxFollow / horizontal) : 1.0f;
				CVector follow(delta.x * scale, delta.y * scale, 0.0f);
				if(UsesNativeCameraHead(ped) && ped->m_nPedState != PED_JUMP){
					// Leave a bounded displacement for the spine to express as
					// leaning. Larger roomscale steps still carry the whole body.
					follow -= QuestBodyPosture::Lean(follow, CVector(0,0,1));
				}

				visualBody.GetPosition() = nativeRoot+follow;

				for(int i = 0; i < hier->numNodes; i++){
					mats[i].pos.x += follow.x;
					mats[i].pos.y += follow.y;
				}
			}
		}
	}

	AlignGroundedSkeleton(ped, hier, mats, visualBody);
	return true;
}

static bool ResolveUpperBody(RpHAnimHierarchy *hier, UpperBodyBones &out)
{
	out.waist = RpHAnimIDGetIndex(hier, BONE_waist);
	out.mid = RpHAnimIDGetIndex(hier, BONE_mid);
	out.torso = RpHAnimIDGetIndex(hier, BONE_torso);
	out.head = RpHAnimIDGetIndex(hier, BONE_head);
	out.leftHip = RpHAnimIDGetIndex(hier, BONE_upperlegl);
	out.leftKnee = RpHAnimIDGetIndex(hier, BONE_lowerlegl);
	out.leftFoot = RpHAnimIDGetIndex(hier, BONE_footl);
	out.rightHip = RpHAnimIDGetIndex(hier, BONE_upperlegr);
	out.rightKnee = RpHAnimIDGetIndex(hier, BONE_lowerlegr);
	out.rightFoot = RpHAnimIDGetIndex(hier, BONE_footr);
	if(out.waist < 0)
		out.waist = 0;
	if(out.mid < 0 && out.torso >= 0)
		out.mid = out.torso;
	else if(out.mid < 0)
		out.mid = out.waist;
	if(out.torso < 0 && out.mid >= 0)
		out.torso = out.mid;
	else if(out.torso < 0)
		out.torso = out.waist;
	if(out.head < 0)
		out.head = RpHAnimIDGetIndex(hier, ConvertPedNode2BoneTag(PED_HEAD));
	return out.head >= 0 && out.head < hier->numNodes &&
		out.torso >= 0 && out.torso < hier->numNodes &&
		out.mid >= 0 && out.mid < hier->numNodes;
}

static void CaptureLowerBodyReference(RwMatrix *mats, const UpperBodyBones &b,
	const CMatrix &visualBody, const CVector &visualRoot, bool cleanStanding)
{
	if(b.waist < 0 || b.leftHip < 0 || b.leftKnee < 0 || b.leftFoot < 0 ||
	   b.rightHip < 0 || b.rightKnee < 0 || b.rightFoot < 0)
		return;

	CVector waistLocal = ToBasisLocal(CVector(mats[b.waist].pos) - visualRoot, visualBody);
	waistLocal.x = 0.0f;
	gUpperBody.waistPosLocal = waistLocal;
	gUpperBody.waistRightLocal = ToBasisLocal(mats[b.waist].right, visualBody);
	gUpperBody.waistUpLocal = ToBasisLocal(mats[b.waist].up, visualBody);
	gUpperBody.waistAtLocal = ToBasisLocal(mats[b.waist].at, visualBody);

	auto symPair = [](const CVector &l, const CVector &r, CVector &outL, CVector &outR){
		const float signL = (l.x <= r.x) ? -1.0f : 1.0f;
		const float halfX = 0.5f * (fabsf(l.x) + fabsf(r.x));
		const float avgY = 0.5f * (l.y + r.y);
		const float avgZ = 0.5f * (l.z + r.z);
		outL = CVector(signL * halfX, avgY, avgZ);
		outR = CVector(-signL * halfX, avgY, avgZ);
	};

	const CVector hipL = ToBasisLocal(CVector(mats[b.leftHip].pos) - visualRoot, visualBody);
	const CVector hipR = ToBasisLocal(CVector(mats[b.rightHip].pos) - visualRoot, visualBody);
	const CVector kneeL = ToBasisLocal(CVector(mats[b.leftKnee].pos) - visualRoot, visualBody);
	const CVector kneeR = ToBasisLocal(CVector(mats[b.rightKnee].pos) - visualRoot, visualBody);
	const CVector footL = ToBasisLocal(CVector(mats[b.leftFoot].pos) - visualRoot, visualBody);
	const CVector footR = ToBasisLocal(CVector(mats[b.rightFoot].pos) - visualRoot, visualBody);

	symPair(hipL, hipR, gUpperBody.hipPosLocal[0], gUpperBody.hipPosLocal[1]);
	symPair(kneeL, kneeR, gUpperBody.kneePosLocal[0], gUpperBody.kneePosLocal[1]);
	symPair(footL, footR, gUpperBody.footPosLocal[0], gUpperBody.footPosLocal[1]);

	const int hipIdx[2] = { b.leftHip, b.rightHip };
	const int kneeIdx[2] = { b.leftKnee, b.rightKnee };
	const int footIdx[2] = { b.leftFoot, b.rightFoot };
	for(int side = 0; side < 2; ++side){
		gUpperBody.hipRightLocal[side] = ToBasisLocal(mats[hipIdx[side]].right, visualBody);
		gUpperBody.hipUpLocal[side] = ToBasisLocal(mats[hipIdx[side]].up, visualBody);
		gUpperBody.hipAtLocal[side] = ToBasisLocal(mats[hipIdx[side]].at, visualBody);

		gUpperBody.kneeRightLocal[side] = ToBasisLocal(mats[kneeIdx[side]].right, visualBody);
		gUpperBody.kneeUpLocal[side] = ToBasisLocal(mats[kneeIdx[side]].up, visualBody);
		gUpperBody.kneeAtLocal[side] = ToBasisLocal(mats[kneeIdx[side]].at, visualBody);

		gUpperBody.footRightLocal[side] = ToBasisLocal(mats[footIdx[side]].right, visualBody);
		gUpperBody.footUpLocal[side] = ToBasisLocal(mats[footIdx[side]].up, visualBody);
		gUpperBody.footAtLocal[side] = ToBasisLocal(mats[footIdx[side]].at, visualBody);
	}

	gUpperBody.balance.feetFromWaist =
		(gUpperBody.footPosLocal[0] + gUpperBody.footPosLocal[1]) * 0.5f - waistLocal;
	gUpperBody.balance.feetFromWaist.x = 0.0f;
	gUpperBody.balance.valid = gUpperBody.balance.feetFromWaist.y < -0.15f;

	gUpperBody.lowerValid = true;
	if(cleanStanding)
		gUpperBody.lowerStandingCaptured = true;
}

static void BlendBoneTowardLocal(RwMatrix &bone, const CVector &visualRoot,
	const CMatrix &visualBody, const CVector &posLocal,
	const CVector &rLocal, const CVector &uLocal, const CVector &aLocal, float alpha)
{
	const CVector targetPos = visualRoot + FromBasisLocal(posLocal, visualBody);
	const CVector targetR = FromBasisLocal(rLocal, visualBody);
	const CVector targetU = FromBasisLocal(uLocal, visualBody);
	const CVector targetA = FromBasisLocal(aLocal, visualBody);
	if(alpha >= 0.999f){
		bone.pos = targetPos;
		bone.right = targetR;
		bone.up = targetU;
		bone.at = targetA;
	}else{
		const float inv = 1.0f - alpha;
		bone.pos = CVector(bone.pos) * inv + targetPos * alpha;
		bone.right = CVector(bone.right) * inv + targetR * alpha;
		bone.up = CVector(bone.up) * inv + targetU * alpha;
		bone.at = CVector(bone.at) * inv + targetA * alpha;
	}
	Orthonormalise(bone);
}

static void BuildParentTable(RpHAnimHierarchy *hier, int *parentOf);
static bool IsDescendantOf(int node, int ancestor, const int *parentOf);
static CMatrix MatrixFromRw(const RwMatrix &m);

static bool StabilizeUpperBody(CPed *ped, RpHAnimHierarchy *hier, RwMatrix *mats,
	const UpperBodyBones &b, const CMatrix &visualBody,
	float *authoredVerticalOffset)
{
	const CMatrix &nativeBody = ped->GetMatrix();
	const CVector nativeRoot = ped->GetPosition();
	const CVector visualRoot = visualBody.GetPosition();
	RwMatrix &mid = mats[b.mid];
	RwMatrix &torso = mats[b.torso];
	RwMatrix &head = mats[b.head];
	// Native animation matrices have not been yawed into visualBody yet.
	// Cache anatomy in entity space, independently of the HMD facing at
	// first enable/recenter; reconstruct it in visualBody only when applying.
	const CMatrix &referenceBody=UsesNativeCameraHead(ped) ? nativeBody : visualBody;
	const bool cleanStanding = !ped->bIsDucking && ped->bIsStanding &&
		!ped->bIsInTheAir && ped->m_nMoveState <= PEDMOVE_STILL &&
		ped->m_nPedState != PED_JUMP;

	if(!gUpperBody.valid){
		if(UsesNativeCameraHead(ped) && b.leftFoot>=0 && b.rightFoot>=0){
			CVector waistLocal=ToBasisLocal(CVector(mats[b.waist].pos)-visualRoot,visualBody);
			waistLocal.x = 0.0f;
			gUpperBody.balance.headFromWaist=ToBasisLocal(CVector(head.pos)-visualRoot,nativeBody)-waistLocal;
			gUpperBody.balance.headFromWaist.x = 0.0f;
			gUpperBody.balance.spineFromWaist[0]=CVector(0,0,0);
			gUpperBody.balance.spineFromWaist[1]=ToBasisLocal(CVector(mid.pos)-visualRoot,nativeBody)-waistLocal;
			gUpperBody.balance.spineFromWaist[1].x = 0.0f;
			gUpperBody.balance.spineFromWaist[2]=ToBasisLocal(CVector(torso.pos)-visualRoot,nativeBody)-waistLocal;
			gUpperBody.balance.spineFromWaist[2].x = 0.0f;
			gUpperBody.balance.spineFromWaist[3]=gUpperBody.balance.headFromWaist;
			gUpperBody.balance.feetFromWaist=ToBasisLocal(
				(CVector(mats[b.leftFoot].pos)+CVector(mats[b.rightFoot].pos))*.5f-visualRoot,visualBody)-waistLocal;
			gUpperBody.balance.feetFromWaist.x = 0.0f;
			gUpperBody.balance.valid=gUpperBody.balance.feetFromWaist.y<-.15f;
			CaptureLowerBodyReference(mats, b, visualBody, visualRoot, cleanStanding);
			if(cleanStanding)
				gIdleLowerBlend = 1.0f;
		}
		gUpperBody.midPosLocal =
			ToBasisLocal(CVector(mid.pos)-visualRoot, referenceBody);
		gUpperBody.torsoPosLocal =
			ToBasisLocal(CVector(torso.pos)-visualRoot, referenceBody);
		if(UsesNativeCameraHead(ped)){
			gUpperBody.midPosLocal.x = 0.0f;
			gUpperBody.torsoPosLocal.x = 0.0f;
		}
		gUpperBody.nativeTorsoPosLocal =
			ToBasisLocal(CVector(torso.pos)-nativeRoot, nativeBody);

		gUpperBody.midRightLocal = ToBasisLocal(mid.right, referenceBody);
		gUpperBody.midUpLocal = ToBasisLocal(mid.up, referenceBody);
		gUpperBody.midAtLocal = ToBasisLocal(mid.at, referenceBody);

		gUpperBody.torsoRightLocal = ToBasisLocal(torso.right, referenceBody);
		gUpperBody.torsoUpLocal = ToBasisLocal(torso.up, referenceBody);
		gUpperBody.torsoAtLocal = ToBasisLocal(torso.at, referenceBody);

		gUpperBody.headFromTorsoLocal =
			ToBasisLocal(CVector(head.pos)-CVector(torso.pos), nativeBody);
		gUpperBody.headRightLocal = ToBasisLocal(head.right, nativeBody);
		gUpperBody.headUpLocal = ToBasisLocal(head.up, nativeBody);
		gUpperBody.headAtLocal = ToBasisLocal(head.at, nativeBody);

		gUpperBody.valid = true;
	}else if(UsesNativeCameraHead(ped) && !gUpperBody.lowerStandingCaptured && cleanStanding){
		CaptureLowerBodyReference(mats, b, visualBody, visualRoot, true);
		gIdleLowerBlend = 1.0f;
	}

	const CVector currentNativeTorsoLocal =
		ToBasisLocal(CVector(torso.pos)-nativeRoot, nativeBody);
	const float nativeVerticalDelta =
		currentNativeTorsoLocal.y-gUpperBody.nativeTorsoPosLocal.y;
	const float crouchOffset =
		nativeVerticalDelta < -0.020f ?
			ClampF(nativeVerticalDelta+0.020f, -0.55f, 0.0f) : 0.0f;
	if(authoredVerticalOffset)
		*authoredVerticalOffset = crouchOffset;

	if(UsesNativeCameraHead(ped) && gUpperBody.lowerValid){
		// Suppress GTA III's animated idle hip/leg sway when standing still or
		// physically crouching in place, while keeping full native gait during
		// walking/running. Without stabilizing waist and legs, MovePostureJoint
		// on waist swings the entire torso, shoulders, and legs opposite to the
		// swaying idle pelvis.
		const bool stationary = ped->bIsStanding && !ped->bIsInTheAir &&
			ped->m_nMoveState <= PEDMOVE_STILL && ped->m_nPedState != PED_JUMP;
		const float dt = ClampF(CTimer::GetTimeStep() / 50.0f, 0.0f, 0.05f);
		if(stationary)
			gIdleLowerBlend = ClampF(gIdleLowerBlend + dt * 10.0f, 0.0f, 1.0f);
		else
			gIdleLowerBlend = ClampF(gIdleLowerBlend - dt * 14.0f, 0.0f, 1.0f);

		if(gIdleLowerBlend > 0.001f){
			CVector waistLocal = gUpperBody.waistPosLocal;
			waistLocal.y += crouchOffset;
			BlendBoneTowardLocal(mats[b.waist], visualRoot, visualBody, waistLocal,
				gUpperBody.waistRightLocal, gUpperBody.waistUpLocal, gUpperBody.waistAtLocal,
				gIdleLowerBlend);

			const int hipIdx[2] = { b.leftHip, b.rightHip };
			const int kneeIdx[2] = { b.leftKnee, b.rightKnee };
			const int footIdx[2] = { b.leftFoot, b.rightFoot };
			for(int side = 0; side < 2; ++side){
				CVector hipLocal = gUpperBody.hipPosLocal[side];
				CVector kneeLocal = gUpperBody.kneePosLocal[side];
				hipLocal.y += crouchOffset;
				kneeLocal.y += crouchOffset * 0.5f;
				BlendBoneTowardLocal(mats[hipIdx[side]], visualRoot, visualBody, hipLocal,
					gUpperBody.hipRightLocal[side], gUpperBody.hipUpLocal[side], gUpperBody.hipAtLocal[side],
					gIdleLowerBlend);
				BlendBoneTowardLocal(mats[kneeIdx[side]], visualRoot, visualBody, kneeLocal,
					gUpperBody.kneeRightLocal[side], gUpperBody.kneeUpLocal[side], gUpperBody.kneeAtLocal[side],
					gIdleLowerBlend);
				BlendBoneTowardLocal(mats[footIdx[side]], visualRoot, visualBody, gUpperBody.footPosLocal[side],
					gUpperBody.footRightLocal[side], gUpperBody.footUpLocal[side], gUpperBody.footAtLocal[side],
					gIdleLowerBlend);
			}
		}
	}

	CVector midLocal = gUpperBody.midPosLocal;
	CVector torsoLocal = gUpperBody.torsoPosLocal;
	midLocal.y += crouchOffset;
	torsoLocal.y += crouchOffset;

	if(b.mid != b.torso){
		mid.pos = visualRoot + FromBasisLocal(midLocal, visualBody);
		mid.right = FromBasisLocal(gUpperBody.midRightLocal, visualBody);
		mid.up = FromBasisLocal(gUpperBody.midUpLocal, visualBody);
		mid.at = FromBasisLocal(gUpperBody.midAtLocal, visualBody);
		Orthonormalise(mid);
	}

	torso.pos = visualRoot +
		FromBasisLocal(torsoLocal, visualBody);

	if(!UsesNativeCameraHead(ped)){
		CVector torsoRetractUp = visualBody.GetUp();
		torsoRetractUp = Unit(torsoRetractUp, CVector(0.0f, 0.0f, 1.0f));
		torso.pos = CVector(torso.pos) - torsoRetractUp*0.025f;
	}

	torso.right = FromBasisLocal(gUpperBody.torsoRightLocal, visualBody);
	torso.up = FromBasisLocal(gUpperBody.torsoUpLocal, visualBody);
	torso.at = FromBasisLocal(gUpperBody.torsoAtLocal, visualBody);
	Orthonormalise(torso);

	const CMatrix prevHead = MatrixFromRw(head);
	head.pos = CVector(torso.pos) +
		FromBasisLocal(gUpperBody.headFromTorsoLocal, visualBody);
	head.right = FromBasisLocal(gUpperBody.headRightLocal, visualBody);
	head.up = FromBasisLocal(gUpperBody.headUpLocal, visualBody);
	head.at = FromBasisLocal(gUpperBody.headAtLocal, visualBody);
	Orthonormalise(head);

	if(hier && hier->numNodes > 0 && hier->numNodes <= MAX_BODY_IK_NODES){
		int parents[MAX_BODY_IK_NODES];
		BuildParentTable(hier, parents);
		const CMatrix nextHead = MatrixFromRw(head);
		for(int i = 0; i < hier->numNodes; ++i){
			if(i == b.head || !IsDescendantOf(i, b.head, parents))
				continue;
			RwMatrix &child = mats[i];
			child.pos = nextHead.GetPosition() +
				FromBasisLocal(ToBasisLocal(CVector(child.pos) - prevHead.GetPosition(), prevHead), nextHead);
			child.right = FromBasisLocal(ToBasisLocal(child.right, prevHead), nextHead);
			child.up = FromBasisLocal(ToBasisLocal(child.up, prevHead), nextHead);
			child.at = FromBasisLocal(ToBasisLocal(child.at, prevHead), nextHead);
			Orthonormalise(child);
		}
	}

	return true;
}

static bool ResolveArm(RpHAnimHierarchy *hier, bool left, ArmBones &out)
{
	const int upper = left ? BONE_upperarml : BONE_upperarmr;
	const int forearm = left ? BONE_lowerarml : BONE_lowerarmr;
	const int hand = left ? BONE_Lhand : BONE_Rhand;
	out.upper = RpHAnimIDGetIndex(hier, upper);
	out.forearm = RpHAnimIDGetIndex(hier, forearm);
	out.hand = RpHAnimIDGetIndex(hier, hand);
	return out.upper >= 0 && out.forearm >= 0 && out.hand >= 0 &&
		out.upper < hier->numNodes && out.forearm < hier->numNodes &&
		out.hand < hier->numNodes;
}

static void StabilizeShoulderRoot(CPed *ped, RwMatrix *mats,
	const ArmBones &b, int handIndex, const CMatrix &visualBody,
	float authoredVerticalOffset)
{
	ShoulderAnchor &anchor = gShoulder[handIndex];
	const CMatrix &nativeBody = ped->GetMatrix();
	const CVector nativeRoot = ped->GetPosition();
	RwMatrix &upper = mats[b.upper];

	if(!anchor.valid){
		anchor.upperPosLocal =
			ToBasisLocal(CVector(upper.pos)-(UsesNativeCameraHead(ped) ? visualBody.GetPosition() : nativeRoot), nativeBody);
		anchor.valid = true;
	}

	const CVector root = visualBody.GetPosition();
	CVector upperLocal = anchor.upperPosLocal;
	upperLocal.y += authoredVerticalOffset;

	upper.pos = root +
		FromBasisLocal(upperLocal, visualBody);
}

static void BuildParentTable(RpHAnimHierarchy *hier, int *parentOf)
{
	int stack[96];
	int sp = 0;
	int parent = -1;
	stack[sp++] = parent;
	for(int i = 0; i < hier->numNodes; i++){
		parentOf[i] = parent;
		const int flags = hier->nodeInfo[i].flags;
		if((flags & rw::HAnimHierarchy::PUSH) && sp < 96)
			stack[sp++] = parent;
		parent = i;
		if((flags & rw::HAnimHierarchy::POP) && sp > 0)
			parent = stack[--sp];
	}
}

static bool IsDescendantOf(int node, int ancestor, const int *parentOf)
{
	for(int p = parentOf[node]; p >= 0; p = parentOf[p])
		if(p == ancestor)
			return true;
	return false;
}

static void RotateHandBasis(RwMatrix &m, const CVector &axis, float radians);

static CMatrix
MatrixFromRw(const RwMatrix &m)
{
	CMatrix out;
	out.GetPosition() = CVector(m.pos);
	out.GetRight() = CVector(m.right);
	out.GetUp() = CVector(m.up);
	out.GetForward() = CVector(m.at);
	OrthonormaliseBasis(out);
	return out;
}

static bool
CaptureStaticHandPose(RpHAnimHierarchy *hier, RwMatrix *mats,
	int handNode, int handIndex, const int *parentOf)
{
	if(handIndex < 0 || handIndex > 1 || hier->numNodes <= 0 ||
	   hier->numNodes > MAX_BODY_IK_NODES)
		return false;

	HandDescendantPose &pose = gHandPose[handIndex];
	if(pose.valid)
		return true;

	for(int i = 0; i < MAX_BODY_IK_NODES; i++)
		pose.nodeValid[i] = false;

	for(int i = 0; i < hier->numNodes; i++){
		if(i == handNode || !IsDescendantOf(i, handNode, parentOf))
			continue;

		const int parent = parentOf[i];
		if(parent < 0 || parent >= hier->numNodes)
			continue;

		const CMatrix parentBasis = MatrixFromRw(mats[parent]);
		pose.posLocal[i] = ToBasisLocal(
			CVector(mats[i].pos)-CVector(mats[parent].pos), parentBasis);
		pose.rightLocal[i] =
			ToBasisLocal(CVector(mats[i].right), parentBasis);
		pose.upLocal[i] =
			ToBasisLocal(CVector(mats[i].up), parentBasis);
		pose.atLocal[i] =
			ToBasisLocal(CVector(mats[i].at), parentBasis);
		pose.nodeValid[i] = true;
	}

	pose.valid = true;
	return true;
}

static void
ApplyStaticGripHandPose(RpHAnimHierarchy *hier, RwMatrix *mats,
	int handNode, int handIndex, const int *parentOf,
	const CVector &physicalCurlAxis, float gripAmount)
{
	if(handIndex < 0 || handIndex > 1 ||
	   !gHandPose[handIndex].valid ||
	   hier->numNodes <= 0 || hier->numNodes > MAX_BODY_IK_NODES)
		return;

	HandDescendantPose &pose = gHandPose[handIndex];

	const float grip = ClampF((gripAmount-0.12f)/0.58f, 0.0f, 1.0f);
	const CVector curlAxis = Unit(
		physicalCurlAxis, CVector(1.0f, 0.0f, 0.0f));

	for(int i = 0; i < hier->numNodes; i++){
		if(!pose.nodeValid[i] ||
		   i == handNode || !IsDescendantOf(i, handNode, parentOf))
			continue;

		const int parent = parentOf[i];
		if(parent < 0 || parent >= hier->numNodes)
			continue;

		const CMatrix parentBasis = MatrixFromRw(mats[parent]);

		mats[i].pos = CVector(mats[parent].pos) +
			FromBasisLocal(pose.posLocal[i], parentBasis);
		mats[i].right =
			FromBasisLocal(pose.rightLocal[i], parentBasis);
		mats[i].up =
			FromBasisLocal(pose.upLocal[i], parentBasis);
		mats[i].at =
			FromBasisLocal(pose.atLocal[i], parentBasis);
		mats[i].flags = 0;
		Orthonormalise(mats[i]);

		const float basePoseDeg =
			ResolveHandPoseDeg(handIndex, grip);

		const float handMirror =
			(handIndex == 0) ? -1.0f : 1.0f;
		const float poseDeg =
			basePoseDeg*handMirror;

		if(fabsf(poseDeg) > 0.001f)
			RotateHandBasis(
				mats[i], curlAxis,
				DEGTORAD(poseDeg));
	}
}

static bool GetFloatingHandPresentationPose(int handIndex, CMatrix &pose)
{
	CMatrix grip, aim;
	if(!OculusVR::GetQuestRawTrackedHandMatrix(handIndex, &grip) ||
	   !OculusVR::GetQuestRawTrackedHandAimMatrix(handIndex, &aim))
		return false;

	CVector forward = aim.GetForward();
	if(forward.MagnitudeSqr() < 1.0e-8f)
		forward = grip.GetForward();
	if(forward.MagnitudeSqr() < 1.0e-8f)
		return false;
	forward.Normalise();

	const int modelHand = 1-handIndex;
	CVector up =
		grip.GetRight()*(modelHand == 0 ? 1.0f : -1.0f);
	up -= forward*DotProduct(up, forward);
	if(up.MagnitudeSqr() < 1.0e-8f)
		up = grip.GetUp();
	up.Normalise();

	CVector right = CrossProduct(up, forward);
	if(right.MagnitudeSqr() < 1.0e-8f)
		return false;
	right.Normalise();
	if(DotProduct(right, grip.GetForward()) < 0.0f)
		right *= -1.0f;

	pose.GetPosition() = grip.GetPosition();
	if(!OculusVR::IsTrackedWeaponHeld(handIndex) &&
	   !OculusVR::IsTrackedDetonatorActive(handIndex) &&
	   !OculusVR::IsImmersiveSteeringHandleGrabbed(handIndex) &&
	   !OculusVR::IsImmersiveBikeHandleGrabbed(handIndex)){
		CVector rawTip;
		if(OculusVR::GetTrackedRawIndexTip(handIndex, &rawTip))
			QuestPda::ApplyFingerCollision(handIndex, pose.GetPosition(), rawTip);
	}
	pose.GetRight() = right;
	pose.GetUp() = up;
	pose.GetForward() = forward;
	OrthonormaliseBasis(pose);
	return true;
}

static bool GetVehicleHandPresentationPose(int handIndex, CMatrix &pose)
{
	if(!OculusVR::IsImmersiveSteeringHandleGrabbed(handIndex))
		return GetFloatingHandPresentationPose(handIndex, pose);

	CMatrix vehicleTarget;
	float grip = 0.0f, trigger = 0.0f;
	if(!OculusVR::GetTrackedVisualHandMatrix(
	   handIndex, &vehicleTarget, &grip, &trigger))
		return false;

	CMatrix onFootPose;
	if(!GetFloatingHandPresentationPose(handIndex, onFootPose))
		return false;

	pose = onFootPose;

	CVector steerAxis;
	float steerAngle = 0.0f;
	if(OculusVR::GetQuestVehicleHandSteerRotation(
	   handIndex, &steerAxis, &steerAngle) &&
	   steerAxis.MagnitudeSqr() > 1.0e-8f &&
	   fabsf(steerAngle) > 1.0e-6f){
		steerAxis.Normalise();
		pose.GetRight() = RotateAroundAxis(
			pose.GetRight(), steerAxis, steerAngle);
		pose.GetUp() = RotateAroundAxis(
			pose.GetUp(), steerAxis, steerAngle);
		pose.GetForward() = RotateAroundAxis(
			pose.GetForward(), steerAxis, steerAngle);
	}

	pose.GetPosition() = vehicleTarget.GetPosition();
	OrthonormaliseBasis(pose);
	return true;
}

static void RotateHandBasis(RwMatrix &hand, const CVector &axis, float angle)
{
	CVector n = Unit(axis, CVector(1.0f, 0.0f, 0.0f));
	hand.right = RotateAroundAxis(hand.right, n, angle);
	hand.up = RotateAroundAxis(hand.up, n, angle);
	hand.at = RotateAroundAxis(hand.at, n, angle);
	Orthonormalise(hand);
}

static CMatrix BuildDefaultHandPose(int handIndex, const CMatrix &tracked)
{
	CMatrix out;
	out.GetPosition() = tracked.GetPosition();

	CVector finger = Unit(tracked.GetForward(), CVector(0.0f, 1.0f, 0.0f));
	CVector palm = Unit(tracked.GetUp(), CVector(0.0f, 0.0f, 1.0f));
	if(handIndex == 1)
		palm *= -1.0f;
	palm -= finger*DotProduct(palm, finger);
	palm = Unit(palm, CVector(handIndex == 0 ? 1.0f : -1.0f, 0.0f, 0.0f));
	CVector across = Unit(CrossProduct(palm, finger), tracked.GetRight());

	out.GetRight() = across;
	out.GetUp() = palm;
	out.GetForward() = finger;
	OrthonormaliseBasis(out);

	if(handIndex == 0){
		RwMatrix tmp;
		tmp.right = out.GetRight();
		tmp.up = out.GetUp();
		tmp.at = out.GetForward();
		tmp.pos = out.GetPosition();
		RotateHandBasis(tmp, tracked.GetUp(), DEGTORAD(180.0f));
		out.GetRight() = tmp.right;
		out.GetUp() = tmp.up;
		out.GetForward() = tmp.at;
	}
	return out;
}

static bool CaptureArmSolveAnchorInto(ArmSolveAnchor &cal,
	const CMatrix &nativeBody,
	const RwMatrix &upperMat, const RwMatrix &forearmMat, const RwMatrix &handMat)
{
	if(cal.valid)
		return true;

	const CVector shoulder = upperMat.pos;
	const CVector elbow = forearmMat.pos;
	const CVector wrist = handMat.pos;
	const CVector upperDir = elbow-shoulder;
	const CVector lowerDir = wrist-elbow;

	cal.upperLen = upperDir.Magnitude();
	cal.lowerLen = lowerDir.Magnitude();
	if(cal.upperLen < 0.03f || cal.lowerLen < 0.03f){
		cal.upperLen = 0.281f;
		cal.lowerLen = 0.280f;
	}

	cal.upperDirLocal = ToBasisLocal(upperDir, nativeBody);
	cal.lowerDirLocal = ToBasisLocal(lowerDir, nativeBody);
	cal.elbowOffsetLocal = ToBasisLocal(elbow-shoulder, nativeBody);

	cal.upperRightLocal =
		ToBasisLocal(upperMat.right, nativeBody);
	cal.upperUpLocal =
		ToBasisLocal(upperMat.up, nativeBody);
	cal.upperAtLocal =
		ToBasisLocal(upperMat.at, nativeBody);

	cal.foreRightLocal =
		ToBasisLocal(forearmMat.right, nativeBody);
	cal.foreUpLocal =
		ToBasisLocal(forearmMat.up, nativeBody);
	cal.foreAtLocal =
		ToBasisLocal(forearmMat.at, nativeBody);

	cal.valid = true;
	return true;
}

static bool CaptureArmSolveAnchorExplicit(const CMatrix &nativeBody,
	const RwMatrix &upperMat, const RwMatrix &forearmMat, const RwMatrix &handMat,
	int handIndex)
{
	return CaptureArmSolveAnchorInto(gArmSolve[handIndex], nativeBody, upperMat, forearmMat, handMat);
}

static bool CaptureArmSolveAnchor(CPed *ped, RwMatrix *mats,
	const ArmBones &b, int handIndex)
{
	return CaptureArmSolveAnchorExplicit(ped->GetMatrix(),
		mats[b.upper], mats[b.forearm], mats[b.hand], handIndex);
}

static void
StretchBoneAlongWorldDirection(RwMatrix &bone, const CVector &worldDirection,
	float stretch)
{
	if(stretch <= 1.0001f || worldDirection.MagnitudeSqr() <= 1.0e-8f)
		return;

	CVector axis = worldDirection;
	axis.Normalise();
	const float extra = stretch-1.0f;

	CVector r = bone.right;
	CVector u = bone.up;
	CVector a = bone.at;

	r += axis * (DotProduct(r,axis)*extra);
	u += axis * (DotProduct(u,axis)*extra);
	a += axis * (DotProduct(a,axis)*extra);

	bone.right = r;
	bone.up = u;
	bone.at = a;
}

static bool SolveArmMatricesWithAnchor(
	const ArmSolveAnchor &cal,
	RwMatrix &upper, RwMatrix &forearm, RwMatrix &hand,
	int handIndex,
	const CMatrix &tracked, const CMatrix &body,
	const CVector &physicalPitchAxis, bool pitchWeaponHand,
	bool preserveWeaponContact)
{
	const CVector shoulder = upper.pos;
	if(!cal.valid)
		return false;
	const CVector target = tracked.GetPosition();
	CVector delta = target-shoulder;
	float targetDistance = delta.Magnitude();
	if(targetDistance < 0.02f) return false;
	const CVector aim = delta*(1.0f/targetDistance);

	const float naturalReach = cal.upperLen+cal.lowerLen;
	const float maxForearmStretch =
		preserveWeaponContact ? 2.25f : 1.35f;
	const float maxExtraForearm =
		cal.lowerLen*(maxForearmStretch-1.0f);
	const float requestedExtra =
		Max(0.0f,targetDistance-naturalReach);
	const float extraForearm =
		Min(requestedExtra,maxExtraForearm);
	const float solvedLowerLen =
		cal.lowerLen+extraForearm;
	const float forearmStretch =
		cal.lowerLen > 1.0e-5f ?
			solvedLowerLen/cal.lowerLen : 1.0f;

	const float maxReach = cal.upperLen+solvedLowerLen;
	const float minReach =
		Max(0.02f,Abs(cal.upperLen-solvedLowerLen)+0.005f);
	const float d = ClampF(targetDistance,minReach,maxReach);
	const CVector wrist = shoulder+aim*d;
	// Use a consistent down-out-back anatomical elbow pole in body space so
	// idle-phase capture cannot flip an elbow forward into view when crouching
	// or looking down.
	const CVector elbowPoleLocal(handIndex == 0 ? -0.45f : 0.45f, -0.78f, -0.42f);
	CVector hint = FromBasisLocal(elbowPoleLocal, body);
	hint -= aim*DotProduct(hint,aim);
	if(hint.MagnitudeSqr() < 1.0e-7f){
		const CVector side = handIndex == 0 ? CVector(-1.0f,0.0f,0.0f) : CVector(1.0f,0.0f,0.0f);
		hint = FromBasisLocal(side,body);
		hint -= aim*DotProduct(hint,aim);
	}
	hint = Unit(hint,CVector(0.0f,0.0f,1.0f));
	const float aa=cal.upperLen, cc=solvedLowerLen;
	const float along=ClampF((aa*aa-cc*cc+d*d)/(2.0f*d),0.0f,aa);
	const CVector elbow=shoulder+aim*along+hint*sqrtf(Max(0.0f,aa*aa-along*along));
	const CVector refUpper=FromBasisLocal(cal.upperDirLocal,body);
	const CVector refLower=FromBasisLocal(cal.lowerDirLocal,body);
	const CVector newUpper=elbow-shoulder;
	const CVector newLower=wrist-elbow;
	const CVector uR=FromBasisLocal(cal.upperRightLocal,body), uU=FromBasisLocal(cal.upperUpLocal,body), uA=FromBasisLocal(cal.upperAtLocal,body);
	upper.right=SwingVector(refUpper,newUpper,uR,uU);
	upper.up=SwingVector(refUpper,newUpper,uU,uR);
	upper.at=SwingVector(refUpper,newUpper,uA,uR);
	upper.pos=shoulder;
	Orthonormalise(upper);
	const CVector fR=FromBasisLocal(cal.foreRightLocal,body), fU=FromBasisLocal(cal.foreUpLocal,body), fA=FromBasisLocal(cal.foreAtLocal,body);
	forearm.right=SwingVector(refLower,newLower,fR,fU);
	forearm.up=SwingVector(refLower,newLower,fU,fR);
	forearm.at=SwingVector(refLower,newLower,fA,fR);
	forearm.pos=elbow;
	Orthonormalise(forearm);

	StretchBoneAlongWorldDirection(
		forearm,newLower,forearmStretch);

	hand.right=tracked.GetRight();
	hand.up=tracked.GetUp();
	hand.at=tracked.GetForward();

	hand.pos =
		(preserveWeaponContact ||
		 targetDistance <= maxReach+0.0001f) ?
			tracked.GetPosition() : wrist;
	Orthonormalise(hand);
	(void)pitchWeaponHand;
	(void)physicalPitchAxis;
	return true;
}

static bool SolveArmMatrices(
	RwMatrix &upper, RwMatrix &forearm, RwMatrix &hand,
	int handIndex,
	const CMatrix &tracked, const CMatrix &body,
	const CVector &physicalPitchAxis, bool pitchWeaponHand,
	bool preserveWeaponContact)
{
	return SolveArmMatricesWithAnchor(gArmSolve[handIndex], upper, forearm, hand,
		handIndex, tracked, body, physicalPitchAxis, pitchWeaponHand, preserveWeaponContact);
}

static bool SolveArm(RpHAnimHierarchy *hier, RwMatrix *mats,
	const int *parentOf, const ArmBones &b, int handIndex,
	const CMatrix &tracked, const CMatrix &body,
	const CVector &physicalPitchAxis, bool pitchWeaponHand,
	float gripAmount, bool preserveWeaponContact)
{
	CaptureStaticHandPose(hier, mats, b.hand, handIndex, parentOf);

	if(!SolveArmMatrices(mats[b.upper], mats[b.forearm], mats[b.hand],
		handIndex, tracked, body, physicalPitchAxis, pitchWeaponHand,
		preserveWeaponContact))
		return false;

	ApplyStaticGripHandPose(
		hier, mats, b.hand, handIndex, parentOf,
		physicalPitchAxis, gripAmount);
	return true;
}
}

void Reset(void)
{
	gTrackedStance.Reset();
	gIdleLowerBlend = 0.0f;
	gClassicHeadLocalValid = false;
	gClassicHeadStandingCaptured = false;
	gWrist[0] = WristCalibration();
	gWrist[1] = WristCalibration();
	gShoulder[0] = ShoulderAnchor();
	gShoulder[1] = ShoulderAnchor();
	gUpperBody = UpperBodyAnchor();
	gArmSolve[0] = ArmSolveAnchor();
	gArmSolve[1] = ArmSolveAnchor();
	gRigidWeaponLink[0] = RigidWeaponHandLink();
	gRigidWeaponLink[1] = RigidWeaponHandLink();
	gSolvedHandValid[0] = false;
	gSolvedHandValid[1] = false;
	gSolvedForearmValid[0] = false;
	gSolvedForearmValid[1] = false;
	gVehicleNeckValid = false;
	gVehicleNeckVehicle = nil;
	gBikeBodyVehicle = nil;
	gBikeBodyRootValid = false;
	gBikeBodyLateralValid = false;
	gBikeBodyLateral = 0.0f;
	gBikeBodyLateralLast = 0.0f;
	gBikeBodyLateralAccum = 0.0f;
	gBikeBodyLateralStableFrames = 0;
	gHandPose[0] = HandDescendantPose();
	gHandPose[1] = HandDescendantPose();
	gLastPlayer = nil;
	gLastClump = nil;
	gClassicStand = ClassicStandingAnatomy();
}

float GetClassicStandingEyeHeight(CPed *ped)
{
	return ResolveClassicStandingAnatomy(ped).eyeHeight;
}

void ResetVehicleTransition(void)
{
	gIdleLowerBlend = 0.0f;
	for(int i = 0; i < 2; i++){
		gWrist[i].frozen = false;
		gWrist[i].clickDown = false;
		gWrist[i].lastPoseValid = false;
		gSolvedHandValid[i] = false;
		gSolvedForearmValid[i] = false;
		gRigidWeaponLink[i] = RigidWeaponHandLink();
	}

	gVehicleNeckValid = false;
	gVehicleNeckVehicle = nil;

	gBikeBodyVehicle = nil;
	gBikeBodyRootValid = false;
	gBikeBodyLateralValid = false;
	gBikeBodyLateral = 0.0f;
	gBikeBodyLateralLast = 0.0f;
	gBikeBodyLateralAccum = 0.0f;
	gBikeBodyLateralStableFrames = 0;

	IKCALLOG("[IK] vehicle transition: transient ownership cleared; anatomy preserved");
}

static void EnsureBakedCalibration(void)
{
	if(!gWrist[0].valid){
		gWrist[0].valid = true;
		gWrist[0].positionLocal = CVector(0.0f, 0.0f, -0.045f);
		gWrist[0].rightLocal = CVector(0.255107f, -0.086611f, 0.963026f);
		gWrist[0].upLocal = CVector(-0.047421f, -0.995902f, -0.077006f);
		gWrist[0].atLocal = CVector(-0.965749f, 0.026023f, 0.258169f);
	}
	if(!gWrist[1].valid){
		gWrist[1].valid = true;
		gWrist[1].positionLocal = CVector(0.0f, 0.0f, -0.045f);
		gWrist[1].rightLocal = CVector(0.006246f, 0.394067f, 0.919061f);
		gWrist[1].upLocal = CVector(-0.124347f, -0.911639f, 0.391730f);
		gWrist[1].atLocal = CVector(0.992219f, -0.116729f, 0.043307f);
	}
}

bool
GetSolvedHandWorldBasis(int hand, CVector *position, CVector *right,
	CVector *up, CVector *forward)
{
#if !(defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) || !defined(GTA_VR_WEAPONS)
	(void)hand;
	(void)position;
	(void)right;
	(void)up;
	(void)forward;
	return false;
#else
	if(hand < 0 || hand > 1 || !position || !right || !up || !forward ||
	   !WeaponOwnershipActive() || !gSolvedHandValid[hand])
		return false;

	const CMatrix &wrist = gSolvedHandWorld[hand];
	*position = wrist.GetPosition();
	*right = wrist.GetRight();
	*up = wrist.GetUp();
	*forward = wrist.GetForward();

	if(right->MagnitudeSqr() <= 1.0e-8f ||
	   up->MagnitudeSqr() <= 1.0e-8f ||
	   forward->MagnitudeSqr() <= 1.0e-8f)
		return false;
	right->Normalise();
	up->Normalise();
	forward->Normalise();
	return true;
#endif
}

bool
GetSolvedForearmDirection(int hand, CVector *direction)
{
#if !(defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) || !defined(GTA_VR_WEAPONS)
	(void)hand;
	(void)direction;
	return false;
#else
	if(hand < 0 || hand > 1 || !direction || !gSolvedForearmValid[hand])
		return false;
	*direction = gSolvedForearmDir[hand];
	if(direction->MagnitudeSqr() <= 1.0e-8f)
		return false;
	direction->Normalise();
	return true;
#endif
}

bool
GetVehicleNeckWorld(CPed *ped, CVector *position)
{
#if !(defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) || !defined(GTA_VR_WEAPONS)
	(void)ped;
	(void)position;
	return false;
#else
	if(!position || ped == nil || !BodyIKGameplayContext() || !VehicleEnabled() ||
	   !ped->InVehicle() || ped->m_pMyVehicle == nil ||
	   !ped->m_pMyVehicle->IsBike() ||
	   !gVehicleNeckValid ||
	   gVehicleNeckVehicle != ped->m_pMyVehicle)
		return false;

	*position = gVehicleNeckWorld;
	return true;
#endif
}

bool
GetRigidWeaponHandBasis(int hand, CVector *position, CVector *right,
	CVector *up, CVector *forward)
{
#if !(defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) || !defined(GTA_VR_WEAPONS)
	(void)hand;
	(void)position;
	(void)right;
	(void)up;
	(void)forward;
	return false;
#else
	if(!WeaponOwnershipActive())
		return false;
	return RebuildRigidWeaponBasis(hand, position, right, up, forward);
#endif
}

#if (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) && defined(GTA_VR_WEAPONS)
#include "VrBodyPostureRuntime.h"

static void ApplySkinned(CPed *ped, bool onFootIK, bool vehicleIK)
{
	(void)onFootIK;
	RpHAnimHierarchy *hier =
		GetAnimHierarchyFromSkinClump(ped->GetClump());
	if(hier == nil)
		return;
	RwMatrix *mats = RpHAnimHierarchyGetMatrixArray(hier);
	if(mats == nil)
		return;

	UpperBodyBones upperBody;
	if(!ResolveUpperBody(hier, upperBody))
		return;

	ArmBones arms[2];
	if(!ResolveArm(hier, true, arms[0]) ||
	   !ResolveArm(hier, false, arms[1]))
		return;

	if(!CaptureArmSolveAnchor(ped, mats, arms[0], 0) ||
	   !CaptureArmSolveAnchor(ped, mats, arms[1], 1))
		return;

	CMatrix visualBody = ped->GetMatrix();
	if(!vehicleIK){
		const bool authoredButtonCrouch = ped->bIsDucking && !androidgame::VrPhysicalCrouchActive();
		float authoredDrop=authoredButtonCrouch ? -1.0f : 0.0f;
		if(gUpperBody.valid){
			const CVector nativeTorso=ToBasisLocal(
				CVector(mats[upperBody.torso].pos)-ped->GetPosition(),ped->GetMatrix());
			authoredDrop=ClampF(gUpperBody.nativeTorsoPosLocal.y-nativeTorso.y,0.0f,0.8f);
		}
		if(!BuildGroundedVisualBody(ped, hier, mats, visualBody))
			return;

		if(!authoredButtonCrouch){
			float authoredVerticalOffset = 0.0f;
			if(!StabilizeUpperBody(
			   ped, hier, mats, upperBody, visualBody, &authoredVerticalOffset))
				return;

			StabilizeShoulderRoot(
				ped, mats, arms[0], 0, visualBody, authoredVerticalOffset);
			StabilizeShoulderRoot(
				ped, mats, arms[1], 1, visualBody, authoredVerticalOffset);
		}
		const bool stabilizeWalkingHead = !androidgame::VrHeadBobbingEnabled() &&
			!authoredButtonCrouch && !ped->bIsInTheAir && ped->m_nPedState != PED_JUMP;
		ApplyTrackedPosture(ped,hier,mats,upperBody,visualBody,authoredDrop,stabilizeWalkingHead);
	}else if(ped->m_pMyVehicle != nil &&
	         ped->m_pMyVehicle->IsBike()){
		const CMatrix nativeBody = ped->GetMatrix();
		const CVector nativeRoot = ped->GetPosition();
		CVehicle *bike = ped->m_pMyVehicle;

		if(gBikeBodyVehicle != bike){
			gBikeBodyVehicle = bike;
			gBikeBodyRootValid = false;
			gBikeBodyLateralValid = false;
			gBikeBodyLateral = 0.0f;
			gBikeBodyLateralLast = 0.0f;
			gBikeBodyLateralAccum = 0.0f;
			gBikeBodyLateralStableFrames = 0;
		}

		if(!gBikeBodyRootValid){
			const CVector rootDelta = nativeRoot-bike->GetPosition();
			gBikeBodyRootLocal = CVector(
				DotProduct(rootDelta, bike->GetRight()),
				DotProduct(rootDelta, bike->GetUp()),
				DotProduct(rootDelta, bike->GetForward()));
			gBikeBodyRootValid = true;
		}

		const CVector currentRootDelta =
			nativeRoot-bike->GetPosition();
		const float currentLateral =
			DotProduct(currentRootDelta, bike->GetRight());

		if(!gBikeBodyLateralValid){
			const float lateralDelta =
				Abs(currentLateral-gBikeBodyLateralLast);

			if(Abs(currentLateral) < 0.60f &&
			   (gBikeBodyLateralStableFrames == 0 ||
			    lateralDelta < 0.015f)){
				if(gBikeBodyLateralStableFrames == 0)
					gBikeBodyLateralAccum = 0.0f;

				gBikeBodyLateralAccum += currentLateral;
				gBikeBodyLateralStableFrames++;
				gBikeBodyLateralLast = currentLateral;

				if(gBikeBodyLateralStableFrames >= 12){
					gBikeBodyLateral =
						gBikeBodyLateralAccum /
						(float)gBikeBodyLateralStableFrames;
					gBikeBodyLateralValid = true;
				}
			}else{
				gBikeBodyLateralStableFrames = 0;
				gBikeBodyLateralAccum = 0.0f;
				gBikeBodyLateralLast = currentLateral;
			}
		}

		const float stableLateral =
			gBikeBodyLateralValid ?
				gBikeBodyLateral : currentLateral;

		const CVector stableRoot =
			bike->GetPosition()+
			bike->GetRight()*stableLateral+
			bike->GetUp()*gBikeBodyRootLocal.y+
			bike->GetForward()*gBikeBodyRootLocal.z;

		visualBody = nativeBody;
		visualBody.GetPosition() = stableRoot;

		if(BuildBikeCarrierBasis(bike, nativeBody, visualBody)){
			for(int i = 0; i < hier->numNodes; i++){
				const CVector localPos =
					ToBasisLocal(CVector(mats[i].pos)-nativeRoot,
					             nativeBody);
				mats[i].pos =
					stableRoot + FromBasisLocal(localPos, visualBody);

				const CVector localRight =
					ToBasisLocal(CVector(mats[i].right), nativeBody);
				const CVector localUp =
					ToBasisLocal(CVector(mats[i].up), nativeBody);
				const CVector localAt =
					ToBasisLocal(CVector(mats[i].at), nativeBody);

				mats[i].right =
					FromBasisLocal(localRight, visualBody);
				mats[i].up =
					FromBasisLocal(localUp, visualBody);
				mats[i].at =
					FromBasisLocal(localAt, visualBody);
				Orthonormalise(mats[i]);
			}

			gVehicleNeckWorld =
				CVector(mats[upperBody.torso].pos);
			gVehicleNeckVehicle = bike;
			gVehicleNeckValid = true;
		}
	}else{
		gVehicleNeckValid = false;
		gVehicleNeckVehicle = nil;
		gBikeBodyVehicle = nil;
		gBikeBodyRootValid = false;
		gBikeBodyLateralValid = false;
		gBikeBodyLateralStableFrames = 0;
		gBikeBodyLateralAccum = 0.0f;
	}

	// Publish the vehicle anchor after the body/neck pose is ready, then
	// convert the controller sample once into that same frame. Carrying this
	// target again by the previous body delta makes free hands jump by speed*dt
	// (and drops that offset abruptly at the old two-metre carry cutoff).
	if(vehicleIK)
		::VrUpdateFirstPersonAnchor(false);
	OculusVR::RefreshQuestTrackedHandWorldPosesForRender();

	CMatrix desiredWorld[2];
	bool desiredValid[2] = { false, false };
	bool weaponSupportLocked[2] = { false, false };
	CVector physicalPitchAxis[2];
	bool physicalPitchAxisValid[2] = { false, false };

	const androidgame::PadInput &ikInput = androidgame::GetPadInput();
	const float handGrip[2] = {
		ClampF(ikInput.leftGrip, 0.0f, 1.0f),
		ClampF(ikInput.rightGrip, 0.0f, 1.0f)
	};

	for(int handIndex = 0; handIndex < 2; handIndex++){
		WristCalibration &cal = gWrist[handIndex];

		CMatrix raw;
		if(vehicleIK){
			if(!GetVehicleHandPresentationPose(handIndex, raw))
				continue;
		}else if(!GetFloatingHandPresentationPose(handIndex, raw))
			continue;

		weaponSupportLocked[handIndex] =
			OculusVR::ApplyTrackedWeaponSupportHandLock(
				handIndex, &raw);

		physicalPitchAxis[handIndex] = raw.GetRight();
		if(physicalPitchAxis[handIndex].MagnitudeSqr() > 1.0e-8f){
			physicalPitchAxis[handIndex].Normalise();
			physicalPitchAxisValid[handIndex] = true;
		}

		if(cal.valid)
			desiredWorld[handIndex] = ApplyCalibration(raw, cal);
		else
			desiredWorld[handIndex] =
				BuildDefaultHandPose(handIndex, raw);

		CaptureRigidWeaponLink(
			handIndex, desiredWorld[handIndex], raw);

		cal.lastPose = desiredWorld[handIndex];
		cal.lastPoseValid = true;
		desiredValid[handIndex] = true;
	}

	if(hier->numNodes <= 0 || hier->numNodes > 96)
		return;
	int parentOf[96];
	BuildParentTable(hier, parentOf);

	int solveOrder[2] = { 0, 1 };
	if(OculusVR::GetHeldWeaponSlot(1) >= 0 &&
	   OculusVR::GetHeldWeaponSlot(0) < 0){
		solveOrder[0] = 1;
		solveOrder[1] = 0;
	}
	for(int solveIndex = 0; solveIndex < 2; solveIndex++){
		const int handIndex = solveOrder[solveIndex];
		if(!desiredValid[handIndex])
			continue;

		if(weaponSupportLocked[handIndex] &&
		   OculusVR::GetHeldWeaponSlot(handIndex) < 0){
			CMatrix currentSupportPose;
			if(GetFloatingHandPresentationPose(handIndex, currentSupportPose) &&
			   OculusVR::ApplyTrackedWeaponSupportHandLock(
				   handIndex, &currentSupportPose, true)){
				WristCalibration &cal = gWrist[handIndex];
				if(cal.valid)
					desiredWorld[handIndex] =
						ApplyCalibration(currentSupportPose, cal);
				else
					desiredWorld[handIndex] =
						BuildDefaultHandPose(handIndex, currentSupportPose);
				CaptureRigidWeaponLink(
					handIndex, desiredWorld[handIndex], currentSupportPose);
			}
		}

		const bool pitchWeaponHand =
			physicalPitchAxisValid[handIndex] &&
			OculusVR::GetHeldWeaponSlot(handIndex) >= 0;

		if(SolveArm(hier, mats, parentOf,
		   arms[handIndex], handIndex,
		   desiredWorld[handIndex], visualBody,
		   physicalPitchAxis[handIndex], pitchWeaponHand,
		   handGrip[handIndex], weaponSupportLocked[handIndex])){
			RwMatrix &finalHand = mats[arms[handIndex].hand];
			RwMatrix &finalForearm = mats[arms[handIndex].forearm];
			gSolvedHandWorld[handIndex].GetPosition() =
				CVector(finalHand.pos);
			gSolvedHandWorld[handIndex].GetRight() =
				CVector(finalHand.right);
			gSolvedHandWorld[handIndex].GetUp() =
				CVector(finalHand.up);
			gSolvedHandWorld[handIndex].GetForward() =
				CVector(finalHand.at);
			OrthonormaliseBasis(gSolvedHandWorld[handIndex]);
			gSolvedHandValid[handIndex] = true;
			CVector forearmDir = CVector(finalHand.pos) - CVector(finalForearm.pos);
			if(forearmDir.MagnitudeSqr() > 1.0e-6f){
				forearmDir.Normalise();
				gSolvedForearmDir[handIndex] = forearmDir;
				gSolvedForearmValid[handIndex] = true;
			}else{
				gSolvedForearmValid[handIndex] = false;
			}
		}else{
			gSolvedHandValid[handIndex] = false;
			gSolvedForearmValid[handIndex] = false;
		}
	}
}

static void ApplyNonSkinned(CPed *ped, bool onFootIK, bool vehicleIK)
{
	(void)onFootIK;
	// Capture arm solve anchors from the native animated hierarchy before modifying frames
	for(int handIndex = 0; handIndex < 2; handIndex++){
		RwFrame *upperFrame = (handIndex == 0) ?
			(ped->m_pFrames[PED_UPPERARML] ? ped->m_pFrames[PED_UPPERARML]->frame : nil) :
			(ped->m_pFrames[PED_UPPERARMR] ? ped->m_pFrames[PED_UPPERARMR]->frame : nil);
		RwFrame *handFrame = (handIndex == 0) ?
			(ped->m_pFrames[PED_HANDL] ? ped->m_pFrames[PED_HANDL]->frame : nil) :
			(ped->m_pFrames[PED_HANDR] ? ped->m_pFrames[PED_HANDR]->frame : nil);
		if(!upperFrame || !handFrame)
			continue;
		RwFrame *forearmFrame = RwFrameGetParent(handFrame);
		if(!forearmFrame)
			continue;

		CaptureArmSolveAnchorExplicit(
			ped->GetMatrix(),
			*RwFrameGetLTM(upperFrame),
			*RwFrameGetLTM(forearmFrame),
			*RwFrameGetLTM(handFrame),
			handIndex);
	}

	CMatrix visualBody = ped->GetMatrix();
	const CVector nativeRoot = ped->GetPosition();
	CVector baseRoot = nativeRoot;
	if(gVehicleTransitionActive && ped->m_pFrames[PED_MID] != nil &&
	   ped->m_pFrames[PED_MID]->frame != nil && ped->GetClump() != nil){
		RwFrame *waistFrame = RwFrameGetParent(ped->m_pFrames[PED_MID]->frame);
		if(waistFrame != nil && waistFrame != RpClumpGetFrame(ped->GetClump())){
			const RwV3d &waistLocal = RwFrameGetMatrix(waistFrame)->pos;
			baseRoot = ped->GetMatrix() * CVector(waistLocal.x, waistLocal.y, waistLocal.z);
		}
	}
	visualBody.GetPosition() = baseRoot;

	if(!vehicleIK){
		CVector follow(0.0f, 0.0f, 0.0f);
		float eyePosRaw[3];
		float forwardRaw[3];
		float rightRaw[3];
		float upRaw[3];
		const bool hasEyePose =
			androidgame::VrGetViewBasis(eyePosRaw, rightRaw, upRaw, forwardRaw);
		if(hasEyePose){
			CVector up = visualBody.GetUp();
			up = Unit(up, CVector(0.0f, 0.0f, 1.0f));

			CVector forward = QuestBodyPosture::Heading(
				CVector(forwardRaw[0], forwardRaw[1], forwardRaw[2]),
				CVector(rightRaw[0], rightRaw[1], rightRaw[2]),
				up, visualBody.GetForward());
			if(forward.MagnitudeSqr() > 1.0e-8f){
				forward.Normalise();

				CVector right = CrossProduct(forward, up);
				if(right.MagnitudeSqr() > 1.0e-8f){
					right.Normalise();

					const float yawCorrection = DEGTORAD(-6.0f);
					const float cy = cosf(yawCorrection);
					const float sy = sinf(yawCorrection);

					CVector correctedForward = forward * cy + right * sy;
					correctedForward -= up * DotProduct(correctedForward, up);
					correctedForward = Unit(correctedForward, forward);

					CVector correctedRight = CrossProduct(correctedForward, up);
					correctedRight = Unit(correctedRight, right);
					up = CrossProduct(correctedRight, correctedForward);
					up.Normalise();

					visualBody.GetRight() = correctedRight;
					visualBody.GetUp() = up;
					visualBody.GetForward() = correctedForward;
				}
			}

			float anchorRaw[3];
			if(androidgame::VrGetOnFootBodyAnchor(anchorRaw)){
				const CVector eye(eyePosRaw[0], eyePosRaw[1], eyePosRaw[2]);
				const CVector anchor(anchorRaw[0], anchorRaw[1], anchorRaw[2]);
				CVector delta = eye - anchor;
				delta.z = 0.0f;

				const float horizontal = sqrtf(delta.x*delta.x + delta.y*delta.y);
				if(horizontal > 0.0001f){
					const float maxFollow = 2.0f;
					const float scale = (horizontal > maxFollow) ? (maxFollow / horizontal) : 1.0f;
					follow = CVector(delta.x * scale, delta.y * scale, 0.0f);
				}
			}
		}

		visualBody.GetPosition() = baseRoot + follow;

		const bool authoredButtonCrouch =
			ped->bIsDucking && !androidgame::VrPhysicalCrouchActive();
		const float physicalDrop = (!authoredButtonCrouch &&
			!gVehicleTransitionActive && !ped->bIsInTheAir &&
			ped->m_nPedState != PED_JUMP) ?
			androidgame::VrPhysicalCrouchDrop() : 0.0f;

		// Offset root clump frame in roomscale
		RwFrame *clumpFrame = RpClumpGetFrame(ped->GetClump());
		struct ClassicLegCapture {
			RwFrame *upper = nil, *lower = nil, *foot = nil;
			RwMatrix origUpper, origLower, origFoot;
			CVector hipPos, kneePos, footPos;
			float upperLen = 0.0f, lowerLen = 0.0f;
			bool valid = false;
		} classicLegs[2];
		bool solveClassicPhysicalCrouch = false;
		if(clumpFrame){
			if(!authoredButtonCrouch)
				AlignCrouchAxes(*RwFrameGetMatrix(clumpFrame),
					ped->GetMatrix(), visualBody);
			if(authoredButtonCrouch){
				RwFrame *leftHip = ped->m_pFrames[PED_UPPERLEGL] ?
					ped->m_pFrames[PED_UPPERLEGL]->frame : nil;
				RwFrame *rightHip = ped->m_pFrames[PED_UPPERLEGR] ?
					ped->m_pFrames[PED_UPPERLEGR]->frame : nil;
				CMatrix poseBody;
				if(leftHip && rightHip && BuildCrouchPoseBasis(
				   RwFrameGetLTM(leftHip)->pos, RwFrameGetLTM(rightHip)->pos,
				   visualBody, poseBody)){
					RwMatrix *root = RwFrameGetMatrix(clumpFrame);
					AlignCrouchAxes(*root, poseBody, visualBody);
				}
			}
			RwFrameGetMatrix(clumpFrame)->pos = nativeRoot + follow;
			RwFrameUpdateObjects(clumpFrame);

			// Continuous gradual physical IRL crouch for Classic non-skinned ped:
			// capture grounded leg frame lengths/contacts before lowering the pelvis,
			// lower clump/torso smoothly in proportion to real HMD drop, then bend
			// both knees via 2-bone analytical IK to keep feet on the ground.
			if(physicalDrop > 0.005f){
				float minLegLen = 10.0f;
				bool legsOk = true;
				for(int side = 0; side < 2; ++side){
					ClassicLegCapture &leg = classicLegs[side];
					leg.upper = (side == 0) ?
						(ped->m_pFrames[PED_UPPERLEGL] ? ped->m_pFrames[PED_UPPERLEGL]->frame : nil) :
						(ped->m_pFrames[PED_UPPERLEGR] ? ped->m_pFrames[PED_UPPERLEGR]->frame : nil);
					leg.foot = (side == 0) ?
						(ped->m_pFrames[PED_FOOTL] ? ped->m_pFrames[PED_FOOTL]->frame : nil) :
						(ped->m_pFrames[PED_FOOTR] ? ped->m_pFrames[PED_FOOTR]->frame : nil);
					leg.lower = leg.foot ? RwFrameGetParent(leg.foot) : nil;
					if(!leg.upper || !leg.lower || !leg.foot ||
					   leg.lower == leg.upper || RwFrameGetParent(leg.lower) != leg.upper){
						legsOk = false;
						break;
					}
					leg.origUpper = *RwFrameGetLTM(leg.upper);
					leg.origLower = *RwFrameGetLTM(leg.lower);
					leg.origFoot = *RwFrameGetLTM(leg.foot);
					leg.hipPos = CVector(leg.origUpper.pos);
					leg.kneePos = CVector(leg.origLower.pos);
					leg.footPos = CVector(leg.origFoot.pos);
					leg.upperLen = (leg.kneePos - leg.hipPos).Magnitude();
					leg.lowerLen = (leg.footPos - leg.kneePos).Magnitude();
					if(leg.upperLen < 0.05f || leg.lowerLen < 0.05f){
						legsOk = false;
						break;
					}
					const float totalLen = leg.upperLen + leg.lowerLen;
					if(totalLen < minLegLen)
						minLegLen = totalLen;
					leg.valid = true;
				}
				if(legsOk){
					const CVector up = Unit(visualBody.GetUp(), CVector(0.0f, 0.0f, 1.0f));
					const CVector fwd = Unit(visualBody.GetForward() -
						up * DotProduct(visualBody.GetForward(), up), CVector(0.0f, 1.0f, 0.0f));
					const float maxDrop = ClampF(minLegLen * 0.62f, 0.0f, 0.55f);
					const float appliedDrop = ClampF(physicalDrop, 0.0f, maxDrop);
					const CVector pelvisOffset =
						-up * appliedDrop - fwd * (appliedDrop * 0.12f);
					RwFrameGetMatrix(clumpFrame)->pos = nativeRoot + follow + pelvisOffset;
					RwFrameUpdateObjects(clumpFrame);
					visualBody.GetPosition() = baseRoot + follow + pelvisOffset;
					solveClassicPhysicalCrouch = true;
				}
			}

			// Classic non-skinned button crouch animations pitch the torso/neck
			// ~35-45cm forward from the root clump. Pull the crouched clump back
			// under the live VR eye so shoulders and hands stay aligned.
			if(authoredButtonCrouch && hasEyePose){
				RwFrame *headFrame = ped->m_pFrames[PED_HEAD] ?
					ped->m_pFrames[PED_HEAD]->frame : nil;
				if(headFrame){
					const CVector up = Unit(visualBody.GetUp(), CVector(0.0f, 0.0f, 1.0f));
					const CVector eye(eyePosRaw[0], eyePosRaw[1], eyePosRaw[2]);
					const CVector facing = QuestBodyPosture::Heading(
						CVector(forwardRaw[0], forwardRaw[1], forwardRaw[2]),
						CVector(rightRaw[0], rightRaw[1], rightRaw[2]),
						up, visualBody.GetForward());
					const CVector animatedHead(RwFrameGetLTM(headFrame)->pos);
					const CVector desiredNeck = eye - facing * 0.10f;
					CVector shift = desiredNeck - animatedHead;
					shift -= up * DotProduct(shift, up);
					const float horizSq = shift.MagnitudeSqr();
					if(horizSq > 0.75f * 0.75f)
						shift *= 0.75f / sqrtf(horizSq);
					RwFrameGetMatrix(clumpFrame)->pos = nativeRoot + follow + shift;
					RwFrameUpdateObjects(clumpFrame);
					visualBody.GetPosition() = baseRoot + follow + shift;
				}
			}
		}

		// Apply 2-bone analytical leg IK for Classic gradual physical crouch so
		// feet stay planted while knees bend forward smoothly with HMD depth.
		if(solveClassicPhysicalCrouch){
			const CVector up = Unit(visualBody.GetUp(), CVector(0.0f, 0.0f, 1.0f));
			const CVector fwd = Unit(visualBody.GetForward() -
				up * DotProduct(visualBody.GetForward(), up), CVector(0.0f, 1.0f, 0.0f));
			for(int side = 0; side < 2; ++side){
				const ClassicLegCapture &leg = classicLegs[side];
				if(!leg.valid) continue;
				const CVector newHip(RwFrameGetLTM(leg.upper)->pos);
				const CVector toFoot = leg.footPos - newHip;
				const float minDist = fabsf(leg.upperLen - leg.lowerLen) + 0.02f;
				const float maxDist = leg.upperLen + leg.lowerLen - 0.005f;
				const float dist = ClampF(toFoot.Magnitude(), minDist, maxDist);
				const CVector dir = Unit(toFoot, -up);
				const CVector solvedFoot = newHip + dir * dist;
				CVector pole = fwd - dir * DotProduct(fwd, dir);
				if(pole.MagnitudeSqr() < 1.0e-8f)
					pole = up - dir * DotProduct(up, dir);
				pole = Unit(pole, fwd);
				const float along = (leg.upperLen * leg.upperLen - leg.lowerLen * leg.lowerLen +
					dist * dist) / (2.0f * dist);
				const float height = sqrtf(ClampF(leg.upperLen * leg.upperLen - along * along,
					0.0f, leg.upperLen * leg.upperLen));
				const CVector solvedKnee = newHip + dir * along + pole * height;

				RwFrame *upperParent = RwFrameGetParent(leg.upper);
				if(upperParent){
					const CVector fromUpper = leg.kneePos - leg.hipPos;
					const CVector toUpper = solvedKnee - newHip;
					RwMatrix upperWorld = leg.origUpper;
					upperWorld.pos = newHip;
					upperWorld.right = QuestBodyPosture::Swing(leg.origUpper.right, fromUpper, toUpper);
					upperWorld.up = QuestBodyPosture::Swing(leg.origUpper.up, fromUpper, toUpper);
					upperWorld.at = QuestBodyPosture::Swing(leg.origUpper.at, fromUpper, toUpper);
					Orthonormalise(upperWorld);
					RwMatrix invParent, localUpper;
					rw::Matrix::invert(&invParent, RwFrameGetLTM(upperParent));
					rw::Matrix::mult(&localUpper, &upperWorld, &invParent);
					*RwFrameGetMatrix(leg.upper) = localUpper;
					RwFrameUpdateObjects(leg.upper);
				}

				const CVector fromLower = leg.footPos - leg.kneePos;
				const CVector toLower = solvedFoot - solvedKnee;
				RwMatrix lowerWorld = leg.origLower;
				lowerWorld.pos = solvedKnee;
				lowerWorld.right = QuestBodyPosture::Swing(leg.origLower.right, fromLower, toLower);
				lowerWorld.up = QuestBodyPosture::Swing(leg.origLower.up, fromLower, toLower);
				lowerWorld.at = QuestBodyPosture::Swing(leg.origLower.at, fromLower, toLower);
				Orthonormalise(lowerWorld);
				RwMatrix invUpper, localLower;
				rw::Matrix::invert(&invUpper, RwFrameGetLTM(leg.upper));
				rw::Matrix::mult(&localLower, &lowerWorld, &invUpper);
				*RwFrameGetMatrix(leg.lower) = localLower;
				RwFrameUpdateObjects(leg.lower);

				RwMatrix footWorld = leg.origFoot;
				footWorld.pos = solvedFoot;
				RwMatrix invLower, localFoot;
				rw::Matrix::invert(&invLower, RwFrameGetLTM(leg.lower));
				rw::Matrix::mult(&localFoot, &footWorld, &invLower);
				*RwFrameGetMatrix(leg.foot) = localFoot;
				RwFrameUpdateObjects(leg.foot);
			}
		}

		// Stabilize upper body (Smid and Storso) upright to visualBody so running/walking
		// animations do not lean the torso or neck forward into the player's view
		if(!authoredButtonCrouch){
			const CVector visualRoot = visualBody.GetPosition();
			const ClassicStandingAnatomy &classicStand = ResolveClassicStandingAnatomy(ped);
			RwFrame *midFrame = ped->m_pFrames[PED_MID] ? ped->m_pFrames[PED_MID]->frame : nil;
			RwFrame *headFrame = ped->m_pFrames[PED_HEAD] ? ped->m_pFrames[PED_HEAD]->frame : nil;
			RwFrame *torsoFrame = headFrame ? RwFrameGetParent(headFrame) : nil;

			if(midFrame && midFrame != torsoFrame){
				RwMatrix midWorld;
				midWorld.pos = visualRoot + FromBasisLocal(classicStand.midPosLocal, visualBody);
				midWorld.right = FromBasisLocal(CVector(0.0f, 1.0f, 0.0f), visualBody);
				midWorld.up = FromBasisLocal(CVector(0.0f, 0.0f, 1.0f), visualBody);
				midWorld.at = FromBasisLocal(CVector(-1.0f, 0.0f, 0.0f), visualBody);
				Orthonormalise(midWorld);

				RwFrame *midParent = RwFrameGetParent(midFrame);
				if(midParent){
					RwMatrix invParent;
					rw::Matrix::invert(&invParent, RwFrameGetLTM(midParent));
					RwMatrix localMid;
					rw::Matrix::mult(&localMid, &midWorld, &invParent);
					*RwFrameGetMatrix(midFrame) = localMid;
					RwFrameUpdateObjects(midFrame);
				}
			}

			if(torsoFrame){
				RwMatrix torsoWorld;
				torsoWorld.pos = visualRoot + FromBasisLocal(classicStand.torsoPosLocal, visualBody);
				torsoWorld.right = FromBasisLocal(CVector(0.0f, 1.0f, 0.0f), visualBody);
				torsoWorld.up = FromBasisLocal(CVector(0.0f, 0.0f, 1.0f), visualBody);
				torsoWorld.at = FromBasisLocal(CVector(-1.0f, 0.0f, 0.0f), visualBody);
				Orthonormalise(torsoWorld);

				RwFrame *torsoParent = RwFrameGetParent(torsoFrame);
				if(torsoParent){
					RwMatrix invParent;
					rw::Matrix::invert(&invParent, RwFrameGetLTM(torsoParent));
					RwMatrix localTorso;
					rw::Matrix::mult(&localTorso, &torsoWorld, &invParent);
					*RwFrameGetMatrix(torsoFrame) = localTorso;
					RwFrameUpdateObjects(torsoFrame);
				}
			}

			// When walking head bob is disabled, also lock the Classic head
			// frame to its standing torso-relative pose so walking/running
			// animation does not bobble or sway the head in PDA camera views.
			if(headFrame && !androidgame::VrHeadBobbingEnabled() &&
			   !ped->bIsInTheAir && ped->m_nPedState != PED_JUMP){
				const bool cleanStanding = !ped->bIsDucking && ped->bIsStanding &&
					ped->m_nMoveState <= PEDMOVE_STILL;
				if(!gClassicHeadLocalValid || (!gClassicHeadStandingCaptured && cleanStanding)){
					gClassicHeadLocal = *RwFrameGetMatrix(headFrame);
					gClassicHeadLocalValid = true;
					if(cleanStanding)
						gClassicHeadStandingCaptured = true;
				}
				if(gClassicHeadLocalValid){
					*RwFrameGetMatrix(headFrame) = gClassicHeadLocal;
					RwFrameUpdateObjects(headFrame);
				}
			}
		}
	}

	// Publish the vehicle anchor after the body/neck pose is ready, then
	// convert the controller sample once into that same frame. Carrying this
	// target again by the previous body delta makes free hands jump by speed*dt
	// (and drops that offset abruptly at the old two-metre carry cutoff).
	if(vehicleIK)
		::VrUpdateFirstPersonAnchor(false);
	OculusVR::RefreshQuestTrackedHandWorldPosesForRender();

	CMatrix desiredWorld[2];
	bool desiredValid[2] = { false, false };
	bool weaponSupportLocked[2] = { false, false };
	CVector physicalPitchAxis[2];
	bool physicalPitchAxisValid[2] = { false, false };

	for(int handIndex = 0; handIndex < 2; handIndex++){
		WristCalibration &cal = gWrist[handIndex];

		CMatrix raw;
		if(vehicleIK){
			if(!GetVehicleHandPresentationPose(handIndex, raw))
				continue;
		}else if(!GetFloatingHandPresentationPose(handIndex, raw))
			continue;

		weaponSupportLocked[handIndex] =
			OculusVR::ApplyTrackedWeaponSupportHandLock(
				handIndex, &raw);

		physicalPitchAxis[handIndex] = raw.GetRight();
		if(physicalPitchAxis[handIndex].MagnitudeSqr() > 1.0e-8f){
			physicalPitchAxis[handIndex].Normalise();
			physicalPitchAxisValid[handIndex] = true;
		}

		if(cal.valid)
			desiredWorld[handIndex] = ApplyCalibration(raw, cal);
		else
			desiredWorld[handIndex] =
				BuildDefaultHandPose(handIndex, raw);

		CaptureRigidWeaponLink(
			handIndex, desiredWorld[handIndex], raw);

		cal.lastPose = desiredWorld[handIndex];
		cal.lastPoseValid = true;
		desiredValid[handIndex] = true;
	}

	int solveOrder[2] = { 0, 1 };
	if(OculusVR::GetHeldWeaponSlot(1) >= 0 &&
	   OculusVR::GetHeldWeaponSlot(0) < 0){
		solveOrder[0] = 1;
		solveOrder[1] = 0;
	}

	for(int solveIndex = 0; solveIndex < 2; solveIndex++){
		const int handIndex = solveOrder[solveIndex];
		if(!desiredValid[handIndex])
			continue;

		RwFrame *upperFrame = (handIndex == 0) ?
			(ped->m_pFrames[PED_UPPERARML] ? ped->m_pFrames[PED_UPPERARML]->frame : nil) :
			(ped->m_pFrames[PED_UPPERARMR] ? ped->m_pFrames[PED_UPPERARMR]->frame : nil);
		RwFrame *handFrame = (handIndex == 0) ?
			(ped->m_pFrames[PED_HANDL] ? ped->m_pFrames[PED_HANDL]->frame : nil) :
			(ped->m_pFrames[PED_HANDR] ? ped->m_pFrames[PED_HANDR]->frame : nil);
		if(!upperFrame || !handFrame)
			continue;
		RwFrame *forearmFrame = RwFrameGetParent(handFrame);
		if(!forearmFrame)
			continue;

		RwMatrix upperMat = *RwFrameGetLTM(upperFrame);
		RwMatrix forearmMat = *RwFrameGetLTM(forearmFrame);
		RwMatrix handMat = *RwFrameGetLTM(handFrame);

		if(weaponSupportLocked[handIndex] &&
		   OculusVR::GetHeldWeaponSlot(handIndex) < 0){
			CMatrix currentSupportPose;
			if(GetFloatingHandPresentationPose(handIndex, currentSupportPose) &&
			   OculusVR::ApplyTrackedWeaponSupportHandLock(
				   handIndex, &currentSupportPose, true)){
				WristCalibration &cal = gWrist[handIndex];
				if(cal.valid)
					desiredWorld[handIndex] =
						ApplyCalibration(currentSupportPose, cal);
				else
					desiredWorld[handIndex] =
						BuildDefaultHandPose(handIndex, currentSupportPose);
				CaptureRigidWeaponLink(
					handIndex, desiredWorld[handIndex], currentSupportPose);
			}
		}

		const bool pitchWeaponHand =
			physicalPitchAxisValid[handIndex] &&
			OculusVR::GetHeldWeaponSlot(handIndex) >= 0;

		if(SolveArmMatrices(upperMat, forearmMat, handMat,
		   handIndex, desiredWorld[handIndex], visualBody,
		   physicalPitchAxis[handIndex], pitchWeaponHand,
		   weaponSupportLocked[handIndex])){

			// Apply solved world transforms back to the RwFrames in parent-to-child order
			RwFrame *upperParent = RwFrameGetParent(upperFrame);
			if(upperParent){
				RwMatrix invParent;
				rw::Matrix::invert(&invParent, RwFrameGetLTM(upperParent));
				RwMatrix localUpper;
				rw::Matrix::mult(&localUpper, &upperMat, &invParent);
				*RwFrameGetMatrix(upperFrame) = localUpper;
				RwFrameUpdateObjects(upperFrame);
			}

			RwMatrix invUpper;
			rw::Matrix::invert(&invUpper, RwFrameGetLTM(upperFrame));
			RwMatrix localForearm;
			rw::Matrix::mult(&localForearm, &forearmMat, &invUpper);
			*RwFrameGetMatrix(forearmFrame) = localForearm;
			RwFrameUpdateObjects(forearmFrame);

			RwMatrix invForearm;
			rw::Matrix::invert(&invForearm, RwFrameGetLTM(forearmFrame));
			RwMatrix localHand;
			rw::Matrix::mult(&localHand, &handMat, &invForearm);
			*RwFrameGetMatrix(handFrame) = localHand;
			RwFrameUpdateObjects(handFrame);

			gSolvedHandWorld[handIndex].GetPosition() = CVector(handMat.pos);
			gSolvedHandWorld[handIndex].GetRight() = CVector(handMat.right);
			gSolvedHandWorld[handIndex].GetUp() = CVector(handMat.up);
			gSolvedHandWorld[handIndex].GetForward() = CVector(handMat.at);
			OrthonormaliseBasis(gSolvedHandWorld[handIndex]);
			gSolvedHandValid[handIndex] = true;
			CVector forearmDir = CVector(handMat.pos) - CVector(forearmMat.pos);
			if(forearmDir.MagnitudeSqr() > 1.0e-6f){
				forearmDir.Normalise();
				gSolvedForearmDir[handIndex] = forearmDir;
				gSolvedForearmValid[handIndex] = true;
			}else{
				gSolvedForearmValid[handIndex] = false;
			}
		}else{
			gSolvedHandValid[handIndex] = false;
			gSolvedForearmValid[handIndex] = false;
		}
	}
}
#endif

struct RemotePedIkCache {
	int32 modelIndex = -1;
	ArmSolveAnchor arm[2]{};
	bool headValid = false;
	CVector headRightLocal{ 1.0f, 0.0f, 0.0f };
	CVector headUpLocal{ 0.0f, 1.0f, 0.0f };
	CVector headAtLocal{ 0.0f, 0.0f, 1.0f };
};

static std::unordered_map<CPed *, VrRemoteBodyIK::RemoteVrRigInput> gRemoteVrRigs;
static std::unordered_map<CPed *, RemotePedIkCache> gRemotePedIkCache;

void RegisterRemoteRig(CPed *ped, const VrRemoteBodyIK::RemoteVrRigInput &rig)
{
	if(ped == nil)
		return;
	gRemoteVrRigs[ped] = rig;
}

void UnregisterRemoteRig(CPed *ped)
{
	if(ped == nil)
		return;
	gRemoteVrRigs.erase(ped);
	gRemotePedIkCache.erase(ped);
}

void ClearRemoteRigs(void)
{
	gRemoteVrRigs.clear();
	gRemotePedIkCache.clear();
}

static void ApplyRelativeHeadRotation(RwMatrix &headWorld,
                                      const CVector &restRightBodyLocal,
                                      const CVector &restUpBodyLocal,
                                      const CVector &restAtBodyLocal,
                                      const CMatrix &bodyMat,
                                      const CVector &targetFwdWorld,
                                      const CVector &targetUpWorld)
{
	const CVector bodyFwd = Unit(bodyMat.GetForward(), CVector(0.0f, 1.0f, 0.0f));
	const CVector tFwd = Unit(targetFwdWorld, bodyFwd);
	const CVector restR = FromBasisLocal(restRightBodyLocal, bodyMat);
	const CVector restU = FromBasisLocal(restUpBodyLocal, bodyMat);
	const CVector restA = FromBasisLocal(restAtBodyLocal, bodyMat);

	// First swing bodyFwd -> tFwd, preserving the ped's authored .dff head bone convention.
	CVector r = SwingVector(bodyFwd, tFwd, restR, restU);
	CVector u = SwingVector(bodyFwd, tFwd, restU, restR);
	CVector a = SwingVector(bodyFwd, tFwd, restA, restR);

	// Then apply head roll around tFwd to align bodyUp -> targetUpWorld.
	const CVector swungUp = SwingVector(bodyFwd, tFwd, Unit(bodyMat.GetUp(), CVector(0.0f, 0.0f, 1.0f)), tFwd);
	CVector projCurUp = swungUp - tFwd * DotProduct(swungUp, tFwd);
	CVector projTgtUp = targetUpWorld - tFwd * DotProduct(targetUpWorld, tFwd);
	if(projCurUp.MagnitudeSqr() > 1e-6f && projTgtUp.MagnitudeSqr() > 1e-6f){
		projCurUp.Normalise();
		projTgtUp.Normalise();
		const float cosRoll = ClampF(DotProduct(projCurUp, projTgtUp), -1.0f, 1.0f);
		const float sinRoll = DotProduct(CrossProduct(projCurUp, projTgtUp), tFwd);
		const float rollAngle = atan2f(sinRoll, cosRoll);
		if(fabsf(rollAngle) > 1e-4f){
			r = RotateAroundAxis(r, tFwd, rollAngle);
			u = RotateAroundAxis(u, tFwd, rollAngle);
			a = RotateAroundAxis(a, tFwd, rollAngle);
		}
	}

	headWorld.right = r;
	headWorld.up = u;
	headWorld.at = a;
	Orthonormalise(headWorld);
}

static void ApplyRemote(CPed *ped, const VrRemoteBodyIK::RemoteVrRigInput &rig)
{
	if(ped == nil || !rig.active || ped->GetClump() == nil || VrRagdoll::Owns(ped))
		return;

	RemotePedIkCache &cache = gRemotePedIkCache[ped];
	if(cache.modelIndex != ped->GetModelIndex()){
		cache = RemotePedIkCache();
		cache.modelIndex = ped->GetModelIndex();
	}

	CMatrix visualBody = ped->GetMatrix();
	const bool isSkinned = IsClumpSkinned(ped->GetClump());

	VrRemoteBodyIK::Vec3 headR{}, headF{}, headU{};
	VrRemoteBodyIK::QuatToBasis(rig.headWorldRot, headR, headF, headU);
	const CVector headFwdWorld(headF.x, headF.y, headF.z);
	const CVector headUpWorld(headU.x, headU.y, headU.z);

	if(isSkinned){
#ifdef PED_SKIN
		RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(ped->GetClump());
		RwMatrix *mats = hier ? RpHAnimHierarchyGetMatrixArray(hier) : nil;
		if(hier == nil || mats == nil)
			return;

		const int headIdx = RpHAnimIDGetIndex(hier, BONE_head);
		if(headIdx >= 0 && headIdx < hier->numNodes){
			RwMatrix &hm = mats[headIdx];
			if(!cache.headValid){
				cache.headRightLocal = ToBasisLocal(hm.right, visualBody);
				cache.headUpLocal = ToBasisLocal(hm.up, visualBody);
				cache.headAtLocal = ToBasisLocal(hm.at, visualBody);
				cache.headValid = true;
			}
			ApplyRelativeHeadRotation(hm, cache.headRightLocal, cache.headUpLocal, cache.headAtLocal,
				visualBody, headFwdWorld, headUpWorld);
		}

		for(int handIndex = 0; handIndex < 2; ++handIndex){
			const auto &handTarget = (handIndex == 0) ? rig.leftHand : rig.rightHand;
			if(!handTarget.valid)
				continue;
			ArmBones b{};
			if(!ResolveArm(hier, handIndex == 0, b))
				continue;

			CaptureArmSolveAnchorInto(cache.arm[handIndex], visualBody,
				mats[b.upper], mats[b.forearm], mats[b.hand]);

			VrRemoteBodyIK::Vec3 hr{}, hf{}, hu{};
			VrRemoteBodyIK::QuatToBasis(handTarget.worldRot, hr, hf, hu);
			const CVector handPos(handTarget.worldPos.x, handTarget.worldPos.y, handTarget.worldPos.z);
			const CVector handR(hr.x, hr.y, hr.z);
			const CVector handF(hf.x, hf.y, hf.z);
			const CVector handU(hu.x, hu.y, hu.z);
			const bool holdingWeaponOnThisHand =
				(handTarget.propKind == static_cast<uint8_t>(lcvr::net::VrHandPropKind::Weapon)) ||
				(handIndex == 1 && ped->m_pWeaponModel != nil);
			CMatrix desiredHand;
			if(holdingWeaponOnThisHand){
				// GTA III weapon DFFs on PED_HANDR / PED_HANDL have:
				//   RwMatrix::right (DFF +X) = barrel forward (+weaponF)
				//   RwMatrix::at    (DFF +Z) = weapon top/scope (+weaponU)
				//   RwMatrix::up    (DFF +Y) = Cross(at, right) = Cross(weaponU, weaponF) = -weaponR
				// SolveArmMatricesWithAnchor copies GetRight->right, GetUp->up, GetForward->at,
				// and Orthonormalise computes up = Cross(at, right) = -weaponR (det = +1).
				CVector weaponPos = handPos;
				CVector weaponR = handR;
				CVector weaponF = handF;
				CVector weaponU = handU;
				if(rig.heldWeapon.valid && rig.heldWeapon.handIndex == static_cast<uint8_t>(handIndex)){
					VrRemoteBodyIK::Vec3 wr{}, wf{}, wu{};
					VrRemoteBodyIK::QuatToBasis(rig.heldWeapon.worldRot, wr, wf, wu);
					weaponPos = CVector(rig.heldWeapon.worldPos.x, rig.heldWeapon.worldPos.y, rig.heldWeapon.worldPos.z);
					weaponR = CVector(wr.x, wr.y, wr.z);
					weaponF = CVector(wf.x, wf.y, wf.z);
					weaponU = CVector(wu.x, wu.y, wu.z);
				}
				desiredHand.GetPosition() = weaponPos;
				desiredHand.GetRight() = weaponF;
				desiredHand.GetUp() = -weaponR;
				desiredHand.GetForward() = weaponU;
			}else{
				CMatrix rawHand;
				rawHand.GetPosition() = handPos;
				rawHand.GetRight() = handR;
				rawHand.GetForward() = handF;
				rawHand.GetUp() = handU;
				OrthonormaliseBasis(rawHand);
				desiredHand = BuildDefaultHandPose(handIndex, rawHand);
			}
			SolveArmMatricesWithAnchor(cache.arm[handIndex],
				mats[b.upper], mats[b.forearm], mats[b.hand],
				handIndex, desiredHand, visualBody, handR, false, holdingWeaponOnThisHand);
		}
#endif
		return;
	}

	// PC Classic rigid clump hierarchy:
	// 1. Reset clump root to ped->GetMatrix() (+ crouch pelvis drop) so prior frame overrides never drift.
	RwFrame *clumpFrame = RpClumpGetFrame(ped->GetClump());
	if(clumpFrame != nil){
		RwFrameGetMatrix(clumpFrame)->right = ped->GetRight();
		RwFrameGetMatrix(clumpFrame)->up = ped->GetForward();
		RwFrameGetMatrix(clumpFrame)->at = ped->GetUp();
		CVector rootPos = ped->GetPosition();
		if(rig.crouchFraction > 0.02f && !rig.inVehicle){
			const float drop = ClampF(rig.crouchFraction * 0.34f, 0.0f, 0.34f);
			rootPos -= ped->GetUp() * drop;
		}
		RwFrameGetMatrix(clumpFrame)->pos = rootPos;
		RwFrameUpdateObjects(clumpFrame);
		visualBody.GetPosition() = rootPos;
	}

	// 2. Stabilize Smid and Storso upright to visualBody (matching ApplyNonSkinned) before head & arm IK.
	RwFrame *midFrame = ped->m_pFrames[PED_MID] ? ped->m_pFrames[PED_MID]->frame : nil;
	RwFrame *headFrame = ped->m_pFrames[PED_HEAD] ? ped->m_pFrames[PED_HEAD]->frame : nil;
	RwFrame *torsoFrame = headFrame ? RwFrameGetParent(headFrame) : nil;
	const CVector visualRoot = visualBody.GetPosition();
	const ClassicStandingAnatomy &classicStand = ResolveClassicStandingAnatomy(ped);

	if(midFrame && midFrame != torsoFrame){
		RwFrame *midParent = RwFrameGetParent(midFrame);
		if(midParent){
			RwMatrix midWorld;
			midWorld.pos = visualRoot + FromBasisLocal(classicStand.midPosLocal, visualBody);
			midWorld.right = FromBasisLocal(CVector(0.0f, 1.0f, 0.0f), visualBody);
			midWorld.up = FromBasisLocal(CVector(0.0f, 0.0f, 1.0f), visualBody);
			midWorld.at = FromBasisLocal(CVector(-1.0f, 0.0f, 0.0f), visualBody);
			Orthonormalise(midWorld);
			RwMatrix invParent, localMid;
			rw::Matrix::invert(&invParent, RwFrameGetLTM(midParent));
			rw::Matrix::mult(&localMid, &midWorld, &invParent);
			*RwFrameGetMatrix(midFrame) = localMid;
			RwFrameUpdateObjects(midFrame);
		}
	}

	if(torsoFrame){
		RwFrame *torsoParent = RwFrameGetParent(torsoFrame);
		if(torsoParent){
			RwMatrix torsoWorld;
			torsoWorld.pos = visualRoot + FromBasisLocal(classicStand.torsoPosLocal, visualBody);
			torsoWorld.right = FromBasisLocal(CVector(0.0f, 1.0f, 0.0f), visualBody);
			torsoWorld.up = FromBasisLocal(CVector(0.0f, 0.0f, 1.0f), visualBody);
			torsoWorld.at = FromBasisLocal(CVector(-1.0f, 0.0f, 0.0f), visualBody);
			Orthonormalise(torsoWorld);
			RwMatrix invParent, localTorso;
			rw::Matrix::invert(&invParent, RwFrameGetLTM(torsoParent));
			rw::Matrix::mult(&localTorso, &torsoWorld, &invParent);
			*RwFrameGetMatrix(torsoFrame) = localTorso;
			RwFrameUpdateObjects(torsoFrame);
		}
	}

	// 3. Rotate head frame relative to its authored rest basis in torso space.
	if(headFrame != nil && torsoFrame != nil){
		RwMatrix headWorld = *RwFrameGetLTM(headFrame);
		if(!cache.headValid){
			cache.headRightLocal = ToBasisLocal(headWorld.right, visualBody);
			cache.headUpLocal = ToBasisLocal(headWorld.up, visualBody);
			cache.headAtLocal = ToBasisLocal(headWorld.at, visualBody);
			cache.headValid = true;
		}
		ApplyRelativeHeadRotation(headWorld, cache.headRightLocal, cache.headUpLocal, cache.headAtLocal,
			visualBody, headFwdWorld, headUpWorld);
		RwMatrix invTorso, localHead;
		rw::Matrix::invert(&invTorso, RwFrameGetLTM(torsoFrame));
		rw::Matrix::mult(&localHead, &headWorld, &invTorso);
		*RwFrameGetMatrix(headFrame) = localHead;
		RwFrameUpdateObjects(headFrame);
	}

	// 4. Solve both arms via SwingVector + BuildDefaultHandPose and commit parent-to-child RwFrame matrices.
	for(int handIndex = 0; handIndex < 2; ++handIndex){
		const auto &handTarget = (handIndex == 0) ? rig.leftHand : rig.rightHand;
		if(!handTarget.valid)
			continue;
		RwFrame *upperFrame = (handIndex == 0) ?
			(ped->m_pFrames[PED_UPPERARML] ? ped->m_pFrames[PED_UPPERARML]->frame : nil) :
			(ped->m_pFrames[PED_UPPERARMR] ? ped->m_pFrames[PED_UPPERARMR]->frame : nil);
		RwFrame *handFrame = (handIndex == 0) ?
			(ped->m_pFrames[PED_HANDL] ? ped->m_pFrames[PED_HANDL]->frame : nil) :
			(ped->m_pFrames[PED_HANDR] ? ped->m_pFrames[PED_HANDR]->frame : nil);
		if(upperFrame == nil || handFrame == nil)
			continue;
		RwFrame *forearmFrame = RwFrameGetParent(handFrame);
		if(forearmFrame == nil)
			continue;

		RwMatrix upperMat = *RwFrameGetLTM(upperFrame);
		RwMatrix forearmMat = *RwFrameGetLTM(forearmFrame);
		RwMatrix handMat = *RwFrameGetLTM(handFrame);

		CaptureArmSolveAnchorInto(cache.arm[handIndex], visualBody, upperMat, forearmMat, handMat);

		VrRemoteBodyIK::Vec3 hr{}, hf{}, hu{};
		VrRemoteBodyIK::QuatToBasis(handTarget.worldRot, hr, hf, hu);
		const CVector handPos(handTarget.worldPos.x, handTarget.worldPos.y, handTarget.worldPos.z);
		const CVector handR(hr.x, hr.y, hr.z);
		const CVector handF(hf.x, hf.y, hf.z);
		const CVector handU(hu.x, hu.y, hu.z);
		const bool holdingWeaponOnThisHand =
			(handTarget.propKind == static_cast<uint8_t>(lcvr::net::VrHandPropKind::Weapon)) ||
			(handIndex == 1 && ped->m_pWeaponModel != nil);
		CMatrix desiredHand;
		if(holdingWeaponOnThisHand){
			// GTA III weapon DFFs on PED_HANDR / PED_HANDL have:
			//   RwMatrix::right (DFF +X) = barrel forward (+weaponF)
			//   RwMatrix::at    (DFF +Z) = weapon top/scope (+weaponU)
			//   RwMatrix::up    (DFF +Y) = Cross(at, right) = Cross(weaponU, weaponF) = -weaponR
			// SolveArmMatricesWithAnchor copies GetRight->right, GetUp->up, GetForward->at,
			// and Orthonormalise computes up = Cross(at, right) = -weaponR (det = +1).
			CVector weaponPos = handPos;
			CVector weaponR = handR;
			CVector weaponF = handF;
			CVector weaponU = handU;
			if(rig.heldWeapon.valid && rig.heldWeapon.handIndex == static_cast<uint8_t>(handIndex)){
				VrRemoteBodyIK::Vec3 wr{}, wf{}, wu{};
				VrRemoteBodyIK::QuatToBasis(rig.heldWeapon.worldRot, wr, wf, wu);
				weaponPos = CVector(rig.heldWeapon.worldPos.x, rig.heldWeapon.worldPos.y, rig.heldWeapon.worldPos.z);
				weaponR = CVector(wr.x, wr.y, wr.z);
				weaponF = CVector(wf.x, wf.y, wf.z);
				weaponU = CVector(wu.x, wu.y, wu.z);
			}
			desiredHand.GetPosition() = weaponPos;
			desiredHand.GetRight() = weaponF;
			desiredHand.GetUp() = -weaponR;
			desiredHand.GetForward() = weaponU;
		}else{
			CMatrix rawHand;
			rawHand.GetPosition() = handPos;
			rawHand.GetRight() = handR;
			rawHand.GetForward() = handF;
			rawHand.GetUp() = handU;
			OrthonormaliseBasis(rawHand);
			desiredHand = BuildDefaultHandPose(handIndex, rawHand);
		}
		if(!SolveArmMatricesWithAnchor(cache.arm[handIndex], upperMat, forearmMat, handMat,
			handIndex, desiredHand, visualBody, handR, false, holdingWeaponOnThisHand))
			continue;

		RwFrame *upperParent = RwFrameGetParent(upperFrame);
		if(upperParent){
			RwMatrix invParent, localUpper;
			rw::Matrix::invert(&invParent, RwFrameGetLTM(upperParent));
			rw::Matrix::mult(&localUpper, &upperMat, &invParent);
			*RwFrameGetMatrix(upperFrame) = localUpper;
			RwFrameUpdateObjects(upperFrame);
		}

		RwMatrix invUpper, localForearm;
		rw::Matrix::invert(&invUpper, RwFrameGetLTM(upperFrame));
		rw::Matrix::mult(&localForearm, &forearmMat, &invUpper);
		*RwFrameGetMatrix(forearmFrame) = localForearm;
		RwFrameUpdateObjects(forearmFrame);

		RwMatrix invForearm, localHand;
		rw::Matrix::invert(&invForearm, RwFrameGetLTM(forearmFrame));
		rw::Matrix::mult(&localHand, &handMat, &invForearm);
		*RwFrameGetMatrix(handFrame) = localHand;
		RwFrameUpdateObjects(handFrame);
	}
}

void Apply(CPed *ped)
{
#if !(defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))) || !defined(GTA_VR_WEAPONS)
	(void)ped;
	return;
#else
	if(ped == nil)
		return;
	if(!ped->IsPlayer()){
		auto it = gRemoteVrRigs.find(ped);
		if(it != gRemoteVrRigs.end())
			ApplyRemote(ped, it->second);
		return;
	}

	struct SelfieCaptureGuard {
		CPed *ped;
		~SelfieCaptureGuard() { CaptureSelfieSkinnedPose(ped); }
	} selfieCaptureGuard{ ped };

	// If riding as a multiplayer passenger, purge any ANIM_STD_IDLE / PED_FALL
	// injected by CPlayerPed::ProcessControl during CGame::Process() and lock
	// the seated skeleton to the live post-physics vehicle BEFORE CaptureNativeCameraHead.
	if(NetGameSession::IsLocalPlayerPassenger())
		NetGameSession::RefreshLocalPassengerPreRenderPose(ped);

	// CPed::PreRender has just rebuilt native/ragdoll matrices. Refresh even
	// when body IK is disabled, a vehicle transition owns the body, or the
	// player is knocked down. Resetting IK must not discard this camera pose.
	CaptureNativeCameraHead(ped);

	if(VrRagdoll::Owns(ped)){
		Reset();
		return;
	}

	const bool isSkinned = ped->GetClump() != nil && IsClumpSkinned(ped->GetClump());
	if(ped->GetClump() != nil && !isSkinned){
		RwFrame *clumpFrame = RpClumpGetFrame(ped->GetClump());
		if(clumpFrame != nil){
			// Discard the previous visual yaw before resolving this frame's
			// pose, including when gameplay/IK stops owning the skeleton.
			RwFrameGetMatrix(clumpFrame)->right = ped->GetRight();
			RwFrameGetMatrix(clumpFrame)->up = ped->GetForward();
			RwFrameGetMatrix(clumpFrame)->at = ped->GetUp();
			RwFrameGetMatrix(clumpFrame)->pos = ped->GetPosition();
			RwFrameUpdateObjects(clumpFrame);
		}
	}

	// The non-skinned clump root above must first lose its previous roomscale
	// offset and visual yaw. Leave native bones untouched and clear caches for recovery.
	if(!BodyIKGameplayContext()){
		Reset();
		return;
	}

	if(gVehicleTransitionActive && isSkinned){
		gSolvedHandValid[0] = false;
		gSolvedHandValid[1] = false;
		gSolvedForearmValid[0] = false;
		gSolvedForearmValid[1] = false;
		gRigidWeaponLink[0] = RigidWeaponHandLink();
		gRigidWeaponLink[1] = RigidWeaponHandLink();
		return;
	}

	const bool mpPassenger = NetGameSession::IsLocalPlayerPassenger();
	const bool mpPaxTransition = NetGameSession::IsLocalPassengerTransitioning();
	const bool onFootIK =
		!mpPassenger && Enabled() && (OculusVR::IsQuestFirstPersonOnFoot() ||
		              (::gVrFirstPersonActive && gVehicleTransitionActive));
	const bool vehicleIK =
		!onFootIK && !mpPaxTransition && VehicleEnabled() && ::gVrFirstPersonActive &&
		((ped->InVehicle() && ped->m_pMyVehicle != nil) || mpPassenger);
	if(!onFootIK && !vehicleIK)
		return;

	if(gLastPlayer != ped || gLastClump != ped->GetClump()){
		Reset();
		gLastPlayer = ped;
		gLastClump = ped->GetClump();
	}

	EnsureBakedCalibration();

	// PreRender runs before the final camera setup. On foot, publish the
	// current player anchor before solving either wrist: otherwise the gun
	// inherits the previous camera position while the eyes use this frame.
	// Vehicle anchors are published inside each solver after its body/neck
	// pose is ready. Neither path advances refreshed targets by a body delta.
	if(onFootIK)
		::VrUpdateFirstPersonAnchor(false);

	gSolvedHandValid[0] = false;
	gSolvedHandValid[1] = false;
	gSolvedForearmValid[0] = false;
	gSolvedForearmValid[1] = false;

	if(isSkinned){
		ApplySkinned(ped, onFootIK, vehicleIK);
	}else{
		ApplyNonSkinned(ped, onFootIK, vehicleIK);
	}
#endif
}

bool HasSelfieSkinnedPose(CPed *ped)
{
#ifdef PED_SKIN
	if(ped == nil || !ped->IsPlayer() || ped != gSelfiePosePed ||
	   ped->GetClump() == nil || ped->GetClump() != gSelfiePoseClump ||
	   gSelfiePoseFrame != CTimer::GetFrameCounter() ||
	   gSelfiePoseCount <= 0 || !IsClumpSkinned(ped->GetClump()))
		return false;
	RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(ped->GetClump());
	RwMatrix *matrices = hier ? RpHAnimHierarchyGetMatrixArray(hier) : nil;
	return hier != nil && matrices != nil && hier->numNodes == gSelfiePoseCount;
#else
	(void)ped;
	return false;
#endif
}

bool BeginSelfieSkinnedPose(CPed *ped)
{
#ifdef PED_SKIN
	if(gSelfieBackupActive || !HasSelfieSkinnedPose(ped))
		return false;
	RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(ped->GetClump());
	RwMatrix *matrices = hier ? RpHAnimHierarchyGetMatrixArray(hier) : nil;
	if(hier == nil || matrices == nil || hier->numNodes != gSelfiePoseCount)
		return false;
	const size_t bytes = (size_t)gSelfiePoseCount * sizeof(RwMatrix);
	memcpy(gSelfieBackupMatrices, matrices, bytes);
	memcpy(matrices, gSelfiePoseMatrices, bytes);
	gSelfieBackupActive = true;
	return true;
#else
	(void)ped;
	return false;
#endif
}

void EndSelfieSkinnedPose(CPed *ped)
{
#ifdef PED_SKIN
	if(!gSelfieBackupActive || ped == nil || ped->GetClump() == nil ||
	   !IsClumpSkinned(ped->GetClump())) {
		gSelfieBackupActive = false;
		return;
	}
	RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(ped->GetClump());
	RwMatrix *matrices = hier ? RpHAnimHierarchyGetMatrixArray(hier) : nil;
	if(hier != nil && matrices != nil && hier->numNodes == gSelfiePoseCount) {
		memcpy(matrices, gSelfieBackupMatrices,
			(size_t)gSelfiePoseCount * sizeof(RwMatrix));
	}
	gSelfieBackupActive = false;
#else
	(void)ped;
	gSelfieBackupActive = false;
#endif
}
}
