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

static void
TryOpenHandPedShove(CPlayerPed *player, int hand, const CVector &handPos,
                    const CVector &handVel, uint32 nowMs)
{
	if(!player || nowMs - gLastShoveMs[hand] < 420u)
		return;
	const float speed = handVel.Magnitude();
	if(speed < 2.2f)
		return;
	CPedPool *pool = CPools::GetPedPool();
	if(!pool)
		return;
	const int poolSize = pool->GetSize();
	for(int i = 0; i < poolSize; ++i){
		CPed *ped = pool->GetSlot(i);
		if(!ped || ped == player || ped->IsPlayer() || ped->bInVehicle || ped->bIsInWater)
			continue;
		if(ped->CharCreatedBy != RANDOM_CHAR)
			continue;
		const CVector chest = ped->GetPosition() + CVector(0.0f, 0.0f, 0.30f);
		const float dist = (handPos - chest).Magnitude();
		if(!VrWorldInteraction::ShouldTriggerHandShove(speed, dist))
			continue;
		bool applied = VrRagdoll::ApplyHandShove(ped, handPos, handVel);
		if(!applied && ped->IsPedInControl()){
			// Fallback when Verlet ragdolls are turned OFF: trigger native fall + push.
			ped->SetFall(1600, ANIM_STD_KO_FRONT, false);
			CVector dir = handVel;
			dir.z = Max(0.15f, dir.z);
			dir.Normalise();
			ped->ApplyMoveForce(dir * Min(6.5f, speed * 1.4f));
			applied = true;
		}
		if(applied){
			gLastShoveMs[hand] = nowMs;
			androidgame::TriggerHapticEvent(hand, VrHapticProfiles::HAPTIC_WEAPON_MEDIUM,
				std::clamp((speed - 1.5f) / 3.5f, 0.45f, 1.0f));
			DMAudio.PlayOneShot(player->m_audioEntityId, SOUND_WEAPON_BAT_ATTACK, 0.0f);
			return;
		}
	}
}

} // namespace

void
Reset(void)
{
	for(int h = 0; h < 2; ++h){
		gPrevGrip[h] = false;
		gLastShoveMs[h] = 0;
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

		// 3. Open-hand fast shove against nearby standing ambient peds (or ragdolls)
		if(free && !nowGrabbed)
			TryOpenHandPedShove(player, h, handPos[h], handVel[h], nowMs);

		if(grips[h] <= 0.30f) gPrevGrip[h] = false;
		else if(grips[h] >= 0.65f) gPrevGrip[h] = true;
	}
}

} // namespace VrWorldInteractionRuntime

#endif
