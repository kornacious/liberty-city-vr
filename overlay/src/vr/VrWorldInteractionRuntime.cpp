#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "VrWorldInteractionRuntime.h"
#include "VrWorldInteraction.h"
#include "VrRagdoll.h"
#include "VrHapticProfiles.h"
#include "android.h"
#include "Pickups.h"
#include "Pools.h"
#include "Ped.h"
#include "PlayerPed.h"
#include "World.h"
#include "Timer.h"
#include "DMAudio.h"
#include "CutsceneMgr.h"
#include "Frontend.h"
#include "Camera.h"
#include "Object.h"
#include <algorithm>
#include <cmath>

extern CVehicle *FindPlayerVehicle(void);

namespace VrWorldInteractionRuntime {
namespace {

static bool gPrevGrip[2] = {};
static uint32 gLastShoveMs[2] = {};
static bool gRagdollGrabbed[2] = {};

struct ShoveStroke {
	bool valid = false;
	CVector prevPos = CVector(0.0f, 0.0f, 0.0f);
	CVector dir = CVector(0.0f, 0.0f, 0.0f);
	float travel = 0.0f;
	uint32 lastMs = 0;
};
static ShoveStroke gShoveStroke[2] = {};

static void
UpdateShoveStroke(int hand, bool active, const CVector &handPos,
                  const CVector &relVel, const CVector &playerVel, uint32 nowMs)
{
	ShoveStroke &s = gShoveStroke[hand];
	if(!active){
		s = ShoveStroke();
		return;
	}
	if(!s.valid || nowMs <= s.lastMs || nowMs - s.lastMs > 120u){
		s = ShoveStroke();
		s.valid = true;
		s.prevPos = handPos;
		s.lastMs = nowMs;
		return;
	}
	const float dt = (float)(nowMs - s.lastMs) * 0.001f;
	const CVector relStep = (handPos - s.prevPos) - playerVel * dt;
	const float stepLen = relStep.Magnitude();
	const float relSpeed = relVel.Magnitude();
	if(relSpeed >= 0.65f && stepLen > 0.002f && stepLen < 0.50f){
		const CVector stepDir = relStep * (1.0f / stepLen);
		if(s.travel > 0.001f && DotProduct(stepDir, s.dir) > 0.35f){
			s.travel = Min(0.60f, s.travel + stepLen);
			CVector blended = s.dir * 0.65f + stepDir * 0.35f;
			const float bLen = blended.Magnitude();
			s.dir = bLen > 1e-4f ? blended * (1.0f / bLen) : stepDir;
		}else{
			s.travel = stepLen;
			s.dir = stepDir;
		}
	}else if(relSpeed < 0.45f){
		s.travel *= Max(0.0f, 1.0f - dt * 10.0f);
		if(s.travel < 0.005f)
			s.travel = 0.0f;
	}
	s.prevPos = handPos;
	s.lastMs = nowMs;
}

static CVector
ComputePushDirection(const CVector &fromPos, const CVector &chestPos, const CVector &playerPos)
{
	CVector dir = chestPos - fromPos;
	dir.z = 0.0f;
	float lenSq = dir.MagnitudeSqr();
	if(lenSq < 0.04f * 0.04f){
		dir = chestPos - playerPos;
		dir.z = 0.0f;
		lenSq = dir.MagnitudeSqr();
	}
	if(lenSq > 1e-5f)
		return dir * (1.0f / Sqrt(lenSq));
	return CVector(0.0f, 0.0f, 0.0f);
}

static bool
ApplyPedShove(CPlayerPed *player, CPed *ped, const CVector &contactPos,
              const CVector &shoveVel, float hapticIntensity,
              int handA, int handB, uint32 nowMs)
{
	bool applied = VrRagdoll::ApplyHandShove(ped, contactPos, shoveVel);
	if(!applied && !VrRagdoll::IsEnabled() && ped->IsPedInControl()){
		// Fallback when Verlet ragdolls are turned OFF: trigger native fall + push.
		ped->SetFall(1600, ANIM_STD_KO_FRONT, false);
		CVector dir = shoveVel;
		dir.z = Max(0.15f, dir.z);
		dir.Normalise();
		const float speed = shoveVel.Magnitude();
		ped->ApplyMoveForce(dir * Min(6.5f, speed * 1.4f));
		applied = true;
	}
	if(!applied)
		return false;
	gLastShoveMs[handA] = nowMs;
	gShoveStroke[handA].travel = 0.0f;
	androidgame::TriggerHapticEvent(handA, VrHapticProfiles::HAPTIC_WEAPON_MEDIUM, hapticIntensity);
	if(handB >= 0 && handB != handA){
		gLastShoveMs[handB] = nowMs;
		gShoveStroke[handB].travel = 0.0f;
		androidgame::TriggerHapticEvent(handB, VrHapticProfiles::HAPTIC_WEAPON_MEDIUM, hapticIntensity);
	}
	DMAudio.PlayOneShot(player->m_audioEntityId, SOUND_WEAPON_BAT_ATTACK, 0.0f);
	return true;
}

static void
TryHandGrabPickups(CPlayerPed *player, int hand, const CVector &handPos, bool gripEdge)
{
	if(!gripEdge || !player)
		return;
	for(uint32 i = 0; i < NUMPICKUPS; ++i){
		CPickup &p = CPickups::aPickUps[i];
		if(p.m_eType == PICKUP_NONE || p.m_bRemoved || p.m_pObject == nil)
			continue;
		// Never hand-grab armed/inactive mines.
		if(p.m_eType >= PICKUP_MINE_INACTIVE && p.m_eType <= PICKUP_NAUTICAL_MINE_ARMED)
			continue;
		const CVector pos = p.m_pObject->GetPosition();
		const float dist = (handPos - pos).Magnitude();
		if(!VrWorldInteraction::ShouldPickupHandGrab(true, dist))
			continue;
		// Temporarily satisfy CPickup::Update proximity if the player's outstretched
		// hand reaches slightly further than the center capsule check.
		const CVector savedPlayerPos = player->GetPosition();
		const bool needsReach = (savedPlayerPos - pos).MagnitudeSqr() > 1.44f &&
		                        (savedPlayerPos - pos).MagnitudeSqr() <= 4.0f;
		if(needsReach)
			player->GetMatrix().GetPosition() = pos;
		const bool collected = p.Update(player, nil, CWorld::PlayerInFocus);
		if(needsReach)
			player->GetMatrix().GetPosition() = savedPlayerPos;
		if(collected){
			CPickups::AddToCollectedPickupsArray((int32)i);
			androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_HOLSTER_SNAP, 0.95f);
			return;
		}
	}
}

static bool
TryTwoHandPedShove(CPlayerPed *player, const CVector handPos[2],
                   const CVector relVel[2], uint32 nowMs)
{
	if(!player || nowMs - gLastShoveMs[0] < 480u || nowMs - gLastShoveMs[1] < 480u)
		return false;
	if(relVel[0].MagnitudeSqr() < 1.6f * 1.6f || relVel[1].MagnitudeSqr() < 1.6f * 1.6f)
		return false;
	CPedPool *pool = CPools::GetPedPool();
	if(!pool)
		return false;
	const CVector playerPos = player->GetPosition();
	const CVector midPos = (handPos[0] + handPos[1]) * 0.5f;
	const CVector strokeVec0 = gShoveStroke[0].dir * gShoveStroke[0].travel;
	const CVector strokeVec1 = gShoveStroke[1].dir * gShoveStroke[1].travel;
	const int poolSize = pool->GetSize();
	for(int i = 0; i < poolSize; ++i){
		CPed *ped = pool->GetSlot(i);
		if(!ped || ped == player || ped->IsPlayer() || ped->bInVehicle || ped->bIsInWater)
			continue;
		if(ped->CharCreatedBy != RANDOM_CHAR || ped->DyingOrDead())
			continue;
		const CVector chest = ped->GetPosition() + CVector(0.0f, 0.0f, 0.25f);
		const float distL = (handPos[0] - chest).Magnitude();
		const float distR = (handPos[1] - chest).Magnitude();
		if(distL > 0.52f || distR > 0.52f)
			continue;
		const CVector pushDir = ComputePushDirection(midPos, chest, playerPos);
		if(pushDir.MagnitudeSqr() < 0.5f)
			continue;
		const float pushL = DotProduct(relVel[0], pushDir);
		const float pushR = DotProduct(relVel[1], pushDir);
		const float combinedTravel =
			Max(0.0f, DotProduct(strokeVec0, pushDir)) +
			Max(0.0f, DotProduct(strokeVec1, pushDir));
		if(!VrWorldInteraction::ShouldTriggerTwoHandShove(pushL, pushR, distL, distR, combinedTravel))
			continue;
		const float combinedPush = pushL + pushR;
		CVector shoveVel = (relVel[0] + relVel[1]) * 0.85f;
		if(shoveVel.Magnitude() < 3.2f)
			shoveVel = pushDir * Max(3.2f, combinedPush * 0.85f);
		const float haptic = std::clamp((combinedPush - 3.2f) / 3.5f, 0.55f, 1.0f);
		if(ApplyPedShove(player, ped, midPos, shoveVel, haptic, 0, 1, nowMs))
			return true;
	}
	return false;
}

static void
TryOpenHandPedShove(CPlayerPed *player, int hand, const CVector &handPos,
                    const CVector &relVel, uint32 nowMs)
{
	if(!player || nowMs - gLastShoveMs[hand] < 480u)
		return;
	if(relVel.MagnitudeSqr() < 3.4f * 3.4f)
		return;
	CPedPool *pool = CPools::GetPedPool();
	if(!pool)
		return;
	const CVector playerPos = player->GetPosition();
	const CVector strokeVec = gShoveStroke[hand].dir * gShoveStroke[hand].travel;
	const int poolSize = pool->GetSize();
	for(int i = 0; i < poolSize; ++i){
		CPed *ped = pool->GetSlot(i);
		if(!ped || ped == player || ped->IsPlayer() || ped->bInVehicle || ped->bIsInWater)
			continue;
		if(ped->CharCreatedBy != RANDOM_CHAR || ped->DyingOrDead())
			continue;
		const CVector chest = ped->GetPosition() + CVector(0.0f, 0.0f, 0.25f);
		const float dist = (handPos - chest).Magnitude();
		if(dist > 0.38f)
			continue;
		const CVector pushDir = ComputePushDirection(handPos, chest, playerPos);
		if(pushDir.MagnitudeSqr() < 0.5f)
			continue;
		const float pushSpeed = DotProduct(relVel, pushDir);
		const float pushTravel = Max(0.0f, DotProduct(strokeVec, pushDir));
		if(!VrWorldInteraction::ShouldTriggerHandShove(pushSpeed, dist, pushTravel))
			continue;
		const float haptic = std::clamp((pushSpeed - 2.6f) / 3.0f, 0.50f, 1.0f);
		if(ApplyPedShove(player, ped, handPos, relVel, haptic, hand, -1, nowMs))
			return;
	}
}

} // namespace

