#pragma once

#if defined(GTA_VR_WEAPONS) && defined(RW_VULKAN) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
namespace androidgame {
bool VrUsesFixedButtonCrouch();
bool VrPhysicalCrouchActive();
}
// GTA III's ClearDuck is an NPC shooting transition, not a stand-up action.
// Keep the animation, timer and camera's bIsDucking source in sync here.
static void ProcessQuestCrouch(CPlayerPed *player, CPad *pad)
{
	if(pad == nil)
		return;
	static bool sPhysicalCrouchOwned = false;
	const bool physical = androidgame::VrPhysicalCrouchActive() && !player->InVehicle();
	const bool pressed = pad->DuckJustDown();
	const bool fixed = androidgame::VrUsesFixedButtonCrouch();
	const bool moving = pad->GetPedWalkLeftRight() != 0 ||
		pad->GetPedWalkUpDown() != 0;
	const bool jumping = pad->JumpJustDown() || player->bIsInTheAir ||
		player->m_nPedState == PED_JUMP;
	if(player->bIsDucking){
		if(physical){
			// Physical IRL crouch holds duck continuously until the player stands up.
			player->m_duckTimer = CTimer::GetTimeInMilliseconds() + 60000;
			return;
		}
		if(sPhysicalCrouchOwned){
			// Player stood back up physically: clear duck cleanly.
			sPhysicalCrouchOwned = false;
		}else{
			if(fixed && !pressed){player->m_duckTimer=CTimer::GetTimeInMilliseconds()+60000;return;}
			if(!pressed && !moving && !jumping)
				return;
		}
		const int animations[] = { ANIM_STD_DUCK_DOWN, ANIM_STD_DUCK_LOW };
		for(int animation : animations){
			CAnimBlendAssociation *assoc =
				RpAnimBlendClumpGetAssociation(player->GetClump(), animation);
			if(assoc){
				assoc->blendDelta = -1000.0f;
				assoc->flags |= ASSOC_DELETEFADEDOUT;
			}
		}
		player->bIsDucking = false;
		player->bCrouchWhenShooting = false;
		player->m_duckTimer = 0;
	}else if(physical && !jumping &&
	         player->m_nMoveState != PEDMOVE_SPRINT && !player->InVehicle()){
		// Mark gameplay duck state without launching the binary ANIM_STD_DUCK_DOWN
		// combat-kneel clip: continuous body/leg IK drives posture smoothly across
		// the full crouch range on both Classic and Original Xbox skeletons.
		sPhysicalCrouchOwned = true;
		player->bCrouchWhenShooting = false;
		player->bIsDucking = true;
		player->m_duckTimer = CTimer::GetTimeInMilliseconds() + 60000;
	}else if(pressed && (fixed || !moving) && !jumping &&
	         player->m_nMoveState != PEDMOVE_SPRINT && !player->InVehicle()){
		sPhysicalCrouchOwned = false;
		player->bCrouchWhenShooting = false;
		player->m_duckTimer = 0;
		player->SetDuck(60000);
	}
}
#endif
