#include "common.h"
#include "PlayerAvatarModel.h"

#include "AnimBlendAssociation.h"
#include "AnimManager.h"
#include "CutsceneMgr.h"
#include "Directory.h"
#include "General.h"
#include "ModelIndices.h"
#include "ModelInfo.h"
#include "Ped.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "RpAnimBlend.h"
#include "Script.h"
#include "Streaming.h"
#include "Vehicle.h"
#include "VisibilityPlugins.h"
#include "VrBodyIK.h"
#include "WeaponInfo.h"
#include "World.h"
#include "WorldSession.h"

#include <cstring>

namespace PlayerAvatarModel {
namespace {

uint16_t gCosmeticAvatarId = 0u;
int32_t gModeForcedModelIndex = -1;
char gModeForcedSpecialName[24]{};

int32_t gPinnedModelIndex = -1;
int8_t gPinnedSpecialSlot = -1;
char gAppliedModelName[32]{};
bool gSaveRestoreActive = false;
int gSaveGuardDepth = 0;

bool FindSpecialCharNameInExtraDir(const PlayerAvatar::AvatarEntry &entry, const char *&outName)
{
	outName = nullptr;
	if(CStreaming::ms_pExtraObjectsDir == nil)
		return false;
	const char *cands[3] = { entry.specialName, entry.specialAlt1, entry.specialAlt2 };
	for(const char *cand : cands){
		if(cand == nil || cand[0] == '\0')
			continue;
		uint32 pos = 0, size = 0;
		if(CStreaming::ms_pExtraObjectsDir->FindItem(cand, pos, size)){
			outName = cand;
			return true;
		}
	}
	return false;
}

int32_t LoadSpecialCharIntoSlot(const char *specialName, uint8_t preferredSlot, CPlayerPed *localPlayerToDetach = nil)
{
	if(specialName == nil || specialName[0] == '\0' || CStreaming::ms_pExtraObjectsDir == nil)
		return -1;

	uint32 pos = 0, size = 0;
	if(!CStreaming::ms_pExtraObjectsDir->FindItem(specialName, pos, size))
		return -1;

	// First reuse any already-loaded special slot carrying the exact same character!
	for(int slot = 0; slot < NUM_OF_SPECIAL_CHARS; ++slot){
		const int32 miId = MI_SPECIAL01 + slot;
		CBaseModelInfo *smi = CModelInfo::GetModelInfo(miId);
		if(CStreaming::HasSpecialCharLoaded(slot) && smi != nil && smi->GetRwObject() != nil &&
		   CGeneral::faststrcmp(smi->GetModelName(), specialName) == 0){
			return miId;
		}
	}

	const int slot = (preferredSlot < NUM_OF_SPECIAL_CHARS) ? int(preferredSlot) : (NUM_OF_SPECIAL_CHARS - 1);
	const int32 miId = MI_SPECIAL01 + slot;
	// If the local player currently owns an RwObject cloned from this special slot
	// for a DIFFERENT story character, detach it before RequestSpecialChar calls
	// RemoveModel(miId) so the old clump/TXD unloads cleanly and Tick() rebuilds
	// the new character's clump instead of keeping the stale RwObject.
	if(localPlayerToDetach != nil && localPlayerToDetach->GetModelIndex() == miId){
		if(gAppliedModelName[0] == '\0' ||
		   !PlayerAvatar::detail::EqualsIgnoreCase(gAppliedModelName, specialName)){
			localPlayerToDetach->DeleteRwObject();
			localPlayerToDetach->m_modelIndex = -1;
			gAppliedModelName[0] = '\0';
		}
	}
	CStreaming::RequestSpecialChar(slot, specialName, STREAMFLAGS_DONT_REMOVE);
	CStreaming::LoadAllRequestedModels(false);
	CBaseModelInfo *smi = CModelInfo::GetModelInfo(miId);
	if(CStreaming::HasSpecialCharLoaded(slot) && smi != nil && smi->GetRwObject() != nil)
		return miId;
	return -1;
}

void ReleasePinnedModel(int32_t keepModelIndex, int8_t keepSpecialSlot)
{
	if(gPinnedModelIndex > MI_PLAYER && gPinnedModelIndex != keepModelIndex){
		if(gPinnedModelIndex < MI_SPECIAL01 || gPinnedModelIndex > MI_SPECIAL04){
			CStreaming::SetModelIsDeletable(gPinnedModelIndex);
		}
		gPinnedModelIndex = -1;
	}
	if(gPinnedSpecialSlot >= 0 && gPinnedSpecialSlot != keepSpecialSlot){
		// Leave MI_SPECIAL01 alone if MP boss (Salvatore) owns it; only release our own slot.
		if(gPinnedSpecialSlot > 0)
			CStreaming::SetMissionDoesntRequireSpecialChar(gPinnedSpecialSlot);
		gPinnedSpecialSlot = -1;
	}
}

bool ApplyModelToPlayerPed(CPlayerPed *player, int32_t targetModel, int8_t specialSlotUsed, bool forceRebuild = false)
{
	if(player == nil || targetModel < 0)
		return false;

	CBaseModelInfo *mi = CModelInfo::GetModelInfo(targetModel);
	if(mi == nil)
		return false;

	if(targetModel == MI_PLAYER){
		if(!CStreaming::HasModelLoaded(MI_PLAYER) || mi->GetRwObject() == nil){
			CStreaming::RequestSpecialModel(MI_PLAYER, "player", STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
			CStreaming::LoadAllRequestedModels(false);
		}
	}else if(targetModel < MI_SPECIAL01 || targetModel > MI_SPECIAL04){
		if(!CStreaming::HasModelLoaded(targetModel) || mi->GetRwObject() == nil){
			CStreaming::RequestModel(targetModel, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
			CStreaming::LoadAllRequestedModels(false);
		}else{
			CStreaming::RequestModel(targetModel, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
		}
	}

	mi = CModelInfo::GetModelInfo(targetModel);
	if(mi == nil || !CStreaming::HasModelLoaded(targetModel) || mi->GetRwObject() == nil)
		return false;

	if(!forceRebuild && player->GetModelIndex() == targetModel && player->m_rwObject != nil){
		if(targetModel == MI_PLAYER)
			ReleasePinnedModel(-1, -1);
		return true;
	}

	const AssocGroupId savedAnimGroup = player->m_animGroup;
	const eWeaponType savedWep = (player->GetWeapon() != nil) ? player->GetWeapon()->m_eWeaponType : WEAPONTYPE_UNARMED;
	const bool wasInVehicle = player->bInVehicle && player->m_pMyVehicle != nil;
	CVehicle *myVeh = wasInVehicle ? player->m_pMyVehicle : nil;

	player->DeleteRwObject();
	player->m_modelIndex = -1;
	player->SetModelIndex(targetModel);
	player->m_animGroup = savedAnimGroup;

	if(mi->GetModelName() != nil){
		std::snprintf(gAppliedModelName, sizeof(gAppliedModelName), "%s", mi->GetModelName());
	}else{
		gAppliedModelName[0] = '\0';
	}

	if(targetModel == MI_PLAYER){
		CWorld::Players[CWorld::PlayerInFocus].LoadPlayerSkin();
		if(player->GetClump() != nil){
			RpClumpForAllAtomics(
				player->GetClump(),
				CClumpModelInfo::SetAtomicRendererCB,
				(void *)CVisibilityPlugins::RenderPlayerCB);
		}
	}

	if(savedWep != WEAPONTYPE_UNARMED){
		if(const CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(savedWep)){
			if(wi->m_nModelId > 0){
				if(!CStreaming::HasModelLoaded(wi->m_nModelId)){
					CStreaming::RequestModel(wi->m_nModelId, STREAMFLAGS_DONT_REMOVE);
					CStreaming::LoadAllRequestedModels(false);
				}
				player->AddWeaponModel(wi->m_nModelId);
			}
		}
	}

	if(wasInVehicle && myVeh != nil && player->GetClump() != nil){
		const AnimationId drvAnim = myVeh->GetDriverAnim();
		if(CAnimBlendAssociation *assoc = CAnimManager::BlendAnimation(player->GetClump(), ASSOCGRP_STD, drvAnim, 1000.0f)){
			assoc->flags |= ASSOC_RUNNING;
			RpAnimBlendClumpUpdateAnimations(player->GetClump(), 0.001f);
		}
	}

	player->GetMatrix().UpdateRW();
	player->UpdateRwFrame();
#ifdef PED_SKIN
	if(player->GetClump() != nil && IsClumpSkinned(player->GetClump()))
		player->UpdateRpHAnim();
#endif

	VrBodyIK::Reset();

	ReleasePinnedModel(targetModel, specialSlotUsed);
	if(targetModel > MI_PLAYER){
		gPinnedModelIndex = targetModel;
		gPinnedSpecialSlot = specialSlotUsed;
	}
	return true;
}

} // namespace

void InitializeHooks()
{
	WorldSession::onBeforeSave = &BeginSaveRestoreClaude;
	WorldSession::onAfterSave = &EndSaveRestoreClaude;
	WorldSession::onAfterLoad = &OnAfterGameLoad;
}

uint16_t GetCosmeticAvatarId()
{
	return gCosmeticAvatarId;
}

bool SetCosmeticAvatarId(uint16_t avatarId)
{
	const PlayerAvatar::AvatarEntry *entry = PlayerAvatar::FindAvatarById(avatarId);
	if(entry == nullptr)
		return false;
	if(entry->modelIndex < 0 && !IsAvatarAvailable(entry->avatarId))
		return false;
	gCosmeticAvatarId = entry->avatarId;
	return true;
}

uint16_t CycleCosmeticAvatar(int direction)
{
	if(direction == 0)
		return gCosmeticAvatarId;
	const int count = PlayerAvatar::kAvatarRosterCount;
	int idx = PlayerAvatar::FindAvatarRosterIndexById(gCosmeticAvatarId);
	const int step = direction > 0 ? 1 : -1;
	for(int attempt = 0; attempt < count; ++attempt){
		idx = (idx + step + count) % count;
		const PlayerAvatar::AvatarEntry &cand = PlayerAvatar::GetAvatarEntry(idx);
		if(IsAvatarAvailable(cand.avatarId)){
			gCosmeticAvatarId = cand.avatarId;
			return gCosmeticAvatarId;
		}
	}
	gCosmeticAvatarId = 0u;
	return 0u;
}

const char *GetActiveDisplayName()
{
	if(gModeForcedModelIndex >= 0){
		if(gModeForcedSpecialName[0] != '\0'){
			for(int i = 0; i < PlayerAvatar::kAvatarRosterCount; ++i){
				const auto &e = PlayerAvatar::kAvatarRoster[i];
				if((e.specialName && PlayerAvatar::detail::EqualsIgnoreCase(gModeForcedSpecialName, e.specialName)) ||
				   (e.specialAlt1 && PlayerAvatar::detail::EqualsIgnoreCase(gModeForcedSpecialName, e.specialAlt1)) ||
				   (e.specialAlt2 && PlayerAvatar::detail::EqualsIgnoreCase(gModeForcedSpecialName, e.specialAlt2)))
					return e.displayName;
			}
		}
		for(int i = 0; i < PlayerAvatar::kAvatarRosterCount; ++i){
			if(PlayerAvatar::kAvatarRoster[i].modelIndex == gModeForcedModelIndex)
				return PlayerAvatar::kAvatarRoster[i].displayName;
		}
		return "ROLE MODEL";
	}
	return PlayerAvatar::FindAvatarById(gCosmeticAvatarId)->displayName;
}

void SetModeForcedModel(int32_t modelIndex, const char *specialName)
{
	gModeForcedModelIndex = modelIndex;
	if(specialName != nullptr && specialName[0] != '\0'){
		std::snprintf(gModeForcedSpecialName, sizeof(gModeForcedSpecialName), "%s", specialName);
	}else{
		gModeForcedSpecialName[0] = '\0';
	}
}

void ClearModeForcedModel()
{
	gModeForcedModelIndex = -1;
	gModeForcedSpecialName[0] = '\0';
}

bool HasModeForcedModel()
{
	return gModeForcedModelIndex >= 0 || gModeForcedSpecialName[0] != '\0';
}

bool IsAvatarAvailable(uint16_t avatarId)
{
	const PlayerAvatar::AvatarEntry *entry = PlayerAvatar::FindAvatarById(avatarId);
	if(entry == nullptr)
		return false;
	if(entry->modelIndex >= 0)
		return CModelInfo::GetModelInfo(entry->modelIndex) != nil;
	const char *foundName = nullptr;
	return FindSpecialCharNameInExtraDir(*entry, foundName);
}

int32_t ResolveAndLoadModelForAvatarId(uint16_t avatarId, bool allowSpecialSlots, uint8_t preferredSpecialSlot)
{
	const PlayerAvatar::AvatarEntry *entry = PlayerAvatar::FindAvatarById(avatarId);
	if(entry == nullptr || entry->avatarId == 0u)
		return MI_PLAYER;
	if(entry->modelIndex >= 0){
		if(CModelInfo::GetModelInfo(entry->modelIndex) == nil)
			return MI_PLAYER;
		if(!CStreaming::HasModelLoaded(entry->modelIndex)){
			CStreaming::RequestModel(entry->modelIndex, STREAMFLAGS_DONT_REMOVE | STREAMFLAGS_DEPENDENCY);
			CStreaming::LoadAllRequestedModels(false);
		}
		return CStreaming::HasModelLoaded(entry->modelIndex) ? int32_t(entry->modelIndex) : MI_PLAYER;
	}
	if(!allowSpecialSlots)
		return MI_PLAYER;
	const char *foundName = nullptr;
	if(!FindSpecialCharNameInExtraDir(*entry, foundName))
		return MI_PLAYER;
	const int32_t loaded = LoadSpecialCharIntoSlot(foundName, preferredSpecialSlot);
	return loaded >= 0 ? loaded : MI_PLAYER;
}

void BeginSaveRestoreClaude()
{
	++gSaveGuardDepth;
	gSaveRestoreActive = true;
	CPlayerPed *player = FindPlayerPed();
	if(player != nil && player->GetModelIndex() != MI_PLAYER){
		ApplyModelToPlayerPed(player, MI_PLAYER, -1);
	}
	ReleasePinnedModel(-1, -1);
}

void EndSaveRestoreClaude()
{
	if(gSaveGuardDepth > 0)
		--gSaveGuardDepth;
	if(gSaveGuardDepth == 0)
		gSaveRestoreActive = false;
}

void OnAfterGameLoad()
{
	// Loaded saves must always start back as Claude (cosmetic model is never persisted).
	gCosmeticAvatarId = 0u;
	ClearModeForcedModel();
	gPinnedModelIndex = -1;
	gPinnedSpecialSlot = -1;
	gAppliedModelName[0] = '\0';
	gSaveRestoreActive = false;
	gSaveGuardDepth = 0;
}

void ResetForWorldReload(bool preserveCosmeticChoice)
{
	if(!preserveCosmeticChoice)
		gCosmeticAvatarId = 0u;
	ClearModeForcedModel();
	gPinnedModelIndex = -1;
	gPinnedSpecialSlot = -1;
	gAppliedModelName[0] = '\0';
	gSaveRestoreActive = false;
	gSaveGuardDepth = 0;
}

void Tick(bool multiplayerActive)
{
	if(WorldSession::IsRenderDebugViewer() || gSaveRestoreActive)
		return;

	CPlayerPed *player = FindPlayerPed();
	if(player == nil || player->m_rwObject == nil)
		return;

	// During story cutscenes in SP, temporarily keep Claude so scripted cutscene actors stay clean.
	const bool inCutscene = CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing();
	if(inCutscene){
		if(player->GetModelIndex() != MI_PLAYER)
			ApplyModelToPlayerPed(player, MI_PLAYER, -1);
		return;
	}

	// Never swap models mid-death, mid-arrest, or mid-car-door-entry.
	if(player->DyingOrDead() || player->m_nPedState == PED_ARRESTED || player->EnteringCar())
		return;

	int32_t targetModel = MI_PLAYER;
	int8_t specialSlotUsed = -1;
	const char *targetSpecialName = nullptr;

	if(multiplayerActive && HasModeForcedModel()){
		if(gModeForcedSpecialName[0] != '\0'){
			const int32_t loaded = LoadSpecialCharIntoSlot(gModeForcedSpecialName, 0u, player);
			if(loaded >= MI_SPECIAL01 && loaded <= MI_SPECIAL04){
				targetModel = loaded;
				specialSlotUsed = int8_t(loaded - MI_SPECIAL01);
				targetSpecialName = gModeForcedSpecialName;
			}else{
				targetModel = (gModeForcedModelIndex >= 0) ? gModeForcedModelIndex : MI_GANG01;
			}
		}else if(gModeForcedModelIndex >= 0){
			targetModel = gModeForcedModelIndex;
		}
	}else if(gCosmeticAvatarId != 0u){
		const PlayerAvatar::AvatarEntry *entry = PlayerAvatar::FindAvatarById(gCosmeticAvatarId);
		if(entry != nullptr && entry->avatarId != 0u){
			if(entry->modelIndex >= 0){
				targetModel = entry->modelIndex;
			}else{
				// In SP avoid touching special slots while on a story mission so mission actors cannot collide.
				const bool canUseSpecialSlot = multiplayerActive || !CTheScripts::IsPlayerOnAMission();
				if(canUseSpecialSlot){
					const char *foundName = nullptr;
					if(FindSpecialCharNameInExtraDir(*entry, foundName)){
						const uint8_t prefSlot = multiplayerActive ? 1u : 3u;
						const int32_t loaded = LoadSpecialCharIntoSlot(foundName, prefSlot, player);
						if(loaded >= MI_SPECIAL01 && loaded <= MI_SPECIAL04){
							targetModel = loaded;
							specialSlotUsed = int8_t(loaded - MI_SPECIAL01);
							targetSpecialName = foundName;
						}
					}
				}
			}
		}
	}

	// If player is wearing the story intro jumpsuit ("playerp") and no override is requested, leave it untouched.
	if(targetModel == MI_PLAYER && player->GetModelIndex() == MI_PLAYER && player->m_rwObject != nil)
		return;

	// If target is a special char slot, verify the applied model name still matches
	// (so switching Story Char A -> Story Char B on the same MI_SPECIAL04 slot rebuilds the clump).
	bool needSwap = (player->GetModelIndex() != targetModel) || (player->m_rwObject == nil);
	if(!needSwap && targetModel >= MI_SPECIAL01 && targetModel <= MI_SPECIAL04){
		CBaseModelInfo *curMi = CModelInfo::GetModelInfo(targetModel);
		if(curMi == nil || curMi->GetRwObject() == nil)
			needSwap = true;
		else if(targetSpecialName != nullptr &&
		        (gAppliedModelName[0] == '\0' ||
		         !PlayerAvatar::detail::EqualsIgnoreCase(gAppliedModelName, targetSpecialName)))
			needSwap = true;
	}
	if(needSwap){
		ApplyModelToPlayerPed(player, targetModel, specialSlotUsed, true);
	}
}

PlayerAvatar::VrHandAppearance GetActiveLocalHandAppearance()
{
	CPlayerPed *player = FindPlayerPed();
	if(player == nil)
		return PlayerAvatar::detail::kClaude;
	const int32_t miId = player->GetModelIndex();
	const char *modelName = nullptr;
	if(CBaseModelInfo *mi = CModelInfo::GetModelInfo(miId))
		modelName = mi->GetModelName();
	return PlayerAvatar::ResolveHandAppearance(miId, modelName);
}

} // namespace PlayerAvatarModel