void
Reset(void)
{
	for(int h = 0; h < 2; ++h){
		gPrevGrip[h] = false;
		gLastShoveMs[h] = 0;
		gShoveStroke[h] = ShoveStroke();
		if(gRagdollGrabbed[h]){
			VrRagdoll::UpdateHandGrab(h, false, CVector(0, 0, 0), CVector(0, 0, 0));
			gRagdollGrabbed[h] = false;
		}
	}
}

void
Update(const CVector handPos[2], const CVector handVel[2],
       const float grips[2], const bool poseValid[2],
       unsigned int busyHandsMask)
{
	CPlayerPed *player = FindPlayerPed();
	if(!player || FindPlayerVehicle() != nil || player->DyingOrDead() ||
	   CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing() ||
	   FrontEndMenuManager.m_bMenuActive || TheCamera.m_WideScreenOn){
		Reset();
		return;
	}
	const uint32 nowMs = CTimer::GetTimeInMillisecondsNonClipped();
	const CVector playerVel = player->m_vecMoveSpeed * 50.0f;
	CVector relVel[2];
	bool canShove[2] = { false, false };
	for(int h = 0; h < 2; ++h){
		const bool free = poseValid[h] && ((busyHandsMask & (1u << h)) == 0);
		const bool gripping = free && grips[h] >= 0.65f;
		const bool gripEdge = gripping && !gPrevGrip[h];

		// 1. Tactile hand-grab world pickups
		if(gripEdge)
			TryHandGrabPickups(player, h, handPos[h], true);

		// 2. Active ragdoll limb/torso grab, drag & throw
		const bool nowGrabbed = VrRagdoll::UpdateHandGrab(h, gripping, handPos[h], handVel[h]);
		if(nowGrabbed && !gRagdollGrabbed[h])
			androidgame::TriggerHapticEvent(h, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.85f);
		gRagdollGrabbed[h] = nowGrabbed;

		relVel[h] = handVel[h] - playerVel;
		canShove[h] = free && !nowGrabbed;
		UpdateShoveStroke(h, canShove[h], handPos[h], relVel[h], playerVel, nowMs);

		if(grips[h] <= 0.30f) gPrevGrip[h] = false;
		else if(grips[h] >= 0.65f) gPrevGrip[h] = true;
	}

	// 3. Forceful two-hand or single-hand shove against nearby standing ambient peds
	bool twoHandTriggered = false;
	if(canShove[0] && canShove[1])
		twoHandTriggered = TryTwoHandPedShove(player, handPos, relVel, nowMs);
	if(!twoHandTriggered){
		for(int h = 0; h < 2; ++h){
			if(canShove[h])
				TryOpenHandPedShove(player, h, handPos[h], relVel[h], nowMs);
		}
	}
}

} // namespace VrWorldInteractionRuntime

#endif
