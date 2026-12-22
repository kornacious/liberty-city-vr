#include "common.h"
#include "NetStudioApp.h"
#include "DebugVulkan.h"
#include "ServerWorldRuntime.h"
#include "DesktopMirror.h"
#include "ViewerInputPolicy.h"
#include "platform_desktop.h"
#include "WorldSession.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "QuestTrafficVisibility.h"
#include "QuestAmbientCamera.h"
#include "RendererSettings.h"
#include "VrBodyIK.h"
#include "VrRemoteBodyIK.h"
#include "NetCoordinator.h"
#include "NetDiscovery.h"
#include "NetMatchRules.h"
#include "NetMultiAnchor.h"
#include "NetRoomBroker.h"
#include "NetSimClient.h"
#include "NetSpawnResolver.h"
#include "NetStudioConfig.h"
#include "NetTransport.h"
#include <filesystem>
#include "xr_vulkan_session.h"
#include "vulkan/rwvk.h"
#include "imgui.h"

#include "Accident.h"
#include "AnimBlendAssociation.h"
#include "AnimManager.h"
#include "Automobile.h"
#include "Bridge.h"
#include "Camera.h"
#include "CarCtrl.h"
#include "CivilianPed.h"
#include "Clock.h"
#include "ColPoint.h"
#include "Collision.h"
#include "CopPed.h"
#include "DMAudio.h"
#include "Explosion.h"
#include "Fire.h"
#include "Frontend.h"
#include "Game.h"
#include "General.h"
#include "Heli.h"
#include "main.h"
#include "ModelIndices.h"
#include "ModelInfo.h"
#include "Object.h"
#include "Particle.h"
#include "PathFind.h"
#include "Ped.h"
#include "PlayerInfo.h"
#include "PlayerPed.h"
#include "PointLights.h"
#include "Pools.h"
#include "Population.h"
#include "Projectile.h"
#include "RoadBlocks.h"
#include "RpAnimBlend.h"
#include "SpecialFX.h"
#include "Streaming.h"
#include "Timer.h"
#include "Vehicle.h"
#include "VehicleModelInfo.h"
#include "VisibilityPlugins.h"
#include "Wanted.h"
#include "WaterCannon.h"
#include "WaterLevel.h"
#include "Weapon.h"
#include "WeaponInfo.h"
#include "Weather.h"
#include "World.h"
#include "NetPedAnimSync.h"
#include "Zones.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern bool DoRWStuffStartOfFrame_Horizon(int16, int16, int16, int16, int16, int16, int16);

namespace RenderDebug {
extern xrvk::GraphicsContext sessionGraphics;
}

namespace NetStudio {

namespace {

using namespace lcvr::net;
using Clock = std::chrono::steady_clock;

constexpr GameModeId kAllModes[] = {
	GameModeId::FreeRoamNoTraffic,
	GameModeId::FreeRoamCoop,
	GameModeId::WaveSurvival,
	GameModeId::FenTy0_Deathmatch,
	GameModeId::FenTy1_DeathmatchStealth,
	GameModeId::FenTy2_TeamDeathmatch,
	GameModeId::FenTy3_TeamDeathmatchStealth,
	GameModeId::FenTy4_StashTheCash,
	GameModeId::FenTy5_CaptureTheFlag,
	GameModeId::FenTy6_RatRace,
	GameModeId::FenTy7_Domination,
	GameModeId::GtaRace,
	GameModeId::CopsAndCrooks
};

constexpr ArenaMapId kAllArenas[] = {
	ArenaMapId::LibertyCity,
	ArenaMapId::Portland,
	ArenaMapId::RedLight,
	ArenaMapId::Chinatown,
	ArenaMapId::TheTower,
	ArenaMapId::TheSewer,
	ArenaMapId::IndustrialPark,
	ArenaMapId::TheDocks,
	ArenaMapId::Staunton
};

enum class ViewportCamMode : int {
	FreeFlycam = 0,
	OrbitPlayer = 1,
	HeadsetPov = 2
};

struct ViewportCameraConfig {
	ViewportCamMode mode = ViewportCamMode::FreeFlycam;
	int targetPlayerId = 0;
};

struct DualLayerRenderTarget {
	VkDevice device = VK_NULL_HANDLE;
	VkImage image = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
	VkImageView arrayView = VK_NULL_HANDLE;
	VkImageView layerView[2]{ VK_NULL_HANDLE, VK_NULL_HANDLE };
	uint32_t width = 0;
	uint32_t height = 0;

	bool Create(const androidgame::VulkanContext &ctx)
	{
		Destroy();
		device = ctx.device;
		width = ctx.width;
		height = ctx.height;

		VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
		ci.imageType = VK_IMAGE_TYPE_2D;
		ci.format = ctx.colourFormat;
		ci.extent = { width, height, 1 };
		ci.mipLevels = 1;
		ci.arrayLayers = 2;
		ci.samples = VK_SAMPLE_COUNT_1_BIT;
		ci.tiling = VK_IMAGE_TILING_OPTIMAL;
		ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		if(vkCreateImage(device, &ci, nullptr, &image) != VK_SUCCESS)
			return false;

		VkMemoryRequirements req{};
		vkGetImageMemoryRequirements(device, image, &req);
		VkPhysicalDeviceMemoryProperties mp{};
		vkGetPhysicalDeviceMemoryProperties(ctx.physicalDevice, &mp);
		uint32_t memType = UINT32_MAX;
		for(uint32_t i = 0; i < mp.memoryTypeCount; ++i){
			if((req.memoryTypeBits & (1u << i)) &&
			   (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){
				memType = i;
				break;
			}
		}
		if(memType == UINT32_MAX)
			return false;

		VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
		ai.allocationSize = req.size;
		ai.memoryTypeIndex = memType;
		if(vkAllocateMemory(device, &ai, nullptr, &memory) != VK_SUCCESS)
			return false;
		if(vkBindImageMemory(device, image, memory, 0) != VK_SUCCESS)
			return false;

		VkImageViewCreateInfo av{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
		av.image = image;
		av.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
		av.format = ctx.colourFormat;
		av.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2 };
		if(vkCreateImageView(device, &av, nullptr, &arrayView) != VK_SUCCESS)
			return false;

		for(uint32_t layer = 0; layer < 2; ++layer){
			VkImageViewCreateInfo lv{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
			lv.image = image;
			lv.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
			lv.format = ctx.colourFormat;
			lv.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, layer, 1 };
			if(vkCreateImageView(device, &lv, nullptr, &layerView[layer]) != VK_SUCCESS)
				return false;
		}
		return true;
	}

	void Destroy()
	{
		if(device == VK_NULL_HANDLE)
			return;
		vkDeviceWaitIdle(device);
		for(int i = 0; i < 2; ++i){
			if(layerView[i] != VK_NULL_HANDLE){
				vkDestroyImageView(device, layerView[i], nullptr);
				layerView[i] = VK_NULL_HANDLE;
			}
		}
		if(arrayView != VK_NULL_HANDLE){
			vkDestroyImageView(device, arrayView, nullptr);
			arrayView = VK_NULL_HANDLE;
		}
		if(image != VK_NULL_HANDLE){
			vkDestroyImage(device, image, nullptr);
			image = VK_NULL_HANDLE;
		}
		if(memory != VK_NULL_HANDLE){
			vkFreeMemory(device, memory, nullptr);
			memory = VK_NULL_HANDLE;
		}
		device = VK_NULL_HANDLE;
	}

	~DualLayerRenderTarget() { Destroy(); }
};

struct StudioAvatarProxy {
	CPed *ped = nullptr;
	NetVrRigSnapshot lastRig{};
	int32 lastAnimId = -1;
	int32 equippedWeaponType = WEAPONTYPE_UNARMED;
	int32 equippedLeftWeaponType = WEAPONTYPE_UNARMED;
	RpAtomic *leftWeaponAtomic = nil;
	bool prevInVehicle = false;
	uint8_t prevVehicleSeat = 7;
	uint16_t prevVehicleNetId = kInvalidEntityId;
	uint32_t doorSwingUntilMs = 0;
	uint16_t doorSwingVehId = kInvalidEntityId;
	uint8_t doorSwingSeat = 0;
};

struct StudioEntityProxy {
	NetEntityKind kind = NetEntityKind::Vehicle;
	int32 poolRef = -1;
	int32 lastAnimId = -1;
	int32 driverPoolRef = -1;
	uint16_t driverModelId = 0;
	int32 driverLastAnimId = -1;
	uint8_t appliedDamageMask = 0;
};

struct StudioActiveFire {
	CVector position{ 0.0f, 0.0f, 0.0f };
	float strength = 1.4f;
	uint32_t endMs = 0;
	uint32_t nextFlameMs = 0;
};

constexpr int32 kClaudeModelId = 0;

static Quat MatrixToQuat(const CMatrix &m)
{
	const CVector &r = m.GetRight();
	const CVector &f = m.GetForward();
	const CVector &u = m.GetUp();
	const float trace = r.x + f.y + u.z;
	Quat q{};
	if(trace > 0.0f){
		const float s = std::sqrt(trace + 1.0f) * 2.0f;
		q.w = 0.25f * s;
		q.x = (f.z - u.y) / s;
		q.y = (u.x - r.z) / s;
		q.z = (r.y - f.x) / s;
	}else if(r.x > f.y && r.x > u.z){
		const float s = std::sqrt(1.0f + r.x - f.y - u.z) * 2.0f;
		q.w = (f.z - u.y) / s;
		q.x = 0.25f * s;
		q.y = (f.x + r.y) / s;
		q.z = (u.x + r.z) / s;
	}else if(f.y > u.z){
		const float s = std::sqrt(1.0f + f.y - r.x - u.z) * 2.0f;
		q.w = (u.x - r.z) / s;
		q.x = (f.x + r.y) / s;
		q.y = 0.25f * s;
		q.z = (u.y + f.z) / s;
	}else{
		const float s = std::sqrt(1.0f + u.z - r.x - f.y) * 2.0f;
		q.w = (r.y - f.x) / s;
		q.x = (u.x + r.z) / s;
		q.y = (u.y + f.z) / s;
		q.z = 0.25f * s;
	}
	return NormalizeQuat(q);
}

static CVector ClampToSafeWorldSectorBounds(const Vec3 &p)
{
	constexpr float kMargin = 24.0f;
	const float x = std::isfinite(p.x) ? std::clamp(p.x, float(WORLD_MIN_X) + kMargin, float(WORLD_MAX_X) - kMargin) : 0.0f;
	const float y = std::isfinite(p.y) ? std::clamp(p.y, float(WORLD_MIN_Y) + kMargin, float(WORLD_MAX_Y) - kMargin) : 0.0f;
	const float z = std::isfinite(p.z) ? std::clamp(p.z, -90.0f, 450.0f) : 15.0f;
	return CVector(x, y, z);
}

static bool IsInsideSafeWorldSectorBounds(const CVector &p)
{
	constexpr float kMargin = 10.0f;
	return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) &&
	       p.x > float(WORLD_MIN_X) + kMargin && p.x < float(WORLD_MAX_X) - kMargin &&
	       p.y > float(WORLD_MIN_Y) + kMargin && p.y < float(WORLD_MAX_Y) - kMargin &&
	       p.z > -150.0f && p.z < 500.0f;
}

static bool EnsureClaudeModelLoaded()
{
	if(CWorld::Players[0].m_pSkinTexture == nil)
		CWorld::Players[0].LoadPlayerSkin();
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(kClaudeModelId);
	if(mi == nil)
		return false;
	if(!CStreaming::HasModelLoaded(kClaudeModelId) || mi->GetRwObject() == nil){
		CStreaming::RequestSpecialModel(kClaudeModelId, "player", STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
	}
	return CStreaming::HasModelLoaded(kClaudeModelId) && mi->GetRwObject() != nil;
}

static CPed *SpawnClaudeAvatarProxy(const Vec3 &pos)
{
	if(!EnsureClaudeModelLoaded())
		return nil;

	// Instantiate a genuine CPlayerPed so native re3 AI (CCopPed, CCarAI, CHeli,
	// CRoadBlocks, CEmergencyPed, CEventList, CWanted) recognizes remote VR players
	// identically to single-player! Kept static/off-moving-list so local CPad never drives it.
	CPlayerPed *ped = new CPlayerPed();
	if(ped == nil)
		return nil;
	ped->SetInitialState();
	if(ped->GetClump() != nil){
		RpClumpForAllAtomics(
			ped->GetClump(),
			CClumpModelInfo::SetAtomicRendererCB,
			(void *)CVisibilityPlugins::RenderPlayerCB);
	}
	ped->SetPosition(ClampToSafeWorldSectorBounds(pos));
	ped->SetObjective(OBJECTIVE_NONE);
	ped->SetIdle();
	ped->CharCreatedBy = MISSION_CHAR;
	ped->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
	ped->m_fHealth = 100.0f;
	ped->m_bCanBeDamaged = true;
	ped->bBulletProof = false;
	ped->bFireProof = false;
	ped->bCollisionProof = false;
	ped->bMeleeProof = false;
	ped->bExplosionProof = false;
	ped->bUsesCollision = true;
	ped->bRespondsToThreats = false;
	ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	CWorld::Add(ped);
	ped->RemoveFromMovingList();
	ped->SetIsStatic(true);
	return ped;
}

static void ApplyStudioVehicleWreckedVisuals(CVehicle *veh, bool applyBlastJump = false)
{
	if(veh == nil)
		return;
	const bool alreadyScorched = (veh->bRenderScorched && veh->GetStatus() == STATUS_WRECKED);
	if(!alreadyScorched && applyBlastJump){
		// Match CAutomobile::BlowUpCar's upward explosion pop & tilt on Studio-simulated cars.
		if(veh->GetIsStatic() || veh->m_movingListNode == nil){
			veh->SetIsStatic(false);
			veh->AddToMovingList();
		}
		if(veh->GetStatus() == STATUS_SIMPLE){
			veh->SetStatus(STATUS_PHYSICS);
			CCarCtrl::SwitchVehicleToRealPhysics(veh);
		}
		const float rSign = (veh->m_randomSeed & 1u) ? 1.0f : -1.0f;
		const float pSign = (veh->m_randomSeed & 2u) ? 1.0f : -1.0f;
		veh->m_vecMoveSpeed.x += rSign * 0.025f;
		veh->m_vecMoveSpeed.y += pSign * 0.025f;
		veh->m_vecMoveSpeed.z = std::max(veh->m_vecMoveSpeed.z, 0.24f);
		veh->m_vecTurnSpeed.x += pSign * 0.038f;
		veh->m_vecTurnSpeed.y += rSign * 0.048f;
		veh->m_vecTurnSpeed.z += rSign * 0.015f;
	}
	veh->m_fHealth = 0.0f;
	veh->SetStatus(STATUS_WRECKED);
	veh->bRenderScorched = true;
	veh->bEngineOn = false;
	veh->bLightsOn = false;
	veh->m_bSirenOrAlarm = false;
	veh->m_fGasPedal = 0.0f;
	veh->m_fBrakePedal = 1.0f;
	veh->AutoPilot.m_nCruiseSpeed = 0;
	veh->AutoPilot.m_nCarMission = MISSION_NONE;
	veh->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_STOP_FOR_CARS;
	if(veh->pDriver != nil && !veh->pDriver->IsPlayer() && !veh->pDriver->DyingOrDead()){
		veh->pDriver->m_fHealth = 0.0f;
		veh->pDriver->SetDead();
	}
	if(!alreadyScorched && veh->IsCar()){
		CAutomobile *car = static_cast<CAutomobile *>(veh);
		car->Damage.FuckCarCompletely();
		if(car->GetModelIndex() != MI_RCBANDIT){
			car->SetBumperDamage(CAR_BUMP_FRONT, VEHBUMPER_FRONT, true);
			car->SetBumperDamage(CAR_BUMP_REAR, VEHBUMPER_REAR, true);
			car->SetDoorDamage(CAR_BONNET, DOOR_BONNET, true);
			car->SetDoorDamage(CAR_BOOT, DOOR_BOOT, true);
			car->SetDoorDamage(CAR_DOOR_LF, DOOR_FRONT_LEFT, true);
			car->SetDoorDamage(CAR_DOOR_RF, DOOR_FRONT_RIGHT, true);
			car->SetDoorDamage(CAR_DOOR_LR, DOOR_REAR_LEFT, true);
			car->SetDoorDamage(CAR_DOOR_RR, DOOR_REAR_RIGHT, true);
		}
	}
}

static void UpdatePedLocomotionAnim(CPed *ped, int32 &lastAnimId, float horizSpeed, bool alive, bool sprinting, float dtSec, bool inVehicle = false, uint8_t seatIndex = 0, bool lowVehicle = false, uint8_t explicitAnimState = 0, bool visible = true)
{
	if(ped == nil)
		return;
	RpClump *clump = ped->GetClump();
	if(clump == nil)
		return;
	CVisibilityPlugins::SetClumpAlpha(clump, 255);
	ped->bIsVisible = visible;
	if(!RpAnimBlendClumpIsInitialized(clump))
		return;

	AnimationId targetAnim = ANIM_STD_IDLE;
	AssocGroupId targetGroup = ped->m_animGroup;
	bool oneShotNoLoop = false;
	bool targetIsPartial = false;
	const NetPedAnimState st = static_cast<NetPedAnimState>(explicitAnimState);
	if(!alive || st == NetPedAnimState::Dead){
		// Death animations only exist in ASSOCGRP_STD; using ped->m_animGroup on non-STD peds indexes out of bounds.
		targetAnim = ANIM_STD_KO_SHOT_FACE;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
		targetIsPartial = true;
	}else if(inVehicle){
		targetAnim = (seatIndex == 0)
			? (lowVehicle ? ANIM_STD_CAR_SIT_LO : ANIM_STD_CAR_SIT)
			: (lowVehicle ? ANIM_STD_CAR_SIT_P_LO : ANIM_STD_CAR_SIT_P);
		targetGroup = ASSOCGRP_STD;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::HitStagger){
		targetAnim = ANIM_STD_HIT_FRONT;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::Knockdown){
		targetAnim = ANIM_STD_HIT_FLOOR;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::GetUp){
		targetAnim = ANIM_STD_GET_UP;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::DuckCower){
		targetAnim = ANIM_STD_HANDSCOWER;
		targetGroup = ASSOCGRP_STD;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::MeleeAttack){
		targetAnim = ANIM_STD_PUNCH;
		targetGroup = ASSOCGRP_STD;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::GunAimFire){
		targetAnim = ANIM_STD_WEAPON_HGUN_BODY;
		targetGroup = ASSOCGRP_STD;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::IdleChat){
		targetAnim = ANIM_STD_CHAT;
		targetGroup = ASSOCGRP_STD;
	}else if(st == NetPedAnimState::EnteringCar){
		targetAnim = lowVehicle ? ANIM_STD_CAR_GET_IN_LO_LHS : ANIM_STD_CAR_GET_IN_LHS;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::ExitingCar){
		targetAnim = lowVehicle ? ANIM_STD_GETOUT_LO_LHS : ANIM_STD_GETOUT_LHS;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::Carjacking){
		targetAnim = lowVehicle ? ANIM_STD_CAR_PULL_OUT_PED_LO_LHS : ANIM_STD_CAR_PULL_OUT_PED_LHS;
		targetGroup = ASSOCGRP_STD;
		oneShotNoLoop = true;
		targetIsPartial = true;
	}else if(st == NetPedAnimState::SprintFlee || horizSpeed >= 5.6f || (sprinting && horizSpeed >= 3.6f)){
		targetAnim = ANIM_STD_RUNFAST;
	}else if(st == NetPedAnimState::Run || horizSpeed >= (lastAnimId == ANIM_STD_RUN ? 1.85f : 2.35f)){
		targetAnim = ANIM_STD_RUN;
	}else if(st == NetPedAnimState::Walk || horizSpeed >= (lastAnimId == ANIM_STD_WALK ? 0.20f : 0.42f)){
		targetAnim = ANIM_STD_WALK;
	}

	// CAnimManager::BlendAnimation only fades out animations sharing the same IsPartial() flag.
	// Explicitly purge any non-target partial associations (e.g., finished GET_UP, HIT_FLOOR, CAR_SIT,
	// or CWorld-injected HIGHIMPACT/EVADE_DIVE) so locomotion anims like RUN/IDLE are never masked.
	if(CAnimBlendClumpData *clumpData = *RPANIMBLENDCLUMPDATA(clump)){
		CAnimBlendLink *link = clumpData->link.next;
		while(link != nil){
			CAnimBlendLink *nextLink = link->next;
			CAnimBlendAssociation *assoc = CAnimBlendAssociation::FromLink(link);
			if(assoc != nil && assoc->IsPartial() && assoc->animId != targetAnim){
				delete assoc;
			}
			link = nextLink;
		}
	}
	(void)targetIsPartial;

	float animSpeed = 1.0f;
	if(targetAnim == ANIM_STD_WALK && horizSpeed > 0.1f)
		animSpeed = std::clamp(horizSpeed / 1.45f, 0.72f, 1.32f);
	else if(targetAnim == ANIM_STD_RUN && horizSpeed > 0.5f)
		animSpeed = std::clamp(horizSpeed / 3.85f, 0.76f, 1.24f);
	else if(targetAnim == ANIM_STD_RUNFAST && horizSpeed > 1.0f)
		animSpeed = std::clamp(horizSpeed / 5.85f, 0.82f, 1.20f);

	CAnimBlendAssociation *activeAssoc = RpAnimBlendClumpGetAssociation(clump, targetAnim);
	if(static_cast<int32>(targetAnim) != lastAnimId || activeAssoc == nil){
		activeAssoc = CAnimManager::BlendAnimation(clump, targetGroup, targetAnim, inVehicle ? 100.0f : 7.0f);
		if(activeAssoc != nil){
			if(oneShotNoLoop)
				activeAssoc->flags &= ~(ASSOC_REPEAT | ASSOC_FADEOUTWHENDONE);
		}
		lastAnimId = static_cast<int32>(targetAnim);
	}
	if(activeAssoc != nil){
		if(inVehicle){
			// CAR_SIT / CAR_SIT_P / *_LO hold their upright seated pose at t=0;
			// advancing their timeline plays lateral sway/crash/slump keyframes.
			activeAssoc->blendAmount = 1.0f;
			activeAssoc->blendDelta = 0.0f;
			activeAssoc->speed = 0.0f;
			activeAssoc->flags &= ~(ASSOC_RUNNING | ASSOC_REPEAT | ASSOC_DELETEFADEDOUT | ASSOC_FADEOUTWHENDONE);
			activeAssoc->SetCurrentTime(0.0f);
		}else{
			activeAssoc->speed = animSpeed;
		}
	}
	if(ped->m_movingListNode == nil)
		RpAnimBlendClumpUpdateAnimations(clump, std::clamp(dtSec, 0.001f, 0.05f));
}

static uint8_t ClassifyPedAnimState(CPed *p, bool hitStaggerActive)
{
	if(p == nil)
		return static_cast<uint8_t>(NetPedAnimState::Idle);
	if(p->DyingOrDead() || p->m_nPedState == PED_DIE || p->m_nPedState == PED_DEAD)
		return static_cast<uint8_t>(NetPedAnimState::Dead);
	if(p->m_nPedState == PED_FALL)
		return static_cast<uint8_t>(NetPedAnimState::Knockdown);
	if(p->m_nPedState == PED_GETUP)
		return static_cast<uint8_t>(NetPedAnimState::GetUp);
	if(hitStaggerActive || p->m_nPedState == PED_STAGGER)
		return static_cast<uint8_t>(NetPedAnimState::HitStagger);
	if(RpClump *clump = p->GetClump(); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIT_FRONT) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIT_BACK) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HITBYGUN_FRONT) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HITBYGUN_BACK) != nil)
			return static_cast<uint8_t>(NetPedAnimState::HitStagger);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIGHIMPACT_FRONT) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HIT_FLOOR) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_FALL_COLLAPSE) != nil)
			return static_cast<uint8_t>(NetPedAnimState::Knockdown);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_GET_UP_FRONT) != nil)
			return static_cast<uint8_t>(NetPedAnimState::GetUp);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_HANDSCOWER) != nil ||
		   RpAnimBlendClumpGetAssociation(clump, ANIM_STD_DUCK_DOWN) != nil)
			return static_cast<uint8_t>(NetPedAnimState::DuckCower);
	}
	if(p->bIsDucking || p->m_nWaitState == WAITSTATE_PLAYANIM_DUCK ||
	   p->m_nWaitState == WAITSTATE_PLAYANIM_COWER ||
	   p->m_nWaitState == WAITSTATE_PLAYANIM_HANDSCOWER)
		return static_cast<uint8_t>(NetPedAnimState::DuckCower);
	if(p->m_nPedState == PED_ATTACK || p->m_nPedState == PED_FIGHT)
		return static_cast<uint8_t>(NetPedAnimState::MeleeAttack);
	if(RpClump *clump = p->GetClump(); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_PUNCH) != nil)
			return static_cast<uint8_t>(NetPedAnimState::MeleeAttack);
		if(RpAnimBlendClumpGetAssociation(clump, ANIM_STD_CHAT) != nil)
			return static_cast<uint8_t>(NetPedAnimState::IdleChat);
	}
	if(p->m_nPedState == PED_CHAT)
		return static_cast<uint8_t>(NetPedAnimState::IdleChat);
	if(p->m_nPedState == PED_AIM_GUN)
		return static_cast<uint8_t>(NetPedAnimState::GunAimFire);
	const CVector vel = p->GetMoveSpeed();
	const float spd = std::hypot(vel.x * 50.0f, vel.y * 50.0f);
	if(p->m_nMoveState == PEDMOVE_SPRINT || spd >= 5.6f)
		return static_cast<uint8_t>(NetPedAnimState::SprintFlee);
	if(p->m_nPedState == PED_FLEE_POS || p->m_nPedState == PED_FLEE_ENTITY ||
	   p->m_nMoveState == PEDMOVE_RUN || spd >= 2.2f)
		return static_cast<uint8_t>(NetPedAnimState::Run);
	if(p->m_nMoveState == PEDMOVE_WALK || spd >= 0.35f)
		return static_cast<uint8_t>(NetPedAnimState::Walk);
	return static_cast<uint8_t>(NetPedAnimState::Idle);
}

static void ApplyAuthoritativePedInteraction(CPed *p, const EntityInteractionNotification &ev)
{
	if(p == nil || p->DyingOrDead() || p->bInVehicle)
		return;
	const CVector pedPos = p->GetPosition();
	const CVector2D threatPos(ev.sourcePos.x, ev.sourcePos.y);
	const float awayYaw = std::atan2(-(pedPos.x - ev.sourcePos.x), pedPos.y - ev.sourcePos.y);

	if(ev.kind == EntityInteractionKind::VehicleBump){
		const float push = std::clamp(ev.intensity * 0.015f, 0.04f, 0.22f);
		p->m_vecMoveSpeed.x += ev.impulseDir.x * push;
		p->m_vecMoveSpeed.y += ev.impulseDir.y * push;
		p->m_vecMoveSpeed.z = std::max(p->m_vecMoveSpeed.z, 0.06f);
		if(ev.intensity >= 3.2f){
			p->Say(SOUND_PED_DAMAGE);
			p->SetFall(1100, ANIM_STD_HIGHIMPACT_FRONT, 1);
			p->m_fleeFromPosX = threatPos.x;
			p->m_fleeFromPosY = threatPos.y;
			p->m_fleeTimer = CTimer::GetTimeInMilliseconds() + 15000u;
		}else{
			p->Say(SOUND_PED_EVADE);
			if(RpClump *clump = p->GetClump(); clump != nil && RpAnimBlendClumpIsInitialized(clump))
				CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, ANIM_STD_HIT_FRONT, 8.0f);
			p->m_fRotationDest = awayYaw;
			p->SetFlee(threatPos, 15000);
			p->SetMoveState(PEDMOVE_RUN);
			p->SetMoveAnim();
		}
	}else if(ev.kind == EntityInteractionKind::MeleeHit || ev.kind == EntityInteractionKind::BulletHit){
		p->Say(ev.kind == EntityInteractionKind::BulletHit ? SOUND_PED_BULLET_HIT : SOUND_PED_HIT);
		if(RpClump *clump = p->GetClump(); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
			const AnimationId hitAnim = (ev.kind == EntityInteractionKind::BulletHit)
				? ANIM_STD_HITBYGUN_FRONT
				: ANIM_STD_HIT_FRONT;
			CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, hitAnim, 8.0f);
		}
		const float push = (ev.kind == EntityInteractionKind::MeleeHit) ? 0.09f : 0.05f;
		p->m_vecMoveSpeed.x += ev.impulseDir.x * push;
		p->m_vecMoveSpeed.y += ev.impulseDir.y * push;
		p->m_fRotationDest = awayYaw;
		p->SetFlee(threatPos, 15000);
		p->SetMoveState(PEDMOVE_RUN);
		p->SetMoveAnim();
	}else if(ev.kind == EntityInteractionKind::GunshotPanic){
		if(p->m_nPedState != PED_FALL && p->m_nPedState != PED_GETUP){
			p->Say(SOUND_PED_FLEE_RUN);
			p->m_fRotationDest = awayYaw;
			p->SetFlee(threatPos, 12000);
			p->SetMoveState(PEDMOVE_RUN);
			p->SetMoveAnim();
		}
	}
}

static void ClearProxyLeftWeapon(CPed *ped, RpAtomic *&leftWeaponAtomic, int32 &equippedLeftWeaponType)
{
	if(leftWeaponAtomic != nil){
		if(ped != nil && ped->GetClump() != nil)
			RpClumpRemoveAtomic(ped->GetClump(), leftWeaponAtomic);
		RpAtomicSetFrame(leftWeaponAtomic, nil);
		RpAtomicDestroy(leftWeaponAtomic);
		leftWeaponAtomic = nil;
	}
	equippedLeftWeaponType = WEAPONTYPE_UNARMED;
}

static void SyncProxyHeldWeapon(CPed *ped, int32 &equippedWeaponType,
                                int32 &equippedLeftWeaponType, RpAtomic *&leftWeaponAtomic,
                                const NetVrRigSnapshot &rig)
{
	if(ped == nil)
		return;
	auto ensureWeaponModelLoaded = [](int32 wepType) -> CBaseModelInfo * {
		if(wepType <= WEAPONTYPE_UNARMED || wepType >= WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
			return nil;
		CWeaponInfo *wi = CWeaponInfo::GetWeaponInfo(static_cast<eWeaponType>(wepType));
		if(wi == nil || wi->m_nModelId <= 0)
			return nil;
		CBaseModelInfo *mi = CModelInfo::GetModelInfo(wi->m_nModelId);
		if(mi == nil || mi->GetModelType() != MITYPE_SIMPLE)
			return nil;
		if(!CStreaming::HasModelLoaded(wi->m_nModelId) || mi->GetRwObject() == nil){
			CStreaming::RequestModel(wi->m_nModelId, STREAMFLAGS_DONT_REMOVE);
			CStreaming::LoadAllRequestedModels(false);
		}
		if(!CStreaming::HasModelLoaded(wi->m_nModelId) || mi->GetRwObject() == nil)
			return nil;
		return mi;
	};

	// 1. Right hand (PED_HANDR via native CPed weapon model) — ONLY when right hand holds a weapon.
	int32 desiredRight = WEAPONTYPE_UNARMED;
	if(rig.rightHand.propKind == VrHandPropKind::Weapon &&
	   rig.rightHand.weaponType > WEAPONTYPE_UNARMED &&
	   rig.rightHand.weaponType < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS){
		desiredRight = static_cast<int32>(rig.rightHand.weaponType);
	}
	if(desiredRight != equippedWeaponType){
		if(desiredRight == WEAPONTYPE_UNARMED){
			ped->RemoveWeaponModel(ped->m_wepModelID);
			ped->SetCurrentWeapon(WEAPONTYPE_UNARMED);
			equippedWeaponType = WEAPONTYPE_UNARMED;
		}else if(ensureWeaponModelLoaded(desiredRight) != nil){
			const eWeaponType wt = static_cast<eWeaponType>(desiredRight);
			ped->GiveWeapon(wt, 9999);
			ped->SetCurrentWeapon(wt);
			equippedWeaponType = desiredRight;
		}
	}

	// 2. Left hand (PED_HANDL via managed RpAtomic) — supports left-handed & dual-wield play.
	int32 desiredLeft = WEAPONTYPE_UNARMED;
	if(rig.leftHand.propKind == VrHandPropKind::Weapon &&
	   rig.leftHand.weaponType > WEAPONTYPE_UNARMED &&
	   rig.leftHand.weaponType < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS){
		desiredLeft = static_cast<int32>(rig.leftHand.weaponType);
	}
	if(desiredLeft != equippedLeftWeaponType){
		ClearProxyLeftWeapon(ped, leftWeaponAtomic, equippedLeftWeaponType);
		if(desiredLeft != WEAPONTYPE_UNARMED && ped->GetClump() != nil &&
		   ped->m_pFrames[PED_HANDL] != nil && ped->m_pFrames[PED_HANDL]->frame != nil){
			if(CBaseModelInfo *mi = ensureWeaponModelLoaded(desiredLeft)){
				RpAtomic *atomic = (RpAtomic *)(mi->CreateInstance());
				if(atomic != nil){
					RwFrame *oldFrame = RpAtomicGetFrame(atomic);
					RpAtomicSetFrame(atomic, ped->m_pFrames[PED_HANDL]->frame);
					if(oldFrame != nil)
						RwFrameDestroy(oldFrame);
					RpClumpAddAtomic(ped->GetClump(), atomic);
					leftWeaponAtomic = atomic;
					equippedLeftWeaponType = desiredLeft;
				}
			}
		}
	}
}

static void PlayRemoteWeaponFireEffects(CPed *shooterPed, const WeaponFireNotification &ev)
{
	const CVector muzzle = ClampToSafeWorldSectorBounds(ev.muzzlePos);
	CVector dir(ev.aimDir.x, ev.aimDir.y, ev.aimDir.z);
	if(dir.MagnitudeSqr() < 1e-6f)
		dir = CVector(0.0f, 1.0f, 0.0f);
	else
		dir.Normalise();

	const eWeaponType wt = (ev.weaponType < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
		? static_cast<eWeaponType>(ev.weaponType)
		: WEAPONTYPE_COLT45;

	auto emitShotImpact = [&](const CVector &pt, const CVector &normal, uint8_t hitKind) {
		if(hitKind == WEAPON_HIT_PED || hitKind == WEAPON_HIT_PLAYER){
			CParticle::AddParticle(PARTICLE_BLOOD, pt, normal * 0.06f);
			CParticle::AddParticle(PARTICLE_BLOOD, pt, normal * 0.10f);
		}else if(hitKind == WEAPON_HIT_VEHICLE){
			CParticle::AddParticle(PARTICLE_SPARK_SMALL, pt, normal * 0.16f);
			CParticle::AddParticle(PARTICLE_SPARK_SMALL, pt, normal * 0.10f);
			CParticle::AddParticle(PARTICLE_GUNSMOKE2, pt, normal * 0.06f, nil, 0.03f);
		}else{
			CParticle::AddParticle(PARTICLE_SPARK_SMALL, pt, normal * 0.12f);
			CParticle::AddParticle(PARTICLE_GUNSMOKE2, pt, normal * 0.06f, nil, 0.03f);
		}
	};

	if(wt == WEAPONTYPE_FLAMETHROWER){
		CPointLights::AddLight(CPointLights::LIGHT_POINT,
			muzzle + dir * 1.8f, CVector(0.0f, 0.0f, 0.0f), 11.0f,
			1.0f, 0.52f, 0.08f, CPointLights::FOG_NONE, false);
		for(int k = 0; k < 6; ++k){
			const float step = 0.25f + 0.35f * float(k);
			const CVector fp = muzzle + dir * step;
			const float jetSpeed = 0.28f + 0.05f * float(k);
			const float jitterX = (float(((ev.shotSeq + k * 13) & 7) - 3)) * 0.012f;
			const float jitterY = (float(((ev.shotSeq + k * 29) & 7) - 3)) * 0.012f;
			const float jitterZ = 0.015f + (float(((ev.shotSeq + k * 7) & 3)) * 0.008f);
			const CVector fvel(dir.x * jetSpeed + jitterX, dir.y * jetSpeed + jitterY, dir.z * jetSpeed + jitterZ);
			CParticle::AddParticle(PARTICLE_FLAME, fp, fvel, nil, 0.22f + 0.06f * float(k));
		}
	}else if(wt != WEAPONTYPE_UNARMED && wt != WEAPONTYPE_BASEBALLBAT &&
	         wt != WEAPONTYPE_GRENADE && wt != WEAPONTYPE_MOLOTOV &&
	         wt != WEAPONTYPE_ROCKETLAUNCHER && wt != WEAPONTYPE_DETONATOR){
		CPointLights::AddLight(CPointLights::LIGHT_POINT,
			muzzle, CVector(0.0f, 0.0f, 0.0f), wt == WEAPONTYPE_SHOTGUN ? 7.0f : 5.0f,
			1.0f, 0.8f, 0.0f, CPointLights::FOG_NONE, false);

		CVector flashPos = muzzle;
		const float flashScale = (wt == WEAPONTYPE_SHOTGUN || wt == WEAPONTYPE_SNIPERRIFLE) ? 0.12f : 0.08f;
		CParticle::AddParticle(PARTICLE_GUNFLASH_NOANIM, flashPos, CVector(0.0f, 0.0f, 0.0f), nil, flashScale);
		flashPos += dir * 0.06f;
		CParticle::AddParticle(PARTICLE_GUNFLASH_NOANIM, flashPos, CVector(0.0f, 0.0f, 0.0f), nil, flashScale * 0.65f);
		flashPos += dir * 0.05f;
		CParticle::AddParticle(PARTICLE_GUNFLASH_NOANIM, flashPos, CVector(0.0f, 0.0f, 0.0f), nil, flashScale * 0.40f);
		CParticle::AddParticle(PARTICLE_GUNSMOKE2, muzzle, dir * 0.14f, nil, 0.03f);

		if(wt == WEAPONTYPE_SHOTGUN){
			for(uint8_t p = 0; p < 6u; ++p){
				const Vec3 pd = ComputeShotgunPelletDir(ev.aimDir, ev.spreadSeed, p);
				const CVector pDir(pd.x, pd.y, pd.z);
				CVector pEnd = ClampToSafeWorldSectorBounds({
					ev.muzzlePos.x + pd.x * 32.0f,
					ev.muzzlePos.y + pd.y * 32.0f,
					ev.muzzlePos.z + pd.z * 32.0f
				});
				CVector pNorm = -pDir;
				uint8_t pHitKind = WEAPON_HIT_WORLD;
				bool pHit = false;
				CColPoint hit{};
				CEntity *hitEnt = nil;
				CEntity *savedIgnore = CWorld::pIgnoreEntity;
				CWorld::pIgnoreEntity = shooterPed;
				if(CWorld::ProcessLineOfSight(muzzle, pEnd, hit, hitEnt,
					true, true, true, true, true, false, false)){
					pEnd = hit.point;
					pNorm = hit.normal;
					pHit = true;
					if(hitEnt != nil && hitEnt->IsPed()) pHitKind = WEAPON_HIT_PED;
					else if(hitEnt != nil && hitEnt->IsVehicle()) pHitKind = WEAPON_HIT_VEHICLE;
				}
				CWorld::pIgnoreEntity = savedIgnore;
				CVector traceStart = muzzle;
				CBulletTraces::AddTrace(&traceStart, &pEnd);
				if(pHit)
					emitShotImpact(pEnd, pNorm, pHitKind);
				else if(p == 0 && ev.hasImpact)
					emitShotImpact(ClampToSafeWorldSectorBounds(ev.impactPos), -dir, ev.hitKind);
			}
		}else{
			CVector impact = ev.hasImpact
				? ClampToSafeWorldSectorBounds(ev.impactPos)
				: ClampToSafeWorldSectorBounds({
					ev.muzzlePos.x + dir.x * 75.0f,
					ev.muzzlePos.y + dir.y * 75.0f,
					ev.muzzlePos.z + dir.z * 75.0f
				});
			CVector impactNormal = -dir;
			uint8_t hitKind = ev.hitKind;
			if(!ev.hasImpact){
				CColPoint hit{};
				CEntity *hitEnt = nil;
				CEntity *savedIgnore = CWorld::pIgnoreEntity;
				CWorld::pIgnoreEntity = shooterPed;
				if(CWorld::ProcessLineOfSight(muzzle, impact, hit, hitEnt,
					true, true, true, true, true, false, false)){
					impact = hit.point;
					impactNormal = hit.normal;
					if(hitEnt != nil && hitEnt->IsPed()) hitKind = WEAPON_HIT_PED;
					else if(hitEnt != nil && hitEnt->IsVehicle()) hitKind = WEAPON_HIT_VEHICLE;
				}
				CWorld::pIgnoreEntity = savedIgnore;
			}
			CVector traceStart = muzzle;
			CBulletTraces::AddTrace(&traceStart, &impact);
			emitShotImpact(impact, impactNormal, hitKind);
		}
	}

	if(shooterPed != nil && shooterPed->m_audioEntityId >= 0 && DMAudio.IsAudioInitialised()){
		// Swap only the weapon-type enum across PlayOneShot (never GiveWeapon/AddWeaponModel)
		// so left-handed shots play the exact gun sound without spawning a ghost weapon on PED_HANDR.
		CWeapon *activeSlot = shooterPed->GetWeapon();
		const eWeaponType prevWep = (activeSlot != nil) ? activeSlot->m_eWeaponType : WEAPONTYPE_UNARMED;
		if(activeSlot != nil && wt > WEAPONTYPE_UNARMED && wt < WEAPONTYPE_TOTAL_INVENTORY_WEAPONS)
			activeSlot->m_eWeaponType = wt;
		if(wt == WEAPONTYPE_BASEBALLBAT){
			DMAudio.PlayOneShot(shooterPed->m_audioEntityId, SOUND_WEAPON_BAT_ATTACK, 0.0f);
		}else if(wt == WEAPONTYPE_FLAMETHROWER){
			DMAudio.PlayOneShot(shooterPed->m_audioEntityId, SOUND_WEAPON_FLAMETHROWER_FIRE, 0.0f);
		}else if(wt != WEAPONTYPE_UNARMED){
			DMAudio.PlayOneShot(shooterPed->m_audioEntityId, SOUND_WEAPON_SHOT_FIRED, 0.0f);
		}
		if(activeSlot != nil)
			activeSlot->m_eWeaponType = prevWep;
	}
}

static CPed *SpawnSeatedVehicleDriverProxy(uint16_t modelId, const CVector &pos)
{
	int32 mid = modelId ? static_cast<int32>(modelId) : MI_MALE01;
	CBaseModelInfo *mi = CModelInfo::GetModelInfo(mid);
	if(mi == nil || mid == kClaudeModelId){
		mid = MI_MALE01;
		mi = CModelInfo::GetModelInfo(mid);
	}
	if(mi == nil)
		return nil;
	if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil){
		CStreaming::RequestModel(mid, STREAMFLAGS_DONT_REMOVE);
		CStreaming::LoadAllRequestedModels(false);
	}
	if(!CStreaming::HasModelLoaded(mid) || mi->GetRwObject() == nil)
		return nil;

	CCivilianPed *ped = new CCivilianPed(PEDTYPE_CIVMALE, mid);
	if(ped == nil)
		return nil;
	ped->SetPosition(ClampToSafeWorldSectorBounds({ pos.x, pos.y, pos.z }));
	ped->SetObjective(OBJECTIVE_NONE);
	ped->SetIdle();
	ped->CharCreatedBy = MISSION_CHAR;
	ped->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
	ped->m_fHealth = 100.0f;
	ped->bBulletProof = true;
	ped->bFireProof = true;
	ped->bCollisionProof = true;
	ped->bMeleeProof = true;
	ped->bExplosionProof = true;
	ped->bUsesCollision = false;
	ped->bRespondsToThreats = false;
	ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	CWorld::Add(ped);
	ped->RemoveFromMovingList();
	ped->SetIsStatic(true);
	return ped;
}

static void OpenStudioVehicleDoorForSeat(CVehicle *veh, uint8_t seatIndex, float openRatio)
{
	if(veh == nil || !veh->IsCar())
		return;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	int32 node = CAR_DOOR_LF;
	eDoors door = DOOR_FRONT_LEFT;
	switch(DoorSideForSeat(seatIndex)){
	case VehicleDoorSide::DriverLeft:     node = CAR_DOOR_LF; door = DOOR_FRONT_LEFT;  break;
	case VehicleDoorSide::PassengerRight: node = CAR_DOOR_RF; door = DOOR_FRONT_RIGHT; break;
	case VehicleDoorSide::RearLeft:
		if(car->m_aCarNodes[CAR_DOOR_LR] != nil){ node = CAR_DOOR_LR; door = DOOR_REAR_LEFT; }
		else{ node = CAR_DOOR_LF; door = DOOR_FRONT_LEFT; }
		break;
	case VehicleDoorSide::RearRight:
		if(car->m_aCarNodes[CAR_DOOR_RR] != nil){ node = CAR_DOOR_RR; door = DOOR_REAR_RIGHT; }
		else{ node = CAR_DOOR_RF; door = DOOR_FRONT_RIGHT; }
		break;
	}
	if(car->m_aCarNodes[node] != nil)
		car->OpenDoor(node, door, openRatio);
}

static void PositionPedInVehicleSeat(CPed *ped, CVehicle *veh, uint8_t seatIndex, int32 &lastAnimId, float dtSec, bool alive,
                                     const NetPedAnimLayer *bodyAnim = nullptr)
{
	if(ped == nil || veh == nil)
		return;
	CVector seat(0.45f, 0.0f, 0.15f);
	if(CVehicleModelInfo *mi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(veh->GetModelIndex())))
		seat = mi->GetFrontSeatPosn();
	const float absX = std::fabs(seat.x) > 0.05f ? std::fabs(seat.x) : 0.45f;
	float localX = (seatIndex == 0 || seatIndex == 2) ? -absX : absX;
	const float localY = (seatIndex >= 2) ? (seat.y - 0.80f) : seat.y;
	const float localZ = seat.z + 0.04f;
	if(veh->IsBoat())
		localX = 0.0f;

	const CMatrix &vm = veh->GetMatrix();
	const CVector worldPos = vm * CVector(localX, localY, localZ);
	ped->GetMatrix().GetRight() = vm.GetRight();
	ped->GetMatrix().GetForward() = vm.GetForward();
	ped->GetMatrix().GetUp() = vm.GetUp();
	ped->SetPosition(ClampToSafeWorldSectorBounds({ worldPos.x, worldPos.y, worldPos.z }));
	const float vehHeading = vm.GetForward().Heading();
	ped->m_fRotationCur = vehHeading;
	ped->m_fRotationDest = vehHeading;
	ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
	ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
	const bool replicatedDriveBy = alive && bodyAnim != nullptr && bodyAnim->Valid() &&
		(bodyAnim->animId == static_cast<uint8_t>(ANIM_STD_CAR_DRIVEBY_LEFT) ||
		 bodyAnim->animId == static_cast<uint8_t>(ANIM_STD_CAR_DRIVEBY_RIGHT));
	if(replicatedDriveBy && anim_sync::ApplyReplicatedPlayerBodyAnim(ped, *bodyAnim, lastAnimId, dtSec)){
		// Replicated driver lean-out Uzi drive-by pose.
	}else{
		UpdatePedLocomotionAnim(ped, lastAnimId, 0.0f, alive, false, dtSec, true, seatIndex, veh->bLowVehicle, 0, !veh->bIsBus);
	}
	ped->GetMatrix().UpdateRW();
	ped->UpdateRwFrame();
	ped->RemoveAndAdd();
}

static bool StudioProbeGround(float x, float y, float refZ, float &outGroundZ, void *)
{
	if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(refZ))
		return false;
	const CVector safe = ClampToSafeWorldSectorBounds({ x, y, refZ });
	const float windows[3][2] = {
		{ safe.z + 1.05f, safe.z - 6.0f },
		{ safe.z + 4.5f,  safe.z - 20.0f },
		{ 120.0f,         -40.0f }
	};
	for(int wi = 0; wi < 3; ++wi){
		CColPoint hit{};
		CEntity *ent = nil;
		if(CWorld::ProcessVerticalLine(
			CVector(safe.x, safe.y, windows[wi][0]), windows[wi][1], hit, ent,
			/*buildings=*/true, /*vehicles=*/false, /*peds=*/false,
			/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false, nil)){
			if(hit.normal.z >= 0.55f){
				// Prevent ratcheting from street level onto ledges/rooftops.
				if(safe.z > -50.0f && hit.point.z > safe.z + (wi == 0 ? 0.95f : 1.8f))
					continue;
				if(!CWorld::GetIsLineOfSightClear(
					CVector(safe.x, safe.y, hit.point.z + 0.35f),
					CVector(safe.x, safe.y, hit.point.z + 2.15f),
					/*buildings=*/true, /*vehicles=*/false, /*peds=*/false,
					/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false))
					continue;
				outGroundZ = hit.point.z;
				return true;
			}
		}
	}
	return false;
}

static bool StudioCanPuppetMoveTo(const Vec3 &fromPos, const Vec3 &toPos, bool inVehicle, void *)
{
	const CVector a = ClampToSafeWorldSectorBounds(fromPos);
	const CVector b = ClampToSafeWorldSectorBounds(toPos);
	const float zLow = inVehicle ? 0.25f : 0.10f;
	const float zHigh = inVehicle ? 0.95f : 0.65f;
	if(!CWorld::GetIsLineOfSightClear(
		CVector(a.x, a.y, a.z + zLow),
		CVector(b.x, b.y, b.z + zLow),
		/*buildings=*/true, /*vehicles=*/false, /*peds=*/false,
		/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false))
		return false;
	if(!CWorld::GetIsLineOfSightClear(
		CVector(a.x, a.y, a.z + zHigh),
		CVector(b.x, b.y, b.z + zHigh),
		/*buildings=*/true, /*vehicles=*/false, /*peds=*/false,
		/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false))
		return false;
	const float radius = inVehicle ? 1.15f : 0.38f;
	const float probeZ = b.z + (inVehicle ? 0.45f : 0.20f);
	return CWorld::TestSphereAgainstWorld(
		CVector(b.x, b.y, probeZ), radius, nil,
		/*buildings=*/true, /*vehicles=*/false, /*peds=*/false,
		/*objects=*/true, /*dummies=*/true, /*seeThrough=*/false) == nil;
}

static bool StudioFindNextPathTarget(const Vec3 &fromPos, const Vec3 &goalPos, bool inVehicle, Vec3 &outWaypoint, void *)
{
	const CVector a = ClampToSafeWorldSectorBounds(fromPos);
	const CVector g = ClampToSafeWorldSectorBounds(goalPos);
	CPathNode *nodes[32]{};
	int16 numNodes = 0;
	float dist = 0.0f;
	ThePaths.DoPathSearch(
		inVehicle ? PATH_CAR : PATH_PED,
		a, -1, g, nodes, &numNodes, 32, nil, &dist, 260.0f, -1);
	if(numNodes <= 0)
		return false;
	const float minStepSq = inVehicle ? (3.5f * 3.5f) : (1.8f * 1.8f);
	for(int16 i = 0; i < numNodes; ++i){
		if(nodes[i] == nil)
			continue;
		const CVector p = nodes[i]->GetPosition();
		const float dx = p.x - a.x;
		const float dy = p.y - a.y;
		if(dx * dx + dy * dy >= minStepSq || i == numNodes - 1){
			outWaypoint = { p.x, p.y, p.z };
			return true;
		}
	}
	return false;
}

static bool IsLawVehicleModel(int32 model)
{
	return model == MI_POLICE || model == MI_ENFORCER || model == MI_FBICAR ||
	       model == MI_BARRACKS || model == MI_RHINO || model == MI_PREDATOR;
}

static bool IsLawPedModel(int32 model)
{
	return model == MI_COP || model == MI_SWAT || model == MI_FBI || model == MI_ARMY;
}

static uint8_t ExtractVehicleDamageMask(CVehicle *veh)
{
	if(veh == nil || !veh->IsCar())
		return 0u;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	uint8_t mask = 0u;
	if(car->Damage.GetDoorStatus(DOOR_BONNET) != DOOR_STATUS_OK) mask |= VEH_DMG_BONNET;
	if(car->Damage.GetDoorStatus(DOOR_BOOT) != DOOR_STATUS_OK) mask |= VEH_DMG_BOOT;
	if(car->Damage.GetDoorStatus(DOOR_FRONT_LEFT) != DOOR_STATUS_OK) mask |= VEH_DMG_DOOR_FL;
	if(car->Damage.GetDoorStatus(DOOR_FRONT_RIGHT) != DOOR_STATUS_OK) mask |= VEH_DMG_DOOR_FR;
	if(car->Damage.GetPanelStatus(VEHBUMPER_FRONT) != PANEL_STATUS_OK) mask |= VEH_DMG_BUMP_FRONT;
	if(car->Damage.GetPanelStatus(VEHBUMPER_REAR) != PANEL_STATUS_OK) mask |= VEH_DMG_BUMP_REAR;
	if(car->Damage.GetPanelStatus(VEHPANEL_WINDSCREEN) != PANEL_STATUS_OK) mask |= VEH_DMG_WINDSCREEN;
	if(car->Damage.GetEngineStatus() >= ENGINE_STATUS_SMOKE) mask |= VEH_DMG_ENGINE_SMOKE;
	return mask;
}

static void ApplyVehicleDamageMask(CVehicle *veh, uint8_t desiredMask, uint8_t &appliedMask)
{
	if(veh == nil || !veh->IsCar() || desiredMask == appliedMask)
		return;
	CAutomobile *car = static_cast<CAutomobile *>(veh);
	const uint8_t added = static_cast<uint8_t>(desiredMask & ~appliedMask);
	if((added & VEH_DMG_BONNET) && car->IsComponentPresent(CAR_BONNET)){
		car->Damage.SetDoorStatus(DOOR_BONNET, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_BONNET, DOOR_BONNET, true);
	}
	if((added & VEH_DMG_BOOT) && car->IsComponentPresent(CAR_BOOT)){
		car->Damage.SetDoorStatus(DOOR_BOOT, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_BOOT, DOOR_BOOT, true);
	}
	if((added & VEH_DMG_DOOR_FL) && car->IsComponentPresent(CAR_DOOR_LF)){
		car->Damage.SetDoorStatus(DOOR_FRONT_LEFT, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_DOOR_LF, DOOR_FRONT_LEFT, true);
	}
	if((added & VEH_DMG_DOOR_FR) && car->IsComponentPresent(CAR_DOOR_RF)){
		car->Damage.SetDoorStatus(DOOR_FRONT_RIGHT, DOOR_STATUS_SMASHED);
		car->SetDoorDamage(CAR_DOOR_RF, DOOR_FRONT_RIGHT, true);
	}
	if((added & VEH_DMG_BUMP_FRONT) && car->IsComponentPresent(CAR_BUMP_FRONT)){
		car->Damage.SetPanelStatus(VEHBUMPER_FRONT, PANEL_STATUS_SMASHED1);
		car->SetBumperDamage(CAR_BUMP_FRONT, VEHBUMPER_FRONT, true);
	}
	if((added & VEH_DMG_BUMP_REAR) && car->IsComponentPresent(CAR_BUMP_REAR)){
		car->Damage.SetPanelStatus(VEHBUMPER_REAR, PANEL_STATUS_SMASHED1);
		car->SetBumperDamage(CAR_BUMP_REAR, VEHBUMPER_REAR, true);
	}
	if((added & VEH_DMG_WINDSCREEN) && car->IsComponentPresent(CAR_WINDSCREEN)){
		car->Damage.SetPanelStatus(VEHPANEL_WINDSCREEN, PANEL_STATUS_SMASHED1);
		car->SetPanelDamage(CAR_WINDSCREEN, VEHPANEL_WINDSCREEN, true);
	}
	if((added & VEH_DMG_ENGINE_SMOKE) && car->Damage.GetEngineStatus() < ENGINE_STATUS_SMOKE){
		car->Damage.SetEngineStatus(ENGINE_STATUS_SMOKE);
	}
	if(desiredMask == 0u && appliedMask != 0u)
		car->Fix();
	appliedMask = desiredMask;
}

static void PrepareVehicleExtrasBeforeSpawn(uint16_t modelId, int8_t extra0, int8_t extra1)
{
	CVehicleModelInfo *vmi = static_cast<CVehicleModelInfo *>(CModelInfo::GetModelInfo(modelId));
	const int32 maxComps = (vmi != nil) ? vmi->m_numComps : 0;
	auto sanitize = [maxComps](int8_t e) -> int8 {
		if(e == -2) return -2;
		if(e < 0) return -1;
		return (e < maxComps) ? static_cast<int8>(e) : -1;
	};
	CVehicleModelInfo::ms_compsToUse[0] = sanitize(extra0);
	CVehicleModelInfo::ms_compsToUse[1] = sanitize(extra1);
}

static void ResetVehicleExtrasAfterSpawn()
{
	CVehicleModelInfo::ms_compsToUse[0] = -2;
	CVehicleModelInfo::ms_compsToUse[1] = -2;
}

static void ApplyVehicleVisualAppearance(CAutomobile *car, uint8_t colour1, uint8_t colour2)
{
	if(car == nil)
		return;
	if(colour1 != 0xFFu)
		car->m_currentColour1 = colour1;
	if(colour2 != 0xFFu)
		car->m_currentColour2 = colour2;
}

static void AdvanceRemoteVehicleWheelVisuals(CVehicle *veh, const NetVehicleSnapshot &vs, float dtSec)
{
	if(veh == nil)
		return;
	veh->m_fSteerAngle = std::clamp(vs.steerAngle, -0.8f, 0.8f);
	veh->m_fGasPedal = std::max(0.0f, vs.throttleBrake);
	veh->m_fBrakePedal = std::max(0.0f, -vs.throttleBrake);
	veh->bLightsOn = vs.LightsOn();
	veh->bEngineOn = vs.EngineOn() || (std::hypot(vs.linearVel.x, vs.linearVel.y) > 0.2f);
	if(veh->IsCar()){
		CAutomobile *car = static_cast<CAutomobile *>(veh);
		const float fwdSpeedMps = DotProduct(
			car->GetForward(),
			CVector(vs.linearVel.x, vs.linearVel.y, vs.linearVel.z));
		const float dRot = -(fwdSpeedMps * std::clamp(dtSec, 0.001f, 0.05f)) / 0.35f;
		for(int w = 0; w < 4; ++w){
			car->m_aWheelRotation[w] += dRot;
			if(car->m_aWheelRotation[w] > kTwoPi)
				car->m_aWheelRotation[w] -= kTwoPi;
			else if(car->m_aWheelRotation[w] < -kTwoPi)
				car->m_aWheelRotation[w] += kTwoPi;
		}
	}
}

static RenderDebug::Camera ToRenderDebugCam(const SimulatedHmdCamera &c)
{
	const CVector safe = ClampToSafeWorldSectorBounds(c.eyePos);
	const Quat q = NormalizeQuat(c.worldRot);
	RenderDebug::Camera out{};
	out.position = { safe.x, safe.y, safe.z };
	out.rotation = { q.x, q.y, q.z, q.w };
	out.fov = std::clamp(c.horizontalFovDeg, 55.0f, 130.0f);
	return out;
}

static SimulatedHmdCamera FromRenderDebugCam(const RenderDebug::Camera &c)
{
	SimulatedHmdCamera out{};
	out.eyePos = { float(c.position[0]), float(c.position[1]), float(c.position[2]) };
	out.worldRot = NormalizeQuat({ float(c.rotation[0]), float(c.rotation[1]), float(c.rotation[2]), float(c.rotation[3]) });
	sim_math::QuatToBasis(out.worldRot, out.right, out.forward, out.up);
	out.horizontalFovDeg = float(c.fov);
	return out;
}

struct StudioState {
	inline static StudioState *sActiveInstance = nullptr;
	StartupOptions opts;
	RenderDebug::Settings renderSettings;
	RenderDebug::Camera flycam;
	double flyYaw = 0.0;
	double flyPitch = -0.35;
	RenderDebug::HoldCameraCapture flyCapture;

	// Server & discovery
	std::unique_ptr<NetCoordinator> server;
	LanDiscoveryResponder lanResponder;
	NetRoomBrokerClient brokerClient;
	std::array<uint8_t, 16> brokerToken{};
	uint32_t lastBrokerRegMs = 0;
	Clock::time_point serverStartClock = Clock::now();
	bool serverRunning = false;

	// Editable server config (mirrors LovePad Net -> LOBBY)
	int modeIdx = 1; // FreeRoamCoop
	int arenaIdx = 1; // Portland
	int trafficIdx = 1; // Low
	int wantedIdx = 2; // SharedCoop
	int maxWantedStars = 6;
	bool allowCheats = false;
	int voiceIdx = 0; // Off
	int maxPlayers = 16;
	int listenPort = kDefaultGamePort;
	char serverNameBuf[64] = "LCVR Dedicated Studio";
	char brokerIpBuf[64] = "";
	int brokerPort = kDefaultBrokerPort;

	// Display & world controls
	bool showWorld = true;
	bool dualPov = false;
	bool showSyncLabels = true;
	bool showRadar = true;
	bool bridgeLocalAmbient = false;
	bool worldClearedOnce = false;
	float hmdFovDeg = 96.0f;
	ViewportCameraConfig leftCam{ ViewportCamMode::FreeFlycam, 0 };
	ViewportCameraConfig rightCam{ ViewportCamMode::HeadsetPov, 0 };
	SimulatedHmdCamera activeLeftHmd{};
	SimulatedHmdCamera activeRightHmd{};
	int activeLeftHiddenPid = -1;
	int activeRightHiddenPid = -1;
	bool showControlPanel = true;
	bool showSimPanel = true;

	// Virtual VR clients (1 optional WASD/Mouse Puppet + up to 8 Sim-VR Bots)
	std::vector<std::unique_ptr<VirtualVrPeerInstance>> virtualPeers;
	bool puppetCaptured = false;
	bool wasPuppetCaptured = false;
	bool followPuppetPovPending = false;
	int puppetTestStage = 0;
	bool prevTabDown = false;
	bool prevF3Down = false;
	bool prevFKeyDown = false;
	bool prevGKeyDown = false;
	bool prevRKeyDown = false;
	bool prevVKeyDown = false;
	bool prevLmbDown = false;
	bool prevNumDown[7]{};
	int newBotBehaviorIdx = 0;
	int botSerial = 1;

	struct RetaliatingDriver {
		uint16_t pedNetId = kInvalidEntityId;
		uint16_t vehNetId = kInvalidEntityId;
		uint8_t targetPlayerId = kInvalidPlayerId;
		bool aggressive = false;
		bool wantsReclaimCar = false;
		bool engaged = false;
		uint32_t spawnedMs = 0;
		uint32_t lastAttackMs = 0;
		uint32_t lastSpeechMs = 0;
	};

	struct StudioActiveProjectile {
		uint16_t projectileId = 0;
		NetProjectileType type = NetProjectileType::Grenade;
		uint8_t instigatorPlayerId = kInvalidPlayerId;
		Vec3 position{};
		Vec3 velocity{};
		uint32_t expireMs = 0;
		uint32_t lastTrailMs = 0;
		CProjectile *meshObj = nil;
	};

	// 3D world materialization caches
	std::unordered_map<uint8_t, StudioAvatarProxy> avatarProxies;
	std::unordered_map<uint16_t, StudioEntityProxy> entityProxies;
	std::unordered_map<uint16_t, int32> bridgedNetToVehRef;
	std::unordered_map<int32, uint16_t> bridgedVehRefToNet;
	std::unordered_map<uint16_t, int32> bridgedNetToPedRef;
	std::unordered_map<int32, uint16_t> bridgedPedRefToNet;
	std::unordered_map<uint16_t, uint32_t> bridgedPedHitUntilMs;
	std::unordered_map<uint16_t, uint32_t> bridgedPedLastSoundStart;
	std::unordered_map<uint16_t, uint32_t> bridgedCarDriverLastSoundStart;
	std::unordered_map<uint16_t, RetaliatingDriver> retaliatingDrivers;
	// Native re3 Police Helicopter (CHeli::pHelis[0..1]) replication tracking
	std::array<CHeli *, kMaxPoliceHeliSlots> lastHeliPtrs{};
	std::array<uint16_t, kMaxPoliceHeliSlots> activeHeliNetIds{};
	std::array<uint8_t, kMaxPoliceHeliSlots> lastHeliPhase{};
	uint16_t nextHeliNetId = 1u;
	uint32_t lastHeliBroadcastMs = 0;
	uint32_t lastPoliceModelReqMs = 0;
	uint32_t lastArrestPushMs = 0;
	std::vector<StudioActiveFire> activeStudioFires;
	std::unordered_map<uint16_t, StudioActiveProjectile> activeStudioProjectiles;
	uint32_t lastStudioFireDamageMs = 0;
	double simulationSeconds = 0.0;
	double lastFrameMs = 0.0;
	uint32_t lastBridgeMs = 0;
	uint32_t lastPromotedBridgeMs = 0;
	uint32_t lastFireStepMs = 0;
	uint32_t lastBurnParticleMs = 0;
	uint32_t lastEnvSyncMs = 0;
	bool envSyncDirty = true;
	MultiAnchorScheduler multiAnchor{ 1000u };
	std::vector<StreamingAnchorCluster> activeStreamingClusters;
	int activeStreamingClusterIdx = -1;
	uint32_t lastZoneStreamMs = 0;
	bool hadConnectedPlayers = false;
	bool multiIslandPuppetPlaced = false;
	uint16_t maxObservedEntityId = 0;
	EntitySyncReport lastSyncReport{};
	std::string statusBanner = "Ready - click Start Dedicated Server";

	uint32_t ServerClockMs() const
	{
		return static_cast<uint32_t>(
			std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - serverStartClock).count());
	}

	std::string ConfigFilePath() const
	{
		if(opts.userDir.empty())
			return "net-studio.ini";
		return (std::filesystem::u8path(opts.userDir) / "net-studio.ini").u8string();
	}

	bool SaveConfigToDisk()
	{
		NetStudioSavedConfig cfg{};
		cfg.serverName = serverNameBuf;
		cfg.port = static_cast<uint16_t>(std::clamp(listenPort, 0, 65535));
		cfg.maxPlayers = static_cast<uint8_t>(std::clamp(maxPlayers, 2, 32));
		cfg.modeIdx = modeIdx;
		cfg.arenaIdx = arenaIdx;
		cfg.trafficIdx = trafficIdx;
		cfg.wantedIdx = wantedIdx;
		cfg.maxWantedStars = maxWantedStars;
		cfg.allowCheats = allowCheats;
		cfg.voiceIdx = voiceIdx;
		cfg.brokerIp = brokerIpBuf;
		cfg.brokerPort = static_cast<uint16_t>(std::clamp(brokerPort, 1, 65535));
		cfg.showWorld = showWorld;
		cfg.dualPov = dualPov;
		cfg.showSyncLabels = showSyncLabels;
		cfg.showRadar = showRadar;
		cfg.hmdFovDeg = hmdFovDeg;
		cfg.timeOfDayHour = static_cast<float>(renderSettings.hour);
		cfg.advanceClock = renderSettings.clock;
		cfg.weather = std::clamp(renderSettings.weather, 0, 3);

		const std::string path = ConfigFilePath();
		std::error_code ec;
		if(!opts.userDir.empty())
			std::filesystem::create_directories(std::filesystem::u8path(opts.userDir), ec);
		if(SaveNetStudioConfigFile(path, cfg)){
			statusBanner = "Saved configuration to net-studio.ini";
			return true;
		}
		statusBanner = "ERROR: Failed to save net-studio.ini";
		return false;
	}

	bool LoadConfigFromDisk(uint32_t cliOverrideMask)
	{
		NetStudioSavedConfig cfg{};
		if(!LoadNetStudioConfigFile(ConfigFilePath(), cfg))
			return false;
		std::snprintf(serverNameBuf, sizeof(serverNameBuf), "%s", cfg.serverName.c_str());
		if((cliOverrideMask & kCliOverridePort) == 0u) listenPort = cfg.port;
		if((cliOverrideMask & kCliOverrideMaxPlayers) == 0u) maxPlayers = cfg.maxPlayers;
		if((cliOverrideMask & kCliOverrideMode) == 0u) modeIdx = cfg.modeIdx;
		if((cliOverrideMask & kCliOverrideArena) == 0u) arenaIdx = cfg.arenaIdx;
		if((cliOverrideMask & kCliOverrideTraffic) == 0u) trafficIdx = cfg.trafficIdx;
		if((cliOverrideMask & kCliOverrideWanted) == 0u) wantedIdx = cfg.wantedIdx;
		if((cliOverrideMask & kCliOverrideMaxWantedStars) == 0u) maxWantedStars = cfg.maxWantedStars;
		if((cliOverrideMask & kCliOverrideAllowCheats) == 0u) allowCheats = cfg.allowCheats;
		voiceIdx = cfg.voiceIdx;
		if((cliOverrideMask & kCliOverrideBroker) == 0u){
			std::snprintf(brokerIpBuf, sizeof(brokerIpBuf), "%s", cfg.brokerIp.c_str());
			brokerPort = cfg.brokerPort;
		}
		if((cliOverrideMask & kCliOverrideShowWorld) == 0u) showWorld = cfg.showWorld;
		dualPov = cfg.dualPov;
		showSyncLabels = cfg.showSyncLabels;
		showRadar = cfg.showRadar;
		hmdFovDeg = cfg.hmdFovDeg;
		renderSettings.hour = static_cast<double>(cfg.timeOfDayHour);
		renderSettings.clock = cfg.advanceClock;
		renderSettings.weather = cfg.weather;
		renderSettings.nextWeather = cfg.weather;
		renderSettings.weatherBlend = 0.0;
		envSyncDirty = true;
		return true;
	}

	GameModeId SelectedMode() const { return kAllModes[std::clamp(modeIdx, 0, int(sizeof(kAllModes) / sizeof(kAllModes[0])) - 1)]; }
	ArenaMapId SelectedArena() const { return kAllArenas[std::clamp(arenaIdx, 0, int(sizeof(kAllArenas) / sizeof(kAllArenas[0])) - 1)]; }
	TrafficDensityMode SelectedTraffic() const { return static_cast<TrafficDensityMode>(std::clamp(trafficIdx, 0, 2)); }
	WantedPolicy SelectedWanted() const { return static_cast<WantedPolicy>(std::clamp(wantedIdx, 0, 2)); }
	VoiceChannelMode SelectedVoice() const { return static_cast<VoiceChannelMode>(std::clamp(voiceIdx, 0, 2)); }

	void JumpFlycamToArena(ArenaMapId arena, bool loadStreaming = true)
	{
		const auto seeds = GetArenaStreetSeeds(arena);
		const Vec3 s = seeds[0];
		flycam.position = { s.x - 16.0, s.y - 24.0, s.z + 18.0 };
		flyYaw = -0.55;
		flyPitch = -0.45;
		const Quat q = sim_math::YawPitchQuat(float(flyYaw), float(flyPitch));
		flycam.rotation = { q.x, q.y, q.z, q.w };
		flycam.fov = 90.0;

		if(!loadStreaming)
			return;

		// Ensure target island collision & streaming are loaded.
		const CVector cpos(s.x, s.y, s.z);
		const eLevelName lvl = CTheZones::GetLevelFromPosition(&cpos);
		if(lvl != CGame::currLevel){
			CGame::currLevel = lvl;
			CCollision::SortOutCollisionAfterLoad();
		}
		FrontEndMenuManager.m_PrefsIslandLoading = CMenuManager::ISLAND_LOADING_HIGH;
		CStreaming::RequestBigBuildings(LEVEL_GENERIC);
		CStreaming::RequestBigBuildings(LEVEL_INDUSTRIAL);
		CStreaming::RequestBigBuildings(LEVEL_COMMERCIAL);
		CStreaming::RequestBigBuildings(LEVEL_SUBURBAN);
		CStreaming::LoadScene(cpos);
		CStreaming::LoadAllRequestedModels(false);
	}

	void DestroyWorldProxies()
	{
		for(auto &kv : avatarProxies){
			ClearProxyLeftWeapon(kv.second.ped, kv.second.leftWeaponAtomic, kv.second.equippedLeftWeaponType);
			if(kv.second.ped != nil){
				if(kv.second.ped->IsPlayer())
					WorldSession::DetachPlayerPedWanted(static_cast<CPlayerPed *>(kv.second.ped));
				VrBodyIK::UnregisterRemoteRig(kv.second.ped);
				CWorld::Remove(kv.second.ped);
				delete kv.second.ped;
				kv.second.ped = nil;
			}
		}
		avatarProxies.clear();

		CVehiclePool *vPool = CPools::GetVehiclePool();
		CPedPool *pPool = CPools::GetPedPool();
		for(auto &kv : entityProxies){
			if(kv.second.driverPoolRef >= 0 && pPool != nil){
				if(CPed *dp = pPool->GetAt(kv.second.driverPoolRef)){
					CWorld::Remove(dp);
					delete dp;
				}
			}
			if(kv.second.poolRef < 0) continue;
			if(kv.second.kind == NetEntityKind::Vehicle && vPool != nil){
				if(CVehicle *v = vPool->GetAt(kv.second.poolRef)){
					CWorld::Remove(v);
					delete v;
				}
			}else if(kv.second.kind == NetEntityKind::AmbientPed && pPool != nil){
				if(CPed *p = pPool->GetAt(kv.second.poolRef)){
					CWorld::Remove(p);
					delete p;
				}
			}
		}
		entityProxies.clear();
		bridgedNetToVehRef.clear();
		bridgedVehRefToNet.clear();
		bridgedNetToPedRef.clear();
		bridgedPedRefToNet.clear();
		bridgedPedHitUntilMs.clear();
		bridgedPedLastSoundStart.clear();
		bridgedCarDriverLastSoundStart.clear();
		retaliatingDrivers.clear();
		for(int i = 0; i < NUM_HELIS; ++i){
			if(CHeli::pHelis[i] != nil){
				CWorld::Remove(CHeli::pHelis[i]);
				delete CHeli::pHelis[i];
				CHeli::pHelis[i] = nil;
			}
		}
		CHeli::NumRandomHelis = 0;
		lastHeliPtrs.fill(nil);
		activeHeliNetIds.fill(0u);
		lastHeliPhase.fill(HELI_PHASE_INACTIVE);
		lastHeliBroadcastMs = 0;
		lastPoliceModelReqMs = 0;
		lastArrestPushMs = 0;
		WorldSession::ResetServerWantedPools();
		WorldSession::ClearServerFocusTargets();
		activeStudioFires.clear();
		for(auto &kv : activeStudioProjectiles){
			if(kv.second.meshObj != nil){
				CWorld::Remove(kv.second.meshObj);
				delete kv.second.meshObj;
				kv.second.meshObj = nil;
			}
		}
		activeStudioProjectiles.clear();
		lastStudioFireDamageMs = 0;
		lastBridgeMs = 0;
		lastPromotedBridgeMs = 0;
		lastEnvSyncMs = 0;
		envSyncDirty = true;
		multiAnchor.Reset();
		activeStreamingClusters.clear();
		activeStreamingClusterIdx = -1;
		lastZoneStreamMs = 0;
		VrBodyIK::ClearRemoteRigs();
	}

	void RefreshStreamingClusters()
	{
		std::vector<Vec3> playerAnchors;
		if(serverRunning && server){
			for(const auto &row : server->GetScoreboard()){
				NetVrRigSnapshot rig{};
				if(server->GetLatestPlayerRig(row.playerId, rig))
					playerAnchors.push_back(rig.rootPos);
			}
		}
		// Observer camera NEVER spawns or anchors world entities: pass nullptr so 0 connected players
		// produces 0 clusters and keeps the dedicated server cleanly dormant until Player 1 joins.
		activeStreamingClusters = BuildStreamingClusters(playerAnchors, nullptr, 180.0f);

		const TrafficDensityMode traffic = (serverRunning && server) ? server->Manifest().traffic : SelectedTraffic();
		AllocateServerFullDensityClusterBudgets(activeStreamingClusters, traffic);

		if(serverRunning && server && traffic != TrafficDensityMode::Off && !activeStreamingClusters.empty()){
			uint16_t sumVeh = 0u;
			uint16_t sumPed = 0u;
			for(const auto &c : activeStreamingClusters){
				sumVeh = static_cast<uint16_t>(sumVeh + c.vehicleBudget);
				sumPed = static_cast<uint16_t>(sumPed + c.pedBudget);
			}
			QuestTrafficVisibility::SetMultiplayerClusterCaps(
				true,
				std::clamp<int>(int(sumVeh) + 12, 16, 256),
				std::clamp<int>(int(sumPed) + 8, 12, 384));
		}

		CVehiclePool *vPool = CPools::GetVehiclePool();
		CPedPool *pPool = CPools::GetPedPool();
		if(vPool != nil){
			for(const auto &kv : bridgedNetToVehRef){
				if(CVehicle *v = vPool->GetAt(kv.second)){
					const CVector p = v->GetPosition();
					const int ci = FindOwningClusterIndex({ p.x, p.y, p.z }, activeStreamingClusters, 205.0f);
					if(ci >= 0)
						++activeStreamingClusters[static_cast<size_t>(ci)].currentVehicles;
				}
			}
		}
		if(pPool != nil){
			for(const auto &kv : bridgedNetToPedRef){
				if(CPed *p = pPool->GetAt(kv.second)){
					const CVector pp = p->GetPosition();
					const int ci = FindOwningClusterIndex({ pp.x, pp.y, pp.z }, activeStreamingClusters, 185.0f);
					if(ci >= 0)
						++activeStreamingClusters[static_cast<size_t>(ci)].currentPeds;
				}
			}
		}
	}

	void ScrubOutOfBoundsEntities()
	{
		std::unordered_set<const CVehicle *> keepVehs;
		std::unordered_set<const CPed *> keepPeds;
		CVehiclePool *vehPool = CPools::GetVehiclePool();
		CPedPool *pedPool = CPools::GetPedPool();
		for(const auto &kv : avatarProxies){
			if(kv.second.ped != nil) keepPeds.insert(kv.second.ped);
		}
		if(vehPool != nil){
			for(const auto &kv : entityProxies){
				if(kv.second.kind == NetEntityKind::Vehicle && kv.second.poolRef >= 0){
					if(CVehicle *v = vehPool->GetAt(kv.second.poolRef))
						keepVehs.insert(v);
				}
			}
			for(int32 i = 0; i < vehPool->GetSize(); ++i){
				CVehicle *v = vehPool->GetSlot(i);
				if(v == nil || v->IsHeli() || v->IsPlane() || v->IsTrain() || keepVehs.count(v))
					continue;
				if(IsInsideSafeWorldSectorBounds(v->GetPosition()))
					continue;
				if(v->pDriver != nil){
					CPed *d = v->pDriver;
					v->pDriver = nil;
					d->bInVehicle = false;
					d->m_pMyVehicle = nil;
					CPopulation::RemovePed(d);
				}
				for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
					if(v->pPassengers[j] != nil){
						CPed *pg = v->pPassengers[j];
						v->pPassengers[j] = nil;
						if(v->m_nNumPassengers > 0)
							--v->m_nNumPassengers;
						pg->bInVehicle = false;
						pg->m_pMyVehicle = nil;
						CPopulation::RemovePed(pg);
					}
				}
				CCarCtrl::RemoveFromInterestingVehicleList(v);
				CWorld::Remove(v);
				delete v;
			}
		}
		if(pedPool != nil){
			for(const auto &kv : entityProxies){
				if(kv.second.kind == NetEntityKind::AmbientPed && kv.second.poolRef >= 0){
					if(CPed *p = pedPool->GetAt(kv.second.poolRef))
						keepPeds.insert(p);
				}
				if(kv.second.driverPoolRef >= 0){
					if(CPed *dp = pedPool->GetAt(kv.second.driverPoolRef))
						keepPeds.insert(dp);
				}
			}
			for(int32 i = 0; i < pedPool->GetSize(); ++i){
				CPed *p = pedPool->GetSlot(i);
				if(p == nil || p->IsPlayer() || keepPeds.count(p))
					continue;
				if(IsInsideSafeWorldSectorBounds(p->GetPosition()))
					continue;
				if(p->EnteringCar())
					p->QuitEnteringCar();
				p->bInVehicle = false;
				p->m_pMyVehicle = nil;
				CPopulation::RemovePed(p);
			}
		}
	}

	void PruneStudioAmbientWorld(const SessionManifest &m)
	{
		CPedPool *pedPool = CPools::GetPedPool();
		CVehiclePool *vehPool = CPools::GetVehiclePool();
		if(pedPool == nil && vehPool == nil)
			return;

		std::unordered_set<const CPed *> keepPeds;
		std::unordered_set<const CVehicle *> keepVehs;
		for(const auto &kv : avatarProxies){
			if(kv.second.ped != nil) keepPeds.insert(kv.second.ped);
		}
		for(const auto &kv : entityProxies){
			if(kv.second.driverPoolRef >= 0 && pedPool){
				if(CPed *dp = pedPool->GetAt(kv.second.driverPoolRef)) keepPeds.insert(dp);
			}
			if(kv.second.poolRef < 0) continue;
			if(kv.second.kind == NetEntityKind::Vehicle && vehPool){
				if(CVehicle *v = vehPool->GetAt(kv.second.poolRef)) keepVehs.insert(v);
			}else if(kv.second.kind == NetEntityKind::AmbientPed && pedPool){
				if(CPed *p = pedPool->GetAt(kv.second.poolRef)) keepPeds.insert(p);
			}
		}

		const auto seeds = GetArenaStreetSeeds(m.arena);
		const Vec3 anchor = seeds[0];
		std::vector<AmbientEntityCandidate> cands;
		if(pedPool != nil){
			for(int32 i = 0; i < pedPool->GetSize(); ++i){
				CPed *p = pedPool->GetSlot(i);
				if(p == nil || p->bInVehicle || keepPeds.count(p) || !p->CanBeDeleted())
					continue;
				const CVector pos = p->GetPosition();
				cands.push_back({ i, false, p->m_nPedType == PEDTYPE_COP, { pos.x, pos.y, pos.z } });
			}
		}
		if(vehPool != nil){
			for(int32 i = 0; i < vehPool->GetSize(); ++i){
				CVehicle *v = vehPool->GetSlot(i);
				if(v == nil || v->IsTrain() || v->bIsLocked || keepVehs.count(v) || !v->CanBeDeleted())
					continue;
				const CVector pos = v->GetPosition();
				const bool isLaw = IsLawVehicleModel(v->GetModelIndex()) ||
					(v->pDriver != nil && v->pDriver->m_nPedType == PEDTYPE_COP);
				cands.push_back({ i, true, isLaw, { pos.x, pos.y, pos.z } });
			}
		}

		const uint8_t activePlayers = serverRunning && server
			? static_cast<uint8_t>(std::max<size_t>(1, server->ConnectedPlayerCount()))
			: 1u;
		const HostTier tier = serverRunning && server ? server->LowestConnectedTier() : HostTier::DedicatedServer;
		const AmbientCullPlan plan = SelectAmbientEntitiesToCull(
			m.traffic, m.wanted, m.arena, anchor, tier, activePlayers, false, cands);

		if(pedPool != nil){
			for(int32_t slot : plan.pedHandlesToCull){
				CPed *p = pedPool->GetSlot(slot);
				if(p && !p->bInVehicle && p->CanBeDeleted())
					CPopulation::RemovePed(p);
			}
		}
		if(vehPool != nil){
			for(int32_t slot : plan.vehicleHandlesToCull){
				CVehicle *v = vehPool->GetSlot(slot);
				if(!v || v->IsHeli() || v->IsPlane() || v->IsTrain() || v->bIsLocked || !v->CanBeDeleted()) continue;
				if(v->pDriver){ CPopulation::RemovePed(v->pDriver); v->pDriver = nil; }
				for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
					if(v->pPassengers[j]){
						CPopulation::RemovePed(v->pPassengers[j]);
						v->pPassengers[j] = nil;
						--v->m_nNumPassengers;
					}
				}
				CCarCtrl::RemoveFromInterestingVehicleList(v);
				CWorld::Remove(v);
				delete v;
			}
		}
	}

	SessionManifest BuildServerManifest() const
	{
		SessionManifest m{};
		m.protocolVersion = kProtocolVersion;
		m.engine = QuestUpstate::Active() ? EngineVariant::Upstate : EngineVariant::Classic;
		m.weapons = WeaponTableVariant::StockGta3;
		m.assetPack = ModelSets::IsModernActive()
			? AssetPackVariant::OriginalXboxSkinned
			: AssetPackVariant::PcClassicRigid;
		m.handlingHash = 0x47544133u;
		m.allowedScriptManifestHash = 0;
		m.mode = SelectedMode();
		m.arena = SelectedArena();
		m.traffic = (m.mode == GameModeId::FreeRoamNoTraffic) ? TrafficDensityMode::Off : SelectedTraffic();
		m.wanted = SelectedWanted();
		m.maxWantedStars = static_cast<uint8_t>(std::clamp(maxWantedStars, 1, 6));
		m.allowCheats = allowCheats;
		m.locomotion = IsPvpCombatMode(m.mode) ? LocomotionPolicy::PvpCooldownDash : LocomotionPolicy::UnrestrictedDash;
		m.hostTier = HostTier::DedicatedServer;
		m.maxPlayers = static_cast<uint8_t>(std::clamp(maxPlayers, 2, 32));
		m.serverOwnsAmbientWorld = true;
		return m;
	}

	static void OnNativeNpcWeaponFire(CEntity *shooter, int32_t weaponType,
	                                  float srcX, float srcY, float srcZ,
	                                  float tgtX, float tgtY, float tgtZ,
	                                  CEntity *victim,
	                                  float impX, float impY, float impZ)
	{
		StudioState *st = sActiveInstance;
		if(st == nullptr || !st->serverRunning || !st->server || shooter == nil)
			return;
		uint16_t shooterEntityId = kInvalidEntityId;
		if(shooter->IsPed()){
			const int32 pref = CPools::GetPedRef(static_cast<CPed *>(shooter));
			auto it = st->bridgedPedRefToNet.find(pref);
			if(it != st->bridgedPedRefToNet.end())
				shooterEntityId = it->second;
		}
		uint8_t hitKind = WEAPON_HIT_WORLD;
		if(victim != nil){
			if(victim->IsPed())
				hitKind = static_cast<CPed *>(victim)->IsPlayer() ? WEAPON_HIT_PLAYER : WEAPON_HIT_PED;
			else if(victim->IsVehicle())
				hitKind = WEAPON_HIT_VEHICLE;
		}
		const Vec3 muzzle{ srcX, srcY, srcZ };
		const Vec3 aimDir{ tgtX - srcX, tgtY - srcY, tgtZ - srcZ };
		const Vec3 impact{ impX, impY, impZ };
		st->server->ServerBroadcastNpcWeaponFire(
			static_cast<uint8_t>(std::clamp<int32_t>(weaponType, 0, 255)),
			muzzle, aimDir, impact, victim != nil, st->ServerClockMs(), shooterEntityId, hitKind);
	}

	static void OnNativeHeliFireRound(float srcX, float srcY, float srcZ,
	                                  float tgtX, float tgtY, float tgtZ,
	                                  CEntity *victim,
	                                  float impX, float impY, float impZ,
	                                  int32_t /*damage*/)
	{
		StudioState *st = sActiveInstance;
		if(st == nullptr || !st->serverRunning || !st->server)
			return;
		const uint32_t nowMs = st->ServerClockMs();
		const Vec3 src{ srcX, srcY, srcZ };
		const Vec3 dir{ tgtX - srcX, tgtY - srcY, tgtZ - srcZ };
		const Vec3 imp{ impX, impY, impZ };
		uint8_t hitKind = WEAPON_HIT_WORLD;
		if(victim != nil){
			if(victim->IsPed())
				hitKind = static_cast<CPed *>(victim)->IsPlayer() ? WEAPON_HIT_PLAYER : WEAPON_HIT_PED;
			else if(victim->IsVehicle())
				hitKind = WEAPON_HIT_VEHICLE;
		}
		WorldEffectNotification tr{};
		tr.kind = WorldEffectKind::HeliTracer;
		tr.position = src;
		tr.direction = dir;
		tr.magnitude = std::max(8.0f, std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z));
		st->server->ServerBroadcastWorldEffect(tr);
		// GTA III CHeli::ProcessControl fires Uzi rounds every 200 ms with SOUND_WEAPON_SHOT_FIRED.
		st->server->ServerBroadcastNpcWeaponFire(
			static_cast<uint8_t>(WEAPONTYPE_UZI), src, dir, imp, victim != nil, nowMs, kInvalidEntityId, hitKind);
	}

	static void OnNativePlayerProxyDamaged(CPlayerPed *victimPlayer, CEntity *attacker,
	                                       int32_t /*weaponType*/, float damage)
	{
		StudioState *st = sActiveInstance;
		if(st == nullptr || !st->serverRunning || !st->server || victimPlayer == nil || damage <= 0.0f)
			return;
		(void)attacker;
		for(const auto &kv : st->avatarProxies){
			if(kv.second.ped == victimPlayer){
				const uint8_t clamped = static_cast<uint8_t>(std::clamp(std::lround(damage), 1l, 95l));
				st->server->ServerApplyNpcDamageToPlayer(kv.first, clamped, st->ServerClockMs());
				return;
			}
		}
	}

	static bool OnNativePlayerArrestAttempt(CPlayerPed *victimPlayer, CCopPed *cop)
	{
		StudioState *st = sActiveInstance;
		if(st == nullptr || !st->serverRunning || !st->server || victimPlayer == nil)
			return true;
		// VR-safe arrest handling: never freeze camera or lock STATUS_PLAYER_DISABLED on VR clients.
		// Instead emit authentic arrest callout and apply a timed baton/tackle hit while keeping VR comfort intact.
		const uint32_t nowMs = st->ServerClockMs();
		if((nowMs - st->lastArrestPushMs) >= 1200u){
			st->lastArrestPushMs = nowMs;
			if(cop != nil){
				cop->Say(cop->m_nCopType == COP_FBI ? SOUND_PED_ARREST_FBI
					: (cop->m_nCopType == COP_SWAT ? SOUND_PED_ARREST_SWAT : SOUND_PED_ARREST_COP));
			}
			for(const auto &kv : st->avatarProxies){
				if(kv.second.ped == victimPlayer){
					st->server->ServerApplyNpcDamageToPlayer(kv.first, 14u, nowMs);
					break;
				}
			}
		}
		return true;
	}

	void StopServer()
	{
		for(auto &vp : virtualPeers){
			if(vp) vp->Disconnect();
		}
		virtualPeers.clear();
		puppetCaptured = false;
		WorldSession::onNpcWeaponFire = nullptr;
		WorldSession::onHeliFireRound = nullptr;
		WorldSession::onPlayerProxyDamaged = nullptr;
		WorldSession::onPlayerArrestAttempt = nullptr;
		sActiveInstance = nullptr;
		DestroyWorldProxies();
		ServerWorldRuntime::FlushDynamicWorldToDormant();
		hadConnectedPlayers = false;
		WorldSession::SetPerPlayerWanted(false);
		lanResponder.Stop();
		brokerClient.Stop();
		if(server){
			server->Stop();
			server.reset();
		}
		serverRunning = false;
		QuestSetMultiplayerMissionless(false);
		QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
		QuestTrafficVisibility::ClearMultiplayerClusterCaps();
		statusBanner = "Dedicated server stopped";
	}

	bool StartServer()
	{
		StopServer();
		CoordinatorConfig cfg{};
		cfg.manifest = BuildServerManifest();
		cfg.port = static_cast<uint16_t>(std::clamp(listenPort, 0, 65535));
		cfg.serverName = serverNameBuf[0] ? std::string(serverNameBuf) : (std::string("LCVR ") + ArenaDisplayName(cfg.manifest.arena));

		auto srv = std::make_unique<NetCoordinator>(cfg, CreateEnetUdpTransport());
		if(!srv->Start()){
			statusBanner = "FAILED to bind UDP port " + std::to_string(cfg.port);
			return false;
		}
		server = std::move(srv);
		serverStartClock = Clock::now();
		serverRunning = true;
		WorldSession::SetMode(WorldSession::EngineMode::MultiplayerServer);
		WorldSession::SetPerPlayerWanted(cfg.manifest.wanted == WantedPolicy::PerPlayer);
		sActiveInstance = this;
		WorldSession::onNpcWeaponFire = &StudioState::OnNativeNpcWeaponFire;
		WorldSession::onHeliFireRound = &StudioState::OnNativeHeliFireRound;
		WorldSession::onPlayerProxyDamaged = &StudioState::OnNativePlayerProxyDamaged;
		WorldSession::onPlayerArrestAttempt = &StudioState::OnNativePlayerArrestAttempt;
		lanResponder.Start(kDefaultDiscoveryPort);
		FillSecureRandom(brokerToken.data(), brokerToken.size(), 0);
		lastBrokerRegMs = 0;
		if(brokerIpBuf[0] != '\0'){
			brokerClient.Start(0);
			brokerClient.SendRegister(
				brokerIpBuf, static_cast<uint16_t>(std::clamp(brokerPort, 1, 65535)),
				server->BuildDiscoveryBeacon(), brokerToken);
		}

		QuestSetMultiplayerMissionless(true);
		if(cfg.manifest.traffic == TrafficDensityMode::Off){
			QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
			QuestTrafficVisibility::ClearMultiplayerClusterCaps();
		}else{
			QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
			const auto q = ComputeClusterSpawnQuota(HostTier::DedicatedServer, cfg.manifest.traffic, 1);
			QuestTrafficVisibility::SetMultiplayerClusterCaps(true, q.perClientVehicles, q.perClientPeds);
		}
		// Enable native re3 CWanted up to the session's configured maxWantedStars.
		const int32 maxCap = (cfg.manifest.wanted == WantedPolicy::Disabled)
			? 0
			: static_cast<int32>(std::clamp<uint8_t>(cfg.manifest.maxWantedStars, 1u, 6u));
		CWanted::SetMaximumWantedLevel(maxCap);
		WorldSession::ResetServerWantedPools();

		JumpFlycamToArena(cfg.manifest.arena);
		PruneStudioAmbientWorld(cfg.manifest);

		statusBanner = "HOSTING ROOM " + server->RoomCode() + " ON UDP " + std::to_string(server->BoundPort());
		return true;
	}

	VirtualVrPeerInstance *FindPuppet()
	{
		for(auto &vp : virtualPeers){
			if(vp && vp->IsPuppet()) return vp.get();
		}
		return nullptr;
	}

	void SpawnOrRemovePuppet()
	{
		if(!serverRunning || !server) return;
		for(auto it = virtualPeers.begin(); it != virtualPeers.end(); ++it){
			if(*it && (*it)->IsPuppet()){
				(*it)->Disconnect();
				virtualPeers.erase(it);
				puppetCaptured = false;
				return;
			}
		}
		SessionManifest cm = server->Manifest();
		cm.hostTier = HostTier::DesktopPcvr;
		auto p = std::make_unique<VirtualVrPeerInstance>(
			"DesktopPuppetVR", true, SimVrBotBehavior::PatrolAndCombat, 0, cm, CreateEnetUdpTransport(), 0);
		if(p->Connect("127.0.0.1", server->BoundPort())){
			virtualPeers.push_back(std::move(p));
		}
	}

	void SpawnSimBot(SimVrBotBehavior behavior)
	{
		if(!serverRunning || !server) return;
		int botCount = 0;
		for(const auto &vp : virtualPeers){
			if(vp && !vp->IsPuppet()) ++botCount;
		}
		if(botCount >= 8) return;

		SessionManifest cm = server->Manifest();
		cm.hostTier = (botSerial % 2 == 0) ? HostTier::StandaloneHeadset : HostTier::DesktopPcvr;
		const std::string name = "SimBot_" + std::to_string(botSerial);
		auto b = std::make_unique<VirtualVrPeerInstance>(
			name, false, behavior, static_cast<uint8_t>(botSerial & 7), cm, CreateEnetUdpTransport(), 0);
		if(b->Connect("127.0.0.1", server->BoundPort())){
			virtualPeers.push_back(std::move(b));
			++botSerial;
		}
	}

	void ManageNativePoliceAndHelis(uint32_t nowMs)
	{
		if(!serverRunning || !server)
			return;
		const SessionManifest &m = server->Manifest();
		CWanted *sw = WorldSession::Wanted();

		// 1. Sync native CWanted state (either true per-player CWanted instances or shared server CWanted).
		const int32 wantedCap = (m.wanted == WantedPolicy::Disabled)
			? 0
			: static_cast<int32>(std::clamp<uint8_t>(m.maxWantedStars, 1u, 6u));
		if(CWanted::MaximumWantedLevel != wantedCap)
			CWanted::SetMaximumWantedLevel(wantedCap);
		uint8_t maxStars = 0u;
		if(m.wanted != WantedPolicy::Disabled){
			const uint8_t capStars = std::clamp<uint8_t>(m.maxWantedStars, 1u, 6u);
			for(const auto &row : server->GetScoreboard()){
				const uint8_t s = std::min<uint8_t>(capStars, server->GetPlayerWantedStars(row.playerId));
				if(s > maxStars)
					maxStars = s;
			}
		}
		if(WorldSession::IsPerPlayerWanted()){
			for(const auto &kv : avatarProxies){
				if(kv.second.ped == nil || !kv.second.ped->IsPlayer()) continue;
				CPlayerPed *pp = static_cast<CPlayerPed *>(kv.second.ped);
				if(pp->m_pWanted == nil) continue;
				const uint8_t pStars = (m.wanted == WantedPolicy::Disabled)
					? 0u
					: std::min<uint8_t>(static_cast<uint8_t>(wantedCap), server->GetPlayerWantedStars(kv.first));
				if(pp->m_pWanted->GetWantedLevel() != static_cast<int32>(pStars)){
					pp->m_pWanted->SetWantedLevel(static_cast<int32>(pStars));
					if(pStars == 0u)
						pp->m_pWanted->ResetPolicePursuit();
				}
			}
		}else if(sw != nil){
			if(sw->GetWantedLevel() != static_cast<int32>(maxStars)){
				sw->SetWantedLevel(static_cast<int32>(maxStars));
				if(maxStars == 0u)
					sw->ResetPolicePursuit();
			}
		}

		// 2. Proactively stream authentic GTA III wanted/emergency models asynchronously via CStreaming::Update()
		// so TXDs always finish before DFFs with zero frame hitch when native CCarCtrl/CRoadBlocks/CHeli escalate.
		if(maxStars > 0u && (nowMs - lastPoliceModelReqMs) >= 750u){
			lastPoliceModelReqMs = nowMs;
			auto reqModel = [&](int32 mid) {
				if(!CStreaming::HasModelLoaded(mid)){
					CStreaming::RequestModel(mid, STREAMFLAGS_DONT_REMOVE);
				}
			};
			reqModel(MI_COP);
			reqModel(MI_POLICE);
			if(maxStars >= 3u) reqModel(MI_CHOPPER);
			if(maxStars >= 4u){ reqModel(MI_ENFORCER); reqModel(MI_SWAT); }
			if(maxStars >= 5u){ reqModel(MI_FBICAR); reqModel(MI_FBI); }
			if(maxStars >= 6u){ reqModel(MI_RHINO); reqModel(MI_BARRACKS); reqModel(MI_ARMY); }
		}

		// 3. Refresh police sight timer on NetCoordinator when real cops/law cars/helis spot a wanted player.
		if(maxStars > 0u){
			for(const auto &kv : avatarProxies){
				if(kv.second.ped == nil) continue;
				if(server->GetPlayerWantedStars(kv.first) == 0u) continue;
				const CVector pPos = kv.second.ped->bInVehicle && kv.second.ped->m_pMyVehicle != nil
					? kv.second.ped->m_pMyVehicle->GetPosition()
					: kv.second.ped->GetPosition();
				bool spotted = (CWanted::WorkOutPolicePresence(pPos, 52.0f) > 0);
				for(int slot = 0; !spotted && slot < 2; ++slot){
					if(CHeli *h = CHeli::pHelis[slot]){
						if((h->GetPosition() - pPos).Magnitude2D() <= 68.0f)
							spotted = true;
					}
				}
				if(spotted)
					server->ServerMarkPoliceSight(kv.first, nowMs);
			}
		}

		// 4. Forward incoming VR player gunfire/RPG hits directly onto native CHeli::pHelis[0..1].
		PoliceHeliDamageEvent heliDmg{};
		while(server->PopServerPoliceHeliDamageEvent(heliDmg)){
			for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
				CHeli *h = CHeli::pHelis[slot];
				if(h == nil || activeHeliNetIds[slot] != heliDmg.heliId)
					continue;
				if(heliDmg.weaponType == WEAPONTYPE_ROCKETLAUNCHER){
					CVector hp = h->GetPosition();
					CHeli::TestRocketCollision(&hp);
				}else{
					h->m_nBulletDamage += heliDmg.damageAmount;
					if(h->m_nBulletDamage > 700u && h->m_heliStatus != 3 /*HELI_STATUS_SHOT_DOWN*/){
						h->m_fAngularSpeed = (CGeneral::GetRandomNumber() & 1) ? 0.05f : -0.05f;
						h->m_heliStatus = 3; // HELI_STATUS_SHOT_DOWN
						h->m_nExplosionTimer = CTimer::GetTimeInMilliseconds() + 10000u;
					}
				}
				break;
			}
		}

		// 5. Replicate native CHeli::pHelis[HELI_RANDOM0..1] (20 Hz snapshots + reliable spawn/phase/explosion).
		const bool sendHeliTick = (nowMs - lastHeliBroadcastMs >= 50u);
		bool broadcastAny = false;
		for(uint8_t slot = 0u; slot < kMaxPoliceHeliSlots; ++slot){
			CHeli *h = CHeli::pHelis[slot];
			if(h != nil){
				const bool newlySpawned = (h != lastHeliPtrs[slot]);
				if(newlySpawned){
					lastHeliPtrs[slot] = h;
					activeHeliNetIds[slot] = nextHeliNetId++;
					if(nextHeliNetId == 0u) nextHeliNetId = 1u;
				}
				uint8_t phase = HELI_PHASE_ACTIVE;
				if(h->m_heliStatus == 2 /*HELI_STATUS_FLY_AWAY*/)
					phase = HELI_PHASE_FLY_AWAY;
				else if(h->m_heliStatus == 3 /*HELI_STATUS_SHOT_DOWN*/)
					phase = h->bRenderScorched ? HELI_PHASE_TAIL_OFF : HELI_PHASE_CRASHING;
				else if(h->m_nBulletDamage >= 350u)
					phase = HELI_PHASE_SMOKING;

				const bool phaseChanged = (phase != lastHeliPhase[slot]);
				if(newlySpawned || phaseChanged || sendHeliTick){
					lastHeliPhase[slot] = phase;
					const CVector hp = h->GetPosition();
					const CVector hv = h->GetMoveSpeed();
					const CVector hf = h->GetForward();
					const CVector hr = h->GetRight();
					const CVector hu = h->GetUp();
					NetPoliceHeliState hs{};
					hs.heliSlot = slot;
					hs.phase = phase;
					hs.heliId = activeHeliNetIds[slot];
					hs.maxHealth = 700u;
					hs.health = (h->m_nBulletDamage >= 700u) ? 0u : static_cast<uint16_t>(700u - h->m_nBulletDamage);
					hs.position = { hp.x, hp.y, hp.z };
					hs.velocity = { hv.x * 50.0f, hv.y * 50.0f, hv.z * 50.0f };
					hs.yawRad = std::atan2(-hf.x, hf.y);
					hs.pitchRad = std::asin(std::clamp(hf.z, -0.99f, 0.99f));
					hs.rollRad = std::atan2(hr.z, std::max(0.01f, hu.z));
					float spotZ = hp.z - 25.0f;
					StudioProbeGround(h->m_fSearchLightX, h->m_fSearchLightY, hp.z, spotZ, nullptr);
					hs.spotlightTarget = { h->m_fSearchLightX, h->m_fSearchLightY, spotZ };
					hs.searchLightIntensity = std::clamp(h->m_fSearchLightIntensity, 0.0f, 1.0f);
					hs.rotorAngle = h->m_fRotorRotation;
					const uint32_t gameNow = CTimer::GetTimeInMilliseconds();
					hs.flags = (hs.searchLightIntensity > 0.02f ? HELI_FLAG_SPOTLIGHT : 0u) |
					           ((gameNow >= h->m_nLastShotTime && (gameNow - h->m_nLastShotTime) < 320u) ? HELI_FLAG_FIRING : 0u) |
					           (h->bRenderScorched ? HELI_FLAG_SCORCHED : 0u);
					server->ServerBroadcastPoliceHeli(hs, newlySpawned || phaseChanged);
					broadcastAny = true;
				}
			}else if(lastHeliPtrs[slot] != nil){
				const bool wasShotDown = (lastHeliPhase[slot] == HELI_PHASE_CRASHING || lastHeliPhase[slot] == HELI_PHASE_TAIL_OFF);
				const Vec3 lastPos = server->CurrentPoliceHeliState(slot).position;
				lastHeliPtrs[slot] = nil;
				activeHeliNetIds[slot] = 0u;
				lastHeliPhase[slot] = HELI_PHASE_INACTIVE;
				NetPoliceHeliState off{};
				off.heliSlot = slot;
				off.phase = HELI_PHASE_INACTIVE;
				server->ServerBroadcastPoliceHeli(off, true);
				if(wasShotDown){
					WorldEffectNotification blast{};
					blast.kind = WorldEffectKind::Explosion;
					blast.subType = static_cast<uint8_t>(EXPLOSION_HELI);
					blast.position = lastPos;
					blast.direction = { 0.0f, 0.0f, 1.0f };
					blast.magnitude = 1.4f;
					server->ServerBroadcastWorldEffect(blast);
				}
				broadcastAny = true;
			}
		}
		if(broadcastAny && sendHeliTick)
			lastHeliBroadcastMs = nowMs;
	}

	void BridgeStudioAmbientWorldToNetwork(uint32_t nowMs)
	{
		if(!serverRunning || !server)
			return;
		const SessionManifest &m = server->Manifest();
		CVehiclePool *vPool = CPools::GetVehiclePool();
		CPedPool *pPool = CPools::GetPedPool();

		auto broadcastPedSpeech = [&](uint16_t entityId, CPed *p, uint16_t soundId) {
			if(p == nil || soundId < SOUND_PED_DEATH || soundId > SOUND_INJURED_PED_MALE_PRISON)
				return;
			const CVector pos = p->GetPosition();
			WorldEffectNotification sp{};
			sp.kind = WorldEffectKind::PedSpeech;
			sp.subType = static_cast<uint8_t>(soundId);
			sp.modelId = entityId;
			sp.position = { pos.x, pos.y, pos.z };
			sp.direction = { 0.0f, 1.0f, 0.0f };
			sp.magnitude = 1.0f;
			server->ServerBroadcastWorldEffect(sp);
		};

		// 1. Apply incoming damage/kill & interaction events from clients onto the Studio's live entities.
		WorldEntityDamageEvent dmgEv{};
		while(server->PopServerEntityDamageEvent(dmgEv)){
			auto pIt = bridgedNetToPedRef.find(dmgEv.entityId);
			if(pIt != bridgedNetToPedRef.end() && pPool != nil){
				if(CPed *p = pPool->GetAt(pIt->second)){
					p->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
					if(dmgEv.destroyed && !p->DyingOrDead()){
						broadcastPedSpeech(dmgEv.entityId, p, SOUND_PED_DEATH);
						const AnimationId dieAnim = (dmgEv.weaponType <= WEAPONTYPE_BASEBALLBAT)
							? ANIM_STD_KO_FRONT
							: ANIM_STD_KO_SHOT_FACE;
						p->SetDie(dieAnim, 4.0f, 1.0f);
						server->Ownership().PromoteEntity(dmgEv.entityId);
						// Register a real GTA III accident so native CCarCtrl::GenerateEmergencyServicesCar()
						// + real CEmergencyPed paramedics respond, step out, perform ANIM_MEDIC_CPR, and revive!
						if(m.traffic != TrafficDensityMode::Off &&
						   !IsPolicePedModelId(static_cast<uint16_t>(p->GetModelIndex())) &&
						   !IsEmergencyServicePedModelId(static_cast<uint16_t>(p->GetModelIndex()))){
							gAccidentManager.ReportAccident(p);
							server->ServerExtendEntityDespawn(dmgEv.entityId, nowMs + 24000u);
						}
					}else if(!dmgEv.destroyed && !p->DyingOrDead()){
						if(dmgEv.weaponType == kWeaponTypeFlamethrower){
							CParticle::AddParticle(PARTICLE_CARFLAME, p->GetPosition(), CVector(0.0f, 0.0f, 0.06f), nil, 0.9f);
						}
						// Trigger immediate hit flinch & flee/retaliate on non-lethal damage too.
						EntityInteractionNotification fallback{};
						fallback.entityId = dmgEv.entityId;
						fallback.instigatorPlayerId = dmgEv.attackerPlayerId;
						fallback.kind = (dmgEv.weaponType <= WEAPONTYPE_BASEBALLBAT)
							? EntityInteractionKind::MeleeHit
							: EntityInteractionKind::BulletHit;
						NetVrRigSnapshot atkRig{};
						if(server->GetLatestPlayerRig(dmgEv.attackerPlayerId, atkRig)){
							fallback.sourcePos = atkRig.rootPos;
							const CVector pp = p->GetPosition();
							const float dx = pp.x - atkRig.rootPos.x;
							const float dy = pp.y - atkRig.rootPos.y;
							const float len = std::max(0.01f, std::hypot(dx, dy));
							fallback.impulseDir = { dx / len, dy / len, 0.0f };
						}else{
							const CVector pp = p->GetPosition();
							fallback.sourcePos = { pp.x, pp.y, pp.z };
							fallback.impulseDir = { 0.0f, 1.0f, 0.0f };
						}
						ApplyAuthoritativePedInteraction(p, fallback);
						bridgedPedHitUntilMs[dmgEv.entityId] = nowMs + 420u;
						if(fallback.kind == EntityInteractionKind::MeleeHit &&
						   dmgEv.attackerPlayerId != kInvalidPlayerId &&
						   !retaliatingDrivers.count(dmgEv.entityId)){
							const bool isGang = (p->m_nPedType >= PEDTYPE_GANG1 && p->m_nPedType <= PEDTYPE_GANG9);
							const bool aggressive = isGang || (p->m_pedStats != nil && p->m_pedStats->m_temper > p->m_pedStats->m_fear);
							if(aggressive){
								RetaliatingDriver rd{};
								rd.pedNetId = dmgEv.entityId;
								rd.vehNetId = kInvalidEntityId;
								rd.targetPlayerId = dmgEv.attackerPlayerId;
								rd.aggressive = true;
								rd.wantsReclaimCar = false;
								rd.engaged = false;
								rd.spawnedMs = nowMs;
								retaliatingDrivers[dmgEv.entityId] = rd;
							}
						}
					}
				}
				continue;
			}
			auto vIt = bridgedNetToVehRef.find(dmgEv.entityId);
			if(vIt != bridgedNetToVehRef.end() && vPool != nil){
				if(CVehicle *v = vPool->GetAt(vIt->second)){
					const bool wasWrecked = (v->GetStatus() == STATUS_WRECKED || v->bRenderScorched);
					v->m_fHealth = static_cast<float>(dmgEv.remainingHealth);
					if(!dmgEv.destroyed && v->m_fHealth < 400.0f && v->GetStatus() == STATUS_SIMPLE){
						v->SetStatus(STATUS_PHYSICS);
						CCarCtrl::SwitchVehicleToRealPhysics(v);
					}
					if(dmgEv.destroyed){
						ApplyStudioVehicleWreckedVisuals(v, /*applyBlastJump=*/!wasWrecked);
						if(!wasWrecked){
							server->Ownership().PromoteEntity(dmgEv.entityId);
							const CVector vp = v->GetPosition();
							WorldEffectNotification blast{};
							blast.kind = WorldEffectKind::Explosion;
							blast.subType = static_cast<uint8_t>(EXPLOSION_CAR);
							blast.position = { vp.x, vp.y, vp.z };
							blast.direction = { 0.0f, 0.0f, 1.0f };
							blast.magnitude = 1.0f;
							server->ServerBroadcastWorldEffect(blast);
							ApplyStudioWorldEffect(blast, nowMs);
						}
					}
				}
				continue;
			}
		}

		EntityInteractionNotification interEv{};
		while(server->PopServerEntityInteractionEvent(interEv)){
			auto pIt = bridgedNetToPedRef.find(interEv.entityId);
			if(pIt != bridgedNetToPedRef.end() && pPool != nil){
				if(CPed *p = pPool->GetAt(pIt->second)){
					ApplyAuthoritativePedInteraction(p, interEv);
					if(interEv.kind == EntityInteractionKind::MeleeHit ||
					   interEv.kind == EntityInteractionKind::BulletHit ||
					   (interEv.kind == EntityInteractionKind::VehicleBump && interEv.intensity < 3.2f)){
						bridgedPedHitUntilMs[interEv.entityId] = nowMs + 420u;
					}
				}
			}
		}

		// 2. Reconcile existing bridged vehicles (despawns & seamless seat-claim handoff).
		for(auto it = bridgedNetToVehRef.begin(); it != bridgedNetToVehRef.end(); ){
			const uint16_t netId = it->first;
			const int32 ref = it->second;
			const ManagedNetEntity *me = server->Ownership().Find(netId);
			CVehicle *v = (vPool != nil && ref >= 0) ? vPool->GetAt(ref) : nil;

			if(me == nullptr){
				bridgedVehRefToNet.erase(ref);
				if(v != nil && !v->IsTrain()){
					if(v->pDriver != nil){ CPopulation::RemovePed(v->pDriver); v->pDriver = nil; }
					for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
						if(v->pPassengers[j] != nil){
							CPopulation::RemovePed(v->pPassengers[j]);
							v->pPassengers[j] = nil;
							if(v->m_nNumPassengers > 0) --v->m_nNumPassengers;
						}
					}
					CCarCtrl::RemoveFromInterestingVehicleList(v);
					CWorld::Remove(v);
					delete v;
				}
				it = bridgedNetToVehRef.erase(it);
				continue;
			}
			if(v == nil || !IsInsideSafeWorldSectorBounds(v->GetPosition())){
				bridgedVehRefToNet.erase(ref);
				server->ServerDespawnWorldEntity(netId);
				it = bridgedNetToVehRef.erase(it);
				continue;
			}
			{
				const CVector vp = v->GetPosition();
				const bool anyPlayerSeat =
					me->seatOccupants[0] != kInvalidPlayerId || me->seatOccupants[1] != kInvalidPlayerId ||
					me->seatOccupants[2] != kInvalidPlayerId || me->seatOccupants[3] != kInvalidPlayerId;
				if(me->ownerPlayerId == kServerWorldOwnerId && !anyPlayerSeat &&
				   ShouldPruneFromAllClusters({ vp.x, vp.y, vp.z }, activeStreamingClusters, 235.0f)){
					bridgedVehRefToNet.erase(ref);
					bridgedCarDriverLastSoundStart.erase(netId);
					server->ServerDespawnWorldEntity(netId);
					if(!v->IsTrain()){
						if(v->pDriver != nil){ CPopulation::RemovePed(v->pDriver); v->pDriver = nil; }
						for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
							if(v->pPassengers[j] != nil){
								CPopulation::RemovePed(v->pPassengers[j]);
								v->pPassengers[j] = nil;
								if(v->m_nNumPassengers > 0) --v->m_nNumPassengers;
							}
						}
						CCarCtrl::RemoveFromInterestingVehicleList(v);
						CWorld::Remove(v);
						delete v;
					}
					it = bridgedNetToVehRef.erase(it);
					continue;
				}
			}
			if(me->ownerPlayerId == kServerWorldOwnerId && me->seatOccupants[0] == kInvalidPlayerId &&
			   v->IsCar() && !v->IsTrain() && v->pDriver != nil){
				const bool hasHumanPassenger =
					me->seatOccupants[1] != kInvalidPlayerId ||
					me->seatOccupants[2] != kInvalidPlayerId ||
					me->seatOccupants[3] != kInvalidPlayerId;
				if(hasHumanPassenger){
					const ArenaBounds bounds = GetArenaBounds(server->Manifest().arena);
					if(!bounds.openWorld){
						const CVector vp = v->GetPosition();
						const float dx = vp.x - bounds.centerX;
						const float dy = vp.y - bounds.centerY;
						const float dist = std::hypot(dx, dy);
						if(dist >= bounds.radiusMeters * 0.84f){
							v->AutoPilot.m_vecDestinationCoors = CVector(bounds.centerX, bounds.centerY, bounds.streetZ);
							v->AutoPilot.m_nCarMission = MISSION_GOTOCOORDS;
							v->AutoPilot.m_nCruiseSpeed = std::max<uint8>(12, v->AutoPilot.m_nCruiseSpeed);
							const CVector fwd = v->GetForward();
							const float outwardDot = (dist > 1e-4f) ? ((dx * fwd.x + dy * fwd.y) / dist) : 0.0f;
							if(dist >= bounds.radiusMeters * 0.96f && outwardDot > 0.0f){
								v->m_vecMoveSpeed *= 0.78f;
								v->AutoPilot.m_nCruiseSpeed = 0;
							}
						}else if(dist <= bounds.radiusMeters * 0.62f &&
						         v->AutoPilot.m_nCarMission == MISSION_GOTOCOORDS){
							v->AutoPilot.m_nCarMission = MISSION_CRUISE;
							if(v->AutoPilot.m_nCruiseSpeed < 10)
								v->AutoPilot.m_nCruiseSpeed = 14;
						}
					}
				}
			}
			if(me->ownerPlayerId != kServerWorldOwnerId){
				// A client claimed the driver seat: bring the car to an instant stop, pull the AI driver
				// safely clear of the doorway and dump them onto the road just like singleplayer GTA III,
				// then let personality (m_temper > m_fear / gang) decide whether they retaliate or flee!
				const uint8_t hijackerPid = me->ownerPlayerId;
				v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
				v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
				if(v->pDriver != nil){
					CPed *ejected = v->pDriver;
					v->RemoveDriver();
					ejected->bInVehicle = false;
					ejected->m_pMyVehicle = nil;
					ejected->m_pCollidingEntity = nil;
					ejected->RemoveInCarAnims();
					if(ejected->m_pVehicleAnim != nil){
						ejected->m_pVehicleAnim->blendDelta = -1000.0f;
						ejected->m_pVehicleAnim = nil;
					}
					if(ejected->m_nPedType == PEDTYPE_COP){
						CPopulation::RemovePed(ejected);
					}else{
						// Place 2.35 m outside the driver's door so they are clear of the car box and
						// never block the player from entering or prevent CPed::SetGetUp from standing up.
						CVector exitPos = v->GetMatrix() * CVector(-2.35f, -0.35f, 0.25f);
						exitPos = ClampToSafeWorldSectorBounds({ exitPos.x, exitPos.y, exitPos.z });
						float gz = exitPos.z;
						if(StudioProbeGround(exitPos.x, exitPos.y, exitPos.z, gz, nullptr))
							exitPos.z = gz + 1.02f;
						ejected->SetPosition(exitPos);
						ejected->bUsesCollision = true;
						ejected->bIsVisible = true;
						ejected->SetIsStatic(false);
						CWorld::Remove(ejected);
						CWorld::Add(ejected);
						ejected->ClearObjective();
						ejected->SetIdle();
						ejected->Say(SOUND_PED_CAR_JACKED);
						const CVector outPush = -v->GetRight() * 0.055f;
						ejected->SetMoveSpeed(outPush.x, outPush.y, 0.03f);
						ejected->SetFall(1100, ANIM_STD_HIGHIMPACT_FRONT, 1);

						const int32 ejRef = CPools::GetPedRef(ejected);
						if(ejRef >= 0 && !bridgedPedRefToNet.count(ejRef)){
							const uint16_t ejNetId = server->ServerSpawnWorldEntity(
								NetEntityKind::AmbientPed,
								static_cast<uint16_t>(ejected->GetModelIndex()),
								{ exitPos.x, exitPos.y, exitPos.z },
								OwnershipTier::PromotedActive);
							if(ejNetId != kInvalidEntityId){
								bridgedNetToPedRef[ejNetId] = ejRef;
								bridgedPedRefToNet[ejRef] = ejNetId;
								bridgedPedLastSoundStart[ejNetId] = ejected->m_lastSoundStart;
								broadcastPedSpeech(ejNetId, ejected, SOUND_PED_CAR_JACKED);

								const bool isGang = (ejected->m_nPedType >= PEDTYPE_GANG1 && ejected->m_nPedType <= PEDTYPE_GANG9);
								const bool aggressive = isGang || (ejected->m_pedStats != nil && ejected->m_pedStats->m_temper > ejected->m_pedStats->m_fear);
								RetaliatingDriver rd{};
								rd.pedNetId = ejNetId;
								rd.vehNetId = netId;
								rd.targetPlayerId = hijackerPid;
								rd.aggressive = aggressive;
								rd.wantsReclaimCar = aggressive && ((ejNetId & 1u) != 0u);
								rd.engaged = false;
								rd.spawnedMs = nowMs;
								retaliatingDrivers[ejNetId] = rd;
							}
						}
					}
				}
				for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
					if(v->pPassengers[j] != nil){
						CPopulation::RemovePed(v->pPassengers[j]);
						v->pPassengers[j] = nil;
						if(v->m_nNumPassengers > 0) --v->m_nNumPassengers;
					}
				}
				v->SetStatus(STATUS_ABANDONED);
				v->m_nDoorLock = CARLOCK_UNLOCKED;
				v->bUsesCollision = true;
				v->SetMoveSpeed(0.0f, 0.0f, 0.0f);
				v->SetTurnSpeed(0.0f, 0.0f, 0.0f);
				v->RemoveFromMovingList();
				v->SetIsStatic(true);
				entityProxies[netId] = { NetEntityKind::Vehicle, ref, -1, -1, 0, -1, ExtractVehicleDamageMask(v) };
				bridgedCarDriverLastSoundStart.erase(netId);
				bridgedVehRefToNet.erase(ref);
				it = bridgedNetToVehRef.erase(it);
				continue;
			}
			++it;
		}

		// 3. Reconcile existing bridged ambient peds.
		for(auto it = bridgedNetToPedRef.begin(); it != bridgedNetToPedRef.end(); ){
			const uint16_t netId = it->first;
			const int32 ref = it->second;
			const ManagedNetEntity *me = server->Ownership().Find(netId);
			CPed *p = (pPool != nil && ref >= 0) ? pPool->GetAt(ref) : nil;

			if(me == nullptr){
				bridgedPedRefToNet.erase(ref);
				bridgedPedHitUntilMs.erase(netId);
				bridgedPedLastSoundStart.erase(netId);
				retaliatingDrivers.erase(netId);
				if(p != nil && !p->bInVehicle)
					CPopulation::RemovePed(p);
				it = bridgedNetToPedRef.erase(it);
				continue;
			}
			if(p == nil || p->bInVehicle || !IsInsideSafeWorldSectorBounds(p->GetPosition())){
				bridgedPedRefToNet.erase(ref);
				bridgedPedHitUntilMs.erase(netId);
				bridgedPedLastSoundStart.erase(netId);
				retaliatingDrivers.erase(netId);
				server->ServerDespawnWorldEntity(netId);
				it = bridgedNetToPedRef.erase(it);
				continue;
			}
			{
				const CVector pp = p->GetPosition();
				if(me->ownerPlayerId == kServerWorldOwnerId &&
				   ShouldPruneFromAllClusters({ pp.x, pp.y, pp.z }, activeStreamingClusters, 215.0f)){
					bridgedPedRefToNet.erase(ref);
					bridgedPedHitUntilMs.erase(netId);
					bridgedPedLastSoundStart.erase(netId);
					retaliatingDrivers.erase(netId);
					server->ServerDespawnWorldEntity(netId);
					CPopulation::RemovePed(p);
					it = bridgedNetToPedRef.erase(it);
					continue;
				}
			}
			++it;
		}

		// 3b. Step post-carjack / aggravated ped AI (flee vs retaliate / reclaim hijacked car).
		for(auto it = retaliatingDrivers.begin(); it != retaliatingDrivers.end(); ){
			RetaliatingDriver &rd = it->second;
			auto pIt = bridgedNetToPedRef.find(rd.pedNetId);
			CPed *p = (pIt != bridgedNetToPedRef.end() && pPool != nil) ? pPool->GetAt(pIt->second) : nil;
			if(p == nil || p->DyingOrDead() || p->bInVehicle || (nowMs - rd.spawnedMs) > 35000u){
				it = retaliatingDrivers.erase(it);
				continue;
			}
			// Wait until the dumped ped finishes falling and getting back up.
			if(p->m_nPedState == PED_FALL || p->m_nPedState == PED_GETUP){
				++it;
				continue;
			}
			NetVrRigSnapshot targetRig{};
			if(!server->GetLatestPlayerRig(rd.targetPlayerId, targetRig) ||
			   (targetRig.postureFlags & VR_POSTURE_ALIVE) == 0){
				it = retaliatingDrivers.erase(it);
				continue;
			}
			const CVector pp = p->GetPosition();
			const float distToTarget = std::hypot(targetRig.rootPos.x - pp.x, targetRig.rootPos.y - pp.y);
			if(distToTarget > 55.0f){
				it = retaliatingDrivers.erase(it);
				continue;
			}

			if(!rd.aggressive){
				// Peaceful civilian got back up -> yell and flee like singleplayer GTA III.
				p->Say(SOUND_PED_FLEE_RUN);
				p->SetFlee(CVector2D(targetRig.rootPos.x, targetRig.rootPos.y), 15000);
				p->SetMoveState(PEDMOVE_RUN);
				p->SetMoveAnim();
				it = retaliatingDrivers.erase(it);
				continue;
			}

			auto avIt = avatarProxies.find(rd.targetPlayerId);
			CPed *targetAvatar = (avIt != avatarProxies.end()) ? avIt->second.ped : nil;

			// Aggressive / gang driver: try to reclaim their car if the player is still sitting in it & stopped/slow.
			const ManagedNetEntity *vehMe = (rd.vehNetId != kInvalidEntityId)
				? server->Ownership().Find(rd.vehNetId)
				: nullptr;
			const bool targetStillDrivingCar = rd.wantsReclaimCar && vehMe != nullptr && !vehMe->destroyed &&
				vehMe->ownerPlayerId == rd.targetPlayerId && targetRig.inVehicle && targetRig.vehicleNetId == rd.vehNetId;
			if(targetStillDrivingCar){
				auto epIt = entityProxies.find(rd.vehNetId);
				CVehicle *veh = (epIt != entityProxies.end() && epIt->second.poolRef >= 0 && vPool != nil)
					? vPool->GetAt(epIt->second.poolRef)
					: nil;
				if(veh != nil){
					const CVector vp = veh->GetPosition();
					const float distToCar = std::hypot(vp.x - pp.x, vp.y - pp.y);
					const float carSpeed = std::hypot(targetRig.velocity.x, targetRig.velocity.y);
					if(!rd.engaged){
						rd.engaged = true;
						p->Say(SOUND_PED_ATTACK);
						rd.lastSpeechMs = nowMs;
					}
					if(distToCar <= 2.9f && carSpeed < 2.2f){
						if(server->ServerNpcReclaimVehicle(rd.vehNetId, rd.targetPlayerId)){
							p->Say(SOUND_PED_CAR_JACKING);
							broadcastPedSpeech(rd.pedNetId, p, SOUND_PED_CAR_JACKING);
							// Return the car to Studio's live traffic bridge and re-seat the angry owner!
							const int32 vRef = epIt->second.poolRef;
							entityProxies.erase(epIt);
							bridgedNetToVehRef[rd.vehNetId] = vRef;
							bridgedVehRefToNet[vRef] = rd.vehNetId;
							veh->SetIsStatic(false);
							veh->AddToMovingList();
							veh->SetStatus(STATUS_PHYSICS);
							veh->SetDriver(p);
							p->bInVehicle = true;
							p->m_pMyVehicle = veh;
							veh->AutoPilot.m_nCarMission = MISSION_CRUISE;
							veh->AutoPilot.m_nCruiseSpeed = 16;
							// Bridged ped loop will naturally despawn the on-foot ped net ID now that p->bInVehicle == true.
							it = retaliatingDrivers.erase(it);
							continue;
						}
					}else{
						p->SetSeek(vp, 1.8f);
						p->SetMoveState(PEDMOVE_RUN);
						p->SetMoveAnim();
					}
					++it;
					continue;
				}
			}

			// Otherwise pursue and fight the player on foot cleanly without clipping/spinning into the static avatar!
			if(targetAvatar != nil){
				const float faceYaw = std::atan2(-(targetRig.rootPos.x - pp.x), targetRig.rootPos.y - pp.y);
				if(distToTarget <= 1.85f){
					// Stand slightly off from the player's collider, face them smoothly, and throw timed punches.
					p->ClearObjective();
					p->SetIdle();
					p->SetMoveState(PEDMOVE_STILL);
					p->SetMoveSpeed(0.0f, 0.0f, p->GetMoveSpeed().z);
					p->m_fRotationDest = faceYaw;
					if(distToTarget < 1.05f && distToTarget > 0.05f){
						const float pushOut = (1.05f - distToTarget) * 0.5f;
						const float ux = (pp.x - targetRig.rootPos.x) / distToTarget;
						const float uy = (pp.y - targetRig.rootPos.y) / distToTarget;
						p->SetPosition(ClampToSafeWorldSectorBounds({ pp.x + ux * pushOut, pp.y + uy * pushOut, pp.z }));
					}
					if((nowMs - rd.lastAttackMs) >= 1150u){
						rd.lastAttackMs = nowMs;
						if(RpClump *clump = p->GetClump(); clump != nil && RpAnimBlendClumpIsInitialized(clump)){
							if(CAnimBlendAssociation *pa = CAnimManager::BlendAnimation(clump, ASSOCGRP_STD, ANIM_STD_PUNCH, 8.0f))
								pa->speed = 1.0f;
						}
						server->ServerApplyNpcDamageToPlayer(rd.targetPlayerId, 12u, nowMs);
						if(nowMs - rd.lastSpeechMs >= 2600u){
							p->Say(SOUND_PED_ATTACK);
							rd.lastSpeechMs = nowMs;
						}
					}
				}else{
					if(!rd.engaged){
						rd.engaged = true;
						if(nowMs - rd.lastSpeechMs >= 3500u){
							p->Say(SOUND_PED_ATTACK);
							rd.lastSpeechMs = nowMs;
						}
					}
					p->SetSeek(CVector(targetRig.rootPos.x, targetRig.rootPos.y, targetRig.rootPos.z), 1.45f);
					p->SetMoveState(PEDMOVE_RUN);
					p->SetMoveAnim();
				}
			}
			++it;
		}

		// 3c. Stream authoritative ped & car-driver vocal audio (SOUND_PED_*) to nearby VR clients.
		if(pPool != nil){
			for(const auto &kv : bridgedNetToPedRef){
				CPed *p = pPool->GetAt(kv.second);
				if(p == nil) continue;
				const uint32_t sndStart = p->m_lastSoundStart;
				auto &prevStart = bridgedPedLastSoundStart[kv.first];
				if(sndStart != 0u && sndStart != prevStart){
					prevStart = sndStart;
					broadcastPedSpeech(kv.first, p, p->m_lastQueuedSound);
				}
			}
		}
		if(vPool != nil){
			for(const auto &kv : bridgedNetToVehRef){
				CVehicle *v = vPool->GetAt(kv.second);
				if(v == nil || v->pDriver == nil) continue;
				const uint32_t sndStart = v->pDriver->m_lastSoundStart;
				auto &prevStart = bridgedCarDriverLastSoundStart[kv.first];
				if(sndStart != 0u && sndStart != prevStart){
					prevStart = sndStart;
					broadcastPedSpeech(kv.first, v->pDriver, v->pDriver->m_lastQueuedSound);
				}
			}
		}

		// 4. Register newly spawned local GTA III ambient, police, roadblock & emergency cars/peds into the coordinator.
		if(m.traffic != TrafficDensityMode::Off || m.wanted != WantedPolicy::Disabled){
			RefreshStreamingClusters();

			std::unordered_set<const CVehicle *> skipVehs;
			std::unordered_set<const CPed *> skipPeds;
			for(const auto &kv : avatarProxies){
				if(kv.second.ped != nil) skipPeds.insert(kv.second.ped);
			}
			for(const auto &kv : entityProxies){
				if(kv.second.driverPoolRef >= 0 && pPool != nil){
					if(CPed *dp = pPool->GetAt(kv.second.driverPoolRef)) skipPeds.insert(dp);
				}
				if(kv.second.poolRef < 0) continue;
				if(kv.second.kind == NetEntityKind::Vehicle && vPool != nil){
					if(CVehicle *v = vPool->GetAt(kv.second.poolRef)) skipVehs.insert(v);
				}else if(kv.second.kind == NetEntityKind::AmbientPed && pPool != nil){
					if(CPed *p = pPool->GetAt(kv.second.poolRef)) skipPeds.insert(p);
				}
			}

			// Prevent overcrowding around single Ped Attractors (such as Luigi's Sex Club 7) across every active cluster.
			if(pPool != nil && !activeStreamingClusters.empty()){
				std::vector<int> nearCounts(activeStreamingClusters.size(), 0);
				for(int32 i = 0; i < pPool->GetSize(); ++i){
					CPed *p = pPool->GetSlot(i);
					if(p == nil || p->bInVehicle || p->IsPlayer() || p->m_nPedType == PEDTYPE_COP ||
					   p->m_nPedType == PEDTYPE_EMERGENCY || p->m_nPedType == PEDTYPE_FIREMAN ||
					   p->DyingOrDead() || skipPeds.count(p))
						continue;
					const CVector pos = p->GetPosition();
					for(size_t ci = 0; ci < activeStreamingClusters.size(); ++ci){
						const Vec3 &ac = activeStreamingClusters[ci].center;
						const float dx = pos.x - ac.x;
						const float dy = pos.y - ac.y;
						if(dx * dx + dy * dy <= 18.0f * 18.0f){
							++nearCounts[ci];
							const int32 ref = CPools::GetPedRef(p);
							if(nearCounts[ci] > 5 && !bridgedPedRefToNet.count(ref) && p->CanBeDeleted()){
								CPopulation::RemovePed(p);
							}
							break;
						}
					}
				}
			}

			if(vPool != nil && bridgedNetToVehRef.size() < kServerFullDensityMaxBridgedVehicles){
				for(int32 i = 0; i < vPool->GetSize() && bridgedNetToVehRef.size() < kServerFullDensityMaxBridgedVehicles; ++i){
					CVehicle *v = vPool->GetSlot(i);
					if(v == nil || v->IsTrain() || v->IsHeli() || skipVehs.count(v))
						continue;
					const int32 ref = CPools::GetVehicleRef(v);
					if(bridgedVehRefToNet.count(ref))
						continue;
					const bool isServiceVeh = v->bIsLawEnforcer || v->bIsAmbulanceOnDuty || v->bIsFireTruckOnDuty ||
					                          IsLawVehicleModel(v->GetModelIndex()) ||
					                          v->GetModelIndex() == MI_AMBULAN || v->GetModelIndex() == MI_FIRETRUCK;
					if(m.traffic == TrafficDensityMode::Off && !isServiceVeh)
						continue;
					const CVector pos = v->GetPosition();
					if(!IsInsideSafeWorldSectorBounds(pos))
						continue;
					const int ci = FindOwningClusterIndex({ pos.x, pos.y, pos.z }, activeStreamingClusters, 205.0f);
					if(ci < 0)
						continue;
					auto &cluster = activeStreamingClusters[static_cast<size_t>(ci)];
					if(!isServiceVeh && cluster.currentVehicles >= cluster.vehicleBudget)
						continue;
					const uint16_t netId = server->ServerSpawnWorldEntity(
						NetEntityKind::Vehicle,
						static_cast<uint16_t>(v->GetModelIndex()),
						{ pos.x, pos.y, pos.z },
						isServiceVeh ? OwnershipTier::PromotedActive : OwnershipTier::CruiseOwned,
						v->m_currentColour1, v->m_currentColour2,
						v->m_aExtras[0], v->m_aExtras[1]);
					if(netId != kInvalidEntityId){
						bridgedNetToVehRef[netId] = ref;
						bridgedVehRefToNet[ref] = netId;
						++cluster.currentVehicles;
						maxObservedEntityId = std::max(maxObservedEntityId, netId);
					}
				}
			}

			// ServerWorldRuntime never runs single-camera CCarCtrl::RemoveDistantCars(),
			// so prune any unbridged stray vehicles that are far from ALL active player clusters
			// or over budget when pool headroom gets tight.
			if(vPool != nil && !activeStreamingClusters.empty()){
				const bool lowPoolHeadroom = (vPool->GetNoOfFreeSpaces() < 64);
				for(int32 i = vPool->GetSize() - 1; i >= 0; --i){
					CVehicle *v = vPool->GetSlot(i);
					if(v == nil || v->IsTrain() || v->IsHeli() || v->IsPlane() || skipVehs.count(v) || v->bIsLocked || !v->CanBeDeleted())
						continue;
					const int32 ref = CPools::GetVehicleRef(v);
					if(bridgedVehRefToNet.count(ref))
						continue;
					const CVector pos = v->GetPosition();
					const bool tooFarFromAll = ShouldPruneFromAllClusters({ pos.x, pos.y, pos.z }, activeStreamingClusters, 235.0f);
					bool excessInFullCluster = false;
					if(!tooFarFromAll && lowPoolHeadroom){
						const int ci = FindOwningClusterIndex({ pos.x, pos.y, pos.z }, activeStreamingClusters, 205.0f);
						if(ci >= 0 && activeStreamingClusters[static_cast<size_t>(ci)].currentVehicles >=
						              activeStreamingClusters[static_cast<size_t>(ci)].vehicleBudget){
							excessInFullCluster = true;
						}
					}
					if(tooFarFromAll || excessInFullCluster){
						if(v->pDriver != nil){ CPopulation::RemovePed(v->pDriver); v->pDriver = nil; }
						for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
							if(v->pPassengers[j] != nil){
								CPopulation::RemovePed(v->pPassengers[j]);
								v->pPassengers[j] = nil;
								if(v->m_nNumPassengers > 0) --v->m_nNumPassengers;
							}
						}
						CCarCtrl::RemoveFromInterestingVehicleList(v);
						CWorld::Remove(v);
						delete v;
					}
				}
			}

			if(pPool != nil && bridgedNetToPedRef.size() < kServerFullDensityMaxBridgedPeds){
				for(int32 i = 0; i < pPool->GetSize() && bridgedNetToPedRef.size() < kServerFullDensityMaxBridgedPeds; ++i){
					CPed *p = pPool->GetSlot(i);
					if(p == nil || p->bInVehicle || p->IsPlayer() || p->DyingOrDead() || skipPeds.count(p))
						continue;
					const int32 ref = CPools::GetPedRef(p);
					if(bridgedPedRefToNet.count(ref))
						continue;
					const bool isServicePed = (p->m_nPedType == PEDTYPE_COP ||
					                           p->m_nPedType == PEDTYPE_EMERGENCY ||
					                           p->m_nPedType == PEDTYPE_FIREMAN);
					if(m.traffic == TrafficDensityMode::Off && !isServicePed)
						continue;
					const CVector pos = p->GetPosition();
					if(!IsInsideSafeWorldSectorBounds(pos))
						continue;
					const int ci = FindOwningClusterIndex({ pos.x, pos.y, pos.z }, activeStreamingClusters, 185.0f);
					if(ci < 0)
						continue;
					auto &cluster = activeStreamingClusters[static_cast<size_t>(ci)];
					if(!isServicePed && cluster.currentPeds >= cluster.pedBudget)
						continue;
					const uint16_t netId = server->ServerSpawnWorldEntity(
						NetEntityKind::AmbientPed,
						static_cast<uint16_t>(p->GetModelIndex()),
						{ pos.x, pos.y, pos.z },
						isServicePed ? OwnershipTier::PromotedActive : OwnershipTier::CruiseOwned);
					if(netId != kInvalidEntityId){
						if(isServicePed){
							if(ManagedNetEntity *mut = server->Ownership().FindMutable(netId))
								mut->health = static_cast<uint16_t>(std::clamp(p->m_fHealth + p->m_fArmour, 100.0f, 300.0f));
						}
						bridgedNetToPedRef[netId] = ref;
						bridgedPedRefToNet[ref] = netId;
						++cluster.currentPeds;
						maxObservedEntityId = std::max(maxObservedEntityId, netId);
					}
				}
			}
		}

		// 4b. Authoritative burning-car countdown + hard destroyed-state sync on Studio live entities.
		// NetStudio's DebugWorld loop does not step gFireManager (which assumes a live FindPlayerPed),
		// so Studio drains burning vehicles (< 250 HP) at GTA III's ~55 HP/sec fire rate and forces
		// them to brake to a halt before exploding naturally in lockstep with every VR client.
		const float burnDtSec = (lastFireStepMs != 0u && nowMs > lastFireStepMs)
			? std::min(0.1f, float(nowMs - lastFireStepMs) * 0.001f)
			: 0.016f;
		lastFireStepMs = nowMs;
		if(vPool != nil){
			for(const auto &kv : bridgedNetToVehRef){
				const ManagedNetEntity *me = server->Ownership().Find(kv.first);
				CVehicle *v = vPool->GetAt(kv.second);
				if(me == nullptr || v == nil) continue;
				const bool wreckedNow = (v->GetStatus() == STATUS_WRECKED || v->bRenderScorched || v->m_fHealth <= 0.0f);
				if(me->destroyed && !wreckedNow){
					ApplyStudioVehicleWreckedVisuals(v, /*applyBlastJump=*/true);
					const CVector vp = v->GetPosition();
					WorldEffectNotification blast{};
					blast.kind = WorldEffectKind::Explosion;
					blast.subType = static_cast<uint8_t>(EXPLOSION_CAR);
					blast.position = { vp.x, vp.y, vp.z };
					blast.direction = { 0.0f, 0.0f, 1.0f };
					blast.magnitude = 1.0f;
					server->ServerBroadcastWorldEffect(blast);
					ApplyStudioWorldEffect(blast, nowMs);
				}else if(!me->destroyed && !wreckedNow && v->m_fHealth > 0.0f && v->m_fHealth < 250.0f){
					if(v->GetStatus() == STATUS_SIMPLE){
						v->SetStatus(STATUS_PHYSICS);
						CCarCtrl::SwitchVehicleToRealPhysics(v);
					}
					v->AutoPilot.m_nCruiseSpeed = 0;
					v->AutoPilot.m_nCarMission = MISSION_NONE;
					v->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_STOP_FOR_CARS;
					v->m_fGasPedal = 0.0f;
					v->m_fBrakePedal = 1.0f;
					v->m_fHealth = std::max(0.0f, v->m_fHealth - 55.0f * burnDtSec);
					if(nowMs - lastBurnParticleMs >= 75u){
						const CVector hood = v->GetPosition() + v->GetForward() * 1.45f + CVector(0.0f, 0.0f, 0.55f);
						CParticle::AddParticle(PARTICLE_CARFLAME, hood, CVector(0.0f, 0.0f, 0.08f), nil, 0.9f);
						CParticle::AddParticle(PARTICLE_CARFLAME_SMOKE, hood + CVector(0.0f, 0.0f, 0.55f),
							CVector(0.0f, 0.0f, 0.0f));
					}
				}else if(me->destroyed || wreckedNow){
					v->SetStatus(STATUS_WRECKED);
					v->bEngineOn = false;
					v->m_fGasPedal = 0.0f;
					v->m_fBrakePedal = 1.0f;
					v->AutoPilot.m_nCruiseSpeed = 0;
					v->AutoPilot.m_nCarMission = MISSION_NONE;
					v->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_STOP_FOR_CARS;
				}
			}
			if(nowMs - lastBurnParticleMs >= 75u)
				lastBurnParticleMs = nowMs;
		}
		if(pPool != nil){
			for(const auto &kv : bridgedNetToPedRef){
				const ManagedNetEntity *me = server->Ownership().Find(kv.first);
				CPed *p = pPool->GetAt(kv.second);
				if(me == nullptr || p == nil) continue;
				if(me->destroyed && !p->DyingOrDead()){
					// If native CEmergencyPed CPR revived this ped (m_fHealth restored), replicate revival!
					if(p->m_fHealth >= 50.0f){
						server->ServerRevivePedEntity(kv.first, static_cast<uint16_t>(std::clamp(p->m_fHealth, 50.0f, 255.0f)));
					}else{
						p->m_fHealth = 0.0f;
						p->SetDie(ANIM_STD_KO_SHOT_FACE, 4.0f, 1.0f);
					}
				}else if(!me->destroyed && (p->DyingOrDead() || p->m_fHealth <= 0.0f)){
					server->ServerApplyWorldEntityDamage(kv.first, 200u, 0u, kServerWorldOwnerId, nowMs);
					if(m.traffic != TrafficDensityMode::Off &&
					   p->m_nPedType != PEDTYPE_COP &&
					   p->m_nPedType != PEDTYPE_EMERGENCY &&
					   p->m_nPedType != PEDTYPE_FIREMAN){
						gAccidentManager.ReportAccident(p);
						server->ServerExtendEntityDespawn(kv.first, nowMs + 24000u);
					}
				}
			}
		}

		// 5. Stream snapshots: 15 Hz (66 ms) baseline for cruise traffic + 30 Hz (33 ms) boost for interacted/promoted peds.
		const bool fullTick = (nowMs - lastBridgeMs >= 66u);
		const bool promotedTick = !fullTick && (nowMs - lastPromotedBridgeMs >= 33u);
		if(!fullTick && !promotedTick)
			return;
		if(fullTick){
			lastBridgeMs = nowMs;
			lastPromotedBridgeMs = nowMs;
		}else{
			lastPromotedBridgeMs = nowMs;
		}

		std::vector<NetVehicleSnapshot> carSnaps;
		std::vector<NetAmbientPedSnapshot> pedSnaps;
		carSnaps.reserve(bridgedNetToVehRef.size());
		pedSnaps.reserve(bridgedNetToPedRef.size());

		if(vPool != nil){
			for(const auto &kv : bridgedNetToVehRef){
				const ManagedNetEntity *me = server->Ownership().Find(kv.first);
				CVehicle *v = vPool->GetAt(kv.second);
				if(me == nullptr || v == nil) continue;
				const CVector vpCur = v->GetPosition();
				const bool isBoosted = (me->tier == OwnershipTier::PromotedActive) ||
				                       server->IsEntityTemporarilyPromoted(kv.first, nowMs) ||
				                       server->IsEntityNearAnyPlayer({ vpCur.x, vpCur.y, vpCur.z }, 35.0f) ||
				                       (v->m_fHealth > 0.0f && v->m_fHealth < 250.0f);
				if(!fullTick && !isBoosted)
					continue;
				const bool wreckedNow = (v->GetStatus() == STATUS_WRECKED || v->bRenderScorched || v->m_fHealth <= 0.0f);
				if(wreckedNow && !me->destroyed){
					ApplyStudioVehicleWreckedVisuals(v, /*applyBlastJump=*/true);
					server->Ownership().PromoteEntity(kv.first);
					server->ServerApplyWorldEntityDamage(kv.first, 2000u, 0u, kServerWorldOwnerId, nowMs);
					const CVector vp = v->GetPosition();
					WorldEffectNotification blast{};
					blast.kind = WorldEffectKind::Explosion;
					blast.subType = static_cast<uint8_t>(EXPLOSION_CAR);
					blast.position = { vp.x, vp.y, vp.z };
					blast.direction = { 0.0f, 0.0f, 1.0f };
					blast.magnitude = 1.0f;
					server->ServerBroadcastWorldEffect(blast);
					ApplyStudioWorldEffect(blast, nowMs);
				}
				const CVector p = v->GetPosition();
				const CVector vel = v->GetMoveSpeed();
				const CVector ang = v->GetTurnSpeed();
				NetVehicleSnapshot vs{};
				vs.entityId = kv.first;
				vs.leaseEpoch = me->leaseEpoch;
				vs.modelId = static_cast<uint16_t>(v->GetModelIndex());
				vs.position = { p.x, p.y, p.z };
				vs.orientation = MatrixToQuat(v->GetMatrix());
				vs.linearVel = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
				vs.angularVel = { ang.x * 50.0f, ang.y * 50.0f, ang.z * 50.0f };
				vs.health = (me->destroyed || wreckedNow) ? 0u : static_cast<uint16_t>(std::clamp(v->m_fHealth, 0.0f, 2500.0f));
				vs.steerAngle = std::clamp(v->m_fSteerAngle, -1.0f, 1.0f);
				vs.throttleBrake = std::clamp(v->m_fGasPedal - v->m_fBrakePedal, -1.0f, 1.0f);
				const uint16_t drvModel = (v->pDriver != nil && !v->pDriver->IsPlayer())
					? static_cast<uint16_t>(v->pDriver->GetModelIndex())
					: 0u;
				const bool drvDead = (v->pDriver != nil && v->pDriver->DyingOrDead());
				vs.flags = NetVehicleSnapshot::PackFlags(
					drvModel, v->m_bSirenOrAlarm != 0, drvDead, v->bLightsOn != 0, v->bEngineOn != 0,
					v->m_nCarHornTimer != 0, v->m_fBrakePedal > 0.1f || v->bIsHandbrakeOn != 0);
				vs.damageMask = ExtractVehicleDamageMask(v);
				carSnaps.push_back(vs);
			}
		}
		if(pPool != nil){
			for(const auto &kv : bridgedNetToPedRef){
				const ManagedNetEntity *me = server->Ownership().Find(kv.first);
				CPed *p = pPool->GetAt(kv.second);
				if(me == nullptr || p == nil) continue;
				const CVector pos = p->GetPosition();
				const bool isBoosted = (me->tier == OwnershipTier::PromotedActive) ||
				                       server->IsEntityTemporarilyPromoted(kv.first, nowMs) ||
				                       server->IsEntityNearAnyPlayer({ pos.x, pos.y, pos.z }, 35.0f);
				if(!fullTick && !isBoosted)
					continue;
				const CVector vel = p->GetMoveSpeed();
				auto hIt = bridgedPedHitUntilMs.find(kv.first);
				const bool hitActive = (hIt != bridgedPedHitUntilMs.end() && nowMs < hIt->second);
				NetAmbientPedSnapshot ps{};
				ps.entityId = kv.first;
				ps.leaseEpoch = me->leaseEpoch;
				ps.modelId = static_cast<uint16_t>(p->GetModelIndex());
				ps.position = { pos.x, pos.y, pos.z };
				ps.velocity = { vel.x * 50.0f, vel.y * 50.0f, vel.z * 50.0f };
				ps.headingRad = p->m_fRotationCur;
				ps.animState = ClassifyPedAnimState(p, hitActive);
				ps.health = (me->destroyed || p->DyingOrDead())
					? 0u
					: static_cast<uint8_t>(std::clamp(p->m_fHealth, 0.0f, 255.0f));
				if(CWeapon *wep = p->GetWeapon(); wep != nil)
					ps.weaponAndFlags = static_cast<uint16_t>(static_cast<uint8_t>(wep->m_eWeaponType));
				anim_sync::CaptureLivePedAnimStack(p, ps);
				pedSnaps.push_back(ps);
			}
		}

		if(!pedSnaps.empty() || !carSnaps.empty())
			server->ServerStreamWorldEntities(nowMs, pedSnaps, carSnaps);

		// 6. Broadcast shared world environment (CClock, CWeather, CTrafficLights phase) at 1 Hz or on UI change.
		if(envSyncDirty || (nowMs - lastEnvSyncMs >= 1000u)){
			envSyncDirty = false;
			lastEnvSyncMs = nowMs;
			NetWorldEnvironmentSnapshot env{};
			env.gameHour = CClock::ms_nGameClockHours % 24u;
			env.gameMinute = CClock::ms_nGameClockMinutes % 60u;
			env.msPerGameMinute = static_cast<uint16_t>(std::clamp<uint32>(CClock::ms_nMillisecondsPerGameMinute, 100u, 60000u));
			env.oldWeather = static_cast<int8_t>(std::clamp<int>(CWeather::OldWeatherType, 0, 3));
			env.newWeather = static_cast<int8_t>(std::clamp<int>(CWeather::NewWeatherType, 0, 3));
			env.forcedWeather = (CWeather::ForcedWeatherType >= 0 && CWeather::ForcedWeatherType <= 3)
				? static_cast<int8_t>(CWeather::ForcedWeatherType)
				: static_cast<int8_t>(-1);
			env.SetWeatherInterp(CWeather::InterpolationValue);
			env.trafficLightPhaseMs = static_cast<uint16_t>(CTimer::GetTimeInMilliseconds() & 16383u);
			env.bridgeState = static_cast<uint8_t>(std::clamp(CBridge::State, 0, 5));
			server->ServerUpdateWorldEnvironment(env, nowMs);
		}
	}

	void ApplyStudioWorldEffect(const WorldEffectNotification &ev, uint32_t nowMs)
	{
		const CVector pos = ClampToSafeWorldSectorBounds(ev.position);
		if(ev.kind == WorldEffectKind::Explosion){
			const bool isCarBlast = (ev.subType == EXPLOSION_CAR || ev.subType == EXPLOSION_CAR_QUICK);
			const RwRGBA smokeCol = { 130, 130, 130, 255 };
			const RwRGBA fireCol = { 255, 185, 80, 255 };
			CPointLights::AddLight(CPointLights::LIGHT_POINT,
				pos, CVector(0.0f, 0.0f, 0.0f), isCarBlast ? 24.0f : 16.0f,
				1.0f, 0.72f, 0.25f, CPointLights::FOG_NONE, false);
			CParticle::AddParticle(PARTICLE_EXPLOSION_LFAST, pos, CVector(0.0f, 0.0f, 0.0f), nil, isCarBlast ? 7.5f : 5.2f, smokeCol);
			CParticle::AddParticle(PARTICLE_EXPLOSION_MEDIUM, pos + CVector(0.0f, 0.0f, 0.6f), CVector(0.0f, 0.0f, 0.06f), nil, isCarBlast ? 5.0f : 3.4f, fireCol);
			CParticle::AddParticle(PARTICLE_GUNSMOKE2, pos + CVector(0.0f, 0.0f, 1.2f), CVector(0.0f, 0.0f, 0.14f), nil, isCarBlast ? 2.0f : 1.2f);
			if(isCarBlast){
				for(int k = 0; k < 6; ++k){
					const float ang = static_cast<float>(k) * (6.2831853f / 6.0f);
					const CVector off(std::cos(ang) * 1.4f, std::sin(ang) * 1.4f, 0.4f);
					CParticle::AddParticle(PARTICLE_EXPLOSION_MEDIUM, pos + off, CVector(off.x * 0.06f, off.y * 0.06f, 0.10f), nil, 3.2f, fireCol);
				}
			}
			if(ev.subType == EXPLOSION_MOLOTOV || isCarBlast){
				if(activeStudioFires.size() < 24u)
					activeStudioFires.push_back({ pos, isCarBlast ? 2.0f : 1.6f, nowMs + (isCarBlast ? 12000u : 8000u), nowMs });
				if(serverRunning && server && server->Manifest().traffic != TrafficDensityMode::Off)
					gFireManager.StartFire(pos, isCarBlast ? 2.0f : 1.5f, true);
			}
			// Panic nearby authoritative bridged peds within 20 m of the blast.
			if(CPedPool *pPool = CPools::GetPedPool()){
				for(const auto &kv : bridgedNetToPedRef){
					if(CPed *p = pPool->GetAt(kv.second)){
						const CVector pp = p->GetPosition();
						const float dx = pp.x - pos.x;
						const float dy = pp.y - pos.y;
						if(dx * dx + dy * dy <= 20.0f * 20.0f){
							const float dlen = std::max(0.01f, std::hypot(dx, dy));
							EntityInteractionNotification panic{};
							panic.entityId = kv.first;
							panic.kind = EntityInteractionKind::GunshotPanic;
							panic.sourcePos = ev.position;
							panic.impulseDir = { dx / dlen, dy / dlen, 0.0f };
							panic.intensity = 1.0f;
							ApplyAuthoritativePedInteraction(p, panic);
						}
					}
				}
			}
		}else if(ev.kind == WorldEffectKind::Fire){
			if(activeStudioFires.size() < 24u){
				const float str = std::clamp(ev.magnitude, 0.6f, 2.8f);
				activeStudioFires.push_back({ pos, str, nowMs + 8000u, nowMs });
			}
			if(serverRunning && server && server->Manifest().traffic != TrafficDensityMode::Off)
				gFireManager.StartFire(pos, std::clamp(ev.magnitude, 0.8f, 2.2f), true);
		}else if(ev.kind == WorldEffectKind::WaterCannon){
			CVector nozzle = pos;
			CVector sprayDir(ev.direction.x, ev.direction.y, ev.direction.z);
			if(sprayDir.MagnitudeSqr() < 1e-6f) sprayDir = CVector(0.0f, 1.0f, 0.0f);
			else sprayDir.Normalise();
			CVector sprayVel = sprayDir * 0.55f;
			CWaterCannons::UpdateOne(static_cast<uint32>(ev.modelId ? ev.modelId : 1u), &nozzle, &sprayVel);
			CParticle::AddParticle(PARTICLE_WATER_HYDRANT, nozzle + sprayDir * 1.4f, sprayDir * 0.25f);
		}else if(ev.kind == WorldEffectKind::HeliTracer){
			CVector dir(ev.direction.x, ev.direction.y, ev.direction.z);
			if(dir.MagnitudeSqr() < 1e-6f) dir = CVector(0.0f, 0.0f, -1.0f);
			else dir.Normalise();
			const float span = std::clamp(ev.magnitude, 8.0f, 75.0f);
			const CVector endPt = pos + dir * span;
			CParticle::AddParticle(PARTICLE_HELI_ATTACK, pos, (endPt - pos) * 0.15f);
			CPointLights::AddLight(CPointLights::LIGHT_POINT,
				pos, CVector(0.0f, 0.0f, 0.0f), 8.0f,
				1.0f, 0.85f, 0.35f, CPointLights::FOG_NONE, false);
		}else if(ev.kind == WorldEffectKind::ProjectileLaunch){
			CVector dir(ev.direction.x, ev.direction.y, ev.direction.z);
			if(dir.MagnitudeSqr() < 1e-6f) dir = CVector(0.0f, 1.0f, 0.0f);
			else dir.Normalise();
			CPointLights::AddLight(CPointLights::LIGHT_POINT,
				pos, CVector(0.0f, 0.0f, 0.0f), 6.0f,
				1.0f, 0.65f, 0.15f, CPointLights::FOG_NONE, false);
			CParticle::AddParticle(PARTICLE_GUNSMOKE2, pos, dir * 0.25f, nil, 0.28f);
		}else if(ev.kind == WorldEffectKind::PropBreak){
			if(CObjectPool *oPool = CPools::GetObjectPool()){
				CObject *bestObj = nil;
				float bestDistSq = 3.5f * 3.5f;
				for(int32 i = 0; i < oPool->GetSize(); ++i){
					CObject *obj = oPool->GetSlot(i);
					if(obj == nil || obj->bIsPickup)
						continue;
					if(ev.modelId != 0 && static_cast<uint16_t>(obj->GetModelIndex()) != ev.modelId)
						continue;
					const CVector op = obj->GetPosition();
					const float dx = op.x - pos.x;
					const float dy = op.y - pos.y;
					const float dz = op.z - pos.z;
					const float d2 = dx * dx + dy * dy + dz * dz;
					if(d2 < bestDistSq){
						bestDistSq = d2;
						bestObj = obj;
					}
				}
				if(bestObj != nil){
					bestObj->SetIsStatic(false);
					bestObj->AddToMovingList();
					bestObj->bHasBeenDamaged = true;
					const float push = std::clamp(ev.magnitude * 0.025f, 0.06f, 0.28f);
					bestObj->m_vecMoveSpeed.x += ev.direction.x * push;
					bestObj->m_vecMoveSpeed.y += ev.direction.y * push;
					bestObj->m_vecMoveSpeed.z += 0.08f;
					bestObj->m_vecTurnSpeed.x += -ev.direction.y * 0.09f;
					bestObj->m_vecTurnSpeed.y += ev.direction.x * 0.09f;
				}
			}
		}
	}

	void ApplyStudioProjectileEvent(const NetProjectileEvent &ev, uint32_t nowMs)
	{
		const CVector pos = ClampToSafeWorldSectorBounds(ev.position);
		if(ev.op == NetProjectileOp::Launch){
			auto oldIt = activeStudioProjectiles.find(ev.projectileId);
			if(oldIt != activeStudioProjectiles.end()){
				if(oldIt->second.meshObj != nil){
					CWorld::Remove(oldIt->second.meshObj);
					delete oldIt->second.meshObj;
				}
				activeStudioProjectiles.erase(oldIt);
			}
			StudioActiveProjectile sp{};
			sp.projectileId = ev.projectileId;
			sp.type = ev.type;
			sp.instigatorPlayerId = ev.instigatorPlayerId;
			sp.position = { pos.x, pos.y, pos.z };
			sp.velocity = ev.velocity;
			sp.expireMs = nowMs + static_cast<uint32_t>(std::clamp<uint16_t>(ev.fuseRemainingMs, 200u, 5000u)) + 800u;
			sp.lastTrailMs = nowMs;

			int32 mid = MI_GRENADE;
			if(ev.type == NetProjectileType::Molotov) mid = MI_MOLOTOV;
			else if(ev.type == NetProjectileType::Rocket) mid = MI_MISSILE;
			if(!CStreaming::HasModelLoaded(mid)){
				CStreaming::RequestModel(mid, STREAMFLAGS_DONT_REMOVE);
				CStreaming::LoadAllRequestedModels(false);
			}
			if(CStreaming::HasModelLoaded(mid) && CPools::GetObjectPool() != nil &&
			   CPools::GetObjectPool()->GetNoOfFreeSpaces() > 2){
				CProjectile *obj = new CProjectile(mid);
				if(obj != nil){
					obj->SetPosition(pos);
					obj->bUsesCollision = false;
					obj->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
					CWorld::Add(obj);
					obj->RemoveFromMovingList();
					obj->SetIsStatic(true);
					sp.meshObj = obj;
				}
			}
			activeStudioProjectiles[ev.projectileId] = sp;
			if(ev.type == NetProjectileType::Rocket){
				CPointLights::AddLight(CPointLights::LIGHT_POINT,
					pos, CVector(0.0f, 0.0f, 0.0f), 8.0f,
					1.0f, 0.65f, 0.15f, CPointLights::FOG_NONE, false);
				CParticle::AddParticle(PARTICLE_GUNSMOKE2, pos, CVector(0.0f, 0.0f, 0.04f), nil, 0.4f);
			}
			return;
		}

		if(ev.op == NetProjectileOp::StateSync){
			auto it = activeStudioProjectiles.find(ev.projectileId);
			if(it == activeStudioProjectiles.end())
				return;
			it->second.position = { pos.x, pos.y, pos.z };
			it->second.velocity = ev.velocity;
			if(ev.fuseRemainingMs > 0u)
				it->second.expireMs = nowMs + static_cast<uint32_t>(std::clamp<uint16_t>(ev.fuseRemainingMs, 100u, 5000u)) + 800u;
			if(it->second.meshObj != nil){
				it->second.meshObj->SetPosition(pos);
				it->second.meshObj->GetMatrix().UpdateRW();
				it->second.meshObj->UpdateRwFrame();
				it->second.meshObj->RemoveAndAdd();
			}
			return;
		}

		if(ev.op == NetProjectileOp::Detonate){
			auto it = activeStudioProjectiles.find(ev.projectileId);
			if(it != activeStudioProjectiles.end()){
				if(it->second.meshObj != nil){
					CWorld::Remove(it->second.meshObj);
					delete it->second.meshObj;
					it->second.meshObj = nil;
				}
				activeStudioProjectiles.erase(it);
			}
			const ProjectileSpec spec = GetProjectileSpec(ev.type);
			WorldEffectNotification blast{};
			blast.instigatorPlayerId = ev.instigatorPlayerId;
			blast.kind = WorldEffectKind::Explosion;
			blast.subType = spec.explosionType;
			blast.position = { pos.x, pos.y, pos.z };
			blast.direction = { 0.0f, 0.0f, 1.0f };
			blast.magnitude = 1.0f;
			ApplyStudioWorldEffect(blast, nowMs);

			// Apply physical blast knockback impulses to nearby Studio bridged vehicles & peds.
			if(CVehiclePool *vPool = CPools::GetVehiclePool()){
				for(const auto &kv : bridgedNetToVehRef){
					if(CVehicle *v = vPool->GetAt(kv.second)){
						if(v->IsTrain()) continue;
						const CVector vp = v->GetPosition();
						const BlastEvaluation be = EvaluateBlastFalloff(
							ev.type, blast.position, { vp.x, vp.y, vp.z }, /*isVehicle=*/true, /*isPlayer=*/false);
						if(!be.inRange) continue;
						if(v->GetStatus() == STATUS_SIMPLE){
							v->SetStatus(STATUS_PHYSICS);
							CCarCtrl::SwitchVehicleToRealPhysics(v);
						}
						v->m_vecMoveSpeed += CVector(be.impulseMps.x / 50.0f, be.impulseMps.y / 50.0f, be.impulseMps.z / 50.0f);
						v->m_vecTurnSpeed += CVector(0.025f * be.falloff, -0.020f * be.falloff, 0.030f * be.falloff);
					}
				}
			}
			if(CPedPool *pPool = CPools::GetPedPool()){
				for(const auto &kv : bridgedNetToPedRef){
					if(CPed *p = pPool->GetAt(kv.second)){
						const CVector pp = p->GetPosition();
						const BlastEvaluation be = EvaluateBlastFalloff(
							ev.type, blast.position, { pp.x, pp.y, pp.z }, /*isVehicle=*/false, /*isPlayer=*/false);
						if(!be.inRange) continue;
						p->SetMoveSpeed(be.impulseMps.x / 50.0f, be.impulseMps.y / 50.0f, be.impulseMps.z / 50.0f);
						if(!p->DyingOrDead()){
							if(be.damage >= static_cast<uint16_t>(p->m_fHealth))
								p->SetDie(ANIM_STD_KO_SHOT_FACE, 4.0f, 1.0f);
							else
								p->SetFall(1400, ANIM_STD_HIGHIMPACT_FRONT, 1);
						}
					}
				}
			}
		}
	}

	void StepStudioActiveProjectiles(float dtSec, uint32_t nowMs)
	{
		for(auto it = activeStudioProjectiles.begin(); it != activeStudioProjectiles.end(); ){
			StudioActiveProjectile &sp = it->second;
			if(nowMs >= sp.expireMs){
				if(sp.meshObj != nil){
					CWorld::Remove(sp.meshObj);
					delete sp.meshObj;
					sp.meshObj = nil;
				}
				it = activeStudioProjectiles.erase(it);
				continue;
			}
			const Vec3 prevPos = sp.position;
			StepBallisticProjectile(sp.type, sp.position, sp.velocity, dtSec);
			const CVector p0 = ClampToSafeWorldSectorBounds(prevPos);
			CVector p1 = ClampToSafeWorldSectorBounds(sp.position);

			// Bounce grenade smoothly against buildings/ground in Studio's 3D world.
			if(sp.type == NetProjectileType::Grenade){
				CColPoint hit{};
				CEntity *hitEnt = nil;
				if(CWorld::ProcessLineOfSight(p0, p1, hit, hitEnt, true, true, false, true, false, false, false)){
					p1 = hit.point + hit.normal * 0.08f;
					sp.position = { p1.x, p1.y, p1.z };
					const float vn = sp.velocity.x * hit.normal.x + sp.velocity.y * hit.normal.y + sp.velocity.z * hit.normal.z;
					if(vn < 0.0f){
						constexpr float e = 0.50f;
						sp.velocity.x = (sp.velocity.x - (1.0f + e) * vn * hit.normal.x) * 0.85f;
						sp.velocity.y = (sp.velocity.y - (1.0f + e) * vn * hit.normal.y) * 0.85f;
						sp.velocity.z = (sp.velocity.z - (1.0f + e) * vn * hit.normal.z) * 0.85f;
					}
				}
			}

			if(sp.meshObj != nil){
				sp.meshObj->SetPosition(p1);
				const float spd = std::sqrt(sp.velocity.x * sp.velocity.x + sp.velocity.y * sp.velocity.y + sp.velocity.z * sp.velocity.z);
				if(sp.type == NetProjectileType::Rocket && spd > 0.5f){
					CVector fwd(sp.velocity.x / spd, sp.velocity.y / spd, sp.velocity.z / spd);
					CVector up(0.0f, 0.0f, 1.0f);
					if(std::fabs(DotProduct(up, fwd)) > 0.98f) up = CVector(0.0f, 1.0f, 0.0f);
					CVector right = CrossProduct(up, fwd);
					right.Normalise();
					up = CrossProduct(fwd, right);
					up.Normalise();
					sp.meshObj->GetMatrix().GetRight() = right;
					sp.meshObj->GetMatrix().GetForward() = fwd;
					sp.meshObj->GetMatrix().GetUp() = up;
				}
				sp.meshObj->GetMatrix().UpdateRW();
				sp.meshObj->UpdateRwFrame();
				sp.meshObj->RemoveAndAdd();
			}

			if(sp.type == NetProjectileType::Rocket){
				CPointLights::AddLight(CPointLights::LIGHT_POINT,
					p1, CVector(0.0f, 0.0f, 0.0f), 9.0f,
					1.0f, 0.6f, 0.15f, CPointLights::FOG_NONE, false);
				if(nowMs - sp.lastTrailMs >= 20u){
					sp.lastTrailMs = nowMs;
					CParticle::AddParticle(PARTICLE_SMOKE, p1, CVector(0.0f, 0.0f, 0.0f));
					CParticle::AddParticle(PARTICLE_FLAME, p1, CVector(0.0f, 0.0f, 0.0f), nil, 0.22f);
				}
			}else if(sp.type == NetProjectileType::Molotov && nowMs - sp.lastTrailMs >= 35u){
				sp.lastTrailMs = nowMs;
				CParticle::AddParticle(PARTICLE_FLAME, p1 + CVector(0.0f, 0.0f, 0.12f), CVector(0.0f, 0.0f, 0.03f), nil, 0.14f);
			}
			++it;
		}
	}

	void StepStudioActiveFires(uint32_t nowMs)
	{
		for(auto it = activeStudioFires.begin(); it != activeStudioFires.end(); ){
			if(nowMs >= it->endMs){
				it = activeStudioFires.erase(it);
				continue;
			}
			if(nowMs >= it->nextFlameMs){
				it->nextFlameMs = nowMs + 85u;
				CParticle::AddParticle(PARTICLE_CARFLAME, it->position, CVector(0.0f, 0.0f, 0.05f * it->strength), nil, it->strength);
				CParticle::AddParticle(PARTICLE_CARFLAME_SMOKE, it->position, CVector(0.0f, 0.0f, 0.0f), nil, 0.0f);
			}
			CPointLights::AddLight(CPointLights::LIGHT_POINT,
				it->position, CVector(0.0f, 0.0f, 0.0f), 10.0f,
				0.95f, 0.55f, 0.1f, CPointLights::FOG_NONE, false);
			++it;
		}

		// Ground fires damage & panic nearby bridged peds and slowly scorch vehicles parked in flames (every 500 ms).
		if(!activeStudioFires.empty() && serverRunning && server && nowMs - lastStudioFireDamageMs >= 500u){
			lastStudioFireDamageMs = nowMs;
			if(CPedPool *pPool = CPools::GetPedPool()){
				for(const auto &kv : bridgedNetToPedRef){
					CPed *p = pPool->GetAt(kv.second);
					if(p == nil || p->DyingOrDead()) continue;
					const CVector pp = p->GetPosition();
					for(const auto &f : activeStudioFires){
						const float dx = pp.x - f.position.x;
						const float dy = pp.y - f.position.y;
						const float dz = pp.z - f.position.z;
						if(dx * dx + dy * dy <= 1.85f * 1.85f && std::fabs(dz) < 2.2f){
							server->ServerApplyWorldEntityDamage(kv.first, 18u, kWeaponTypeFlamethrower, kServerWorldOwnerId, nowMs);
							p->SetFlee(CVector2D(f.position.x, f.position.y), 5000);
							p->SetMoveState(PEDMOVE_RUN);
							p->SetMoveAnim();
							break;
						}
					}
				}
			}
			if(CVehiclePool *vPool = CPools::GetVehiclePool()){
				for(const auto &kv : bridgedNetToVehRef){
					CVehicle *v = vPool->GetAt(kv.second);
					if(v == nil || v->IsTrain() || v->GetStatus() == STATUS_WRECKED || v->bRenderScorched) continue;
					const CVector vp = v->GetPosition();
					for(const auto &f : activeStudioFires){
						const float dx = vp.x - f.position.x;
						const float dy = vp.y - f.position.y;
						const float dz = vp.z - f.position.z;
						if(dx * dx + dy * dy <= 2.4f * 2.4f && std::fabs(dz) < 2.5f){
							server->ServerApplyWorldEntityDamage(kv.first, 32u, kWeaponTypeFlamethrower, kServerWorldOwnerId, nowMs);
							break;
						}
					}
				}
			}
		}
	}

	void Sync3dWorldProxies(float dtSec)
	{
		if(!serverRunning || !server)
			return;
		const uint32_t renderServerMs = ServerClockMs();
		const SessionManifest &m = server->Manifest();

		// 1. Update traffic & wanted caps in local world.
		const uint8_t activePlayers = static_cast<uint8_t>(std::max<size_t>(1, server->ConnectedPlayerCount()));
		if(m.traffic == TrafficDensityMode::Off){
			QuestTrafficVisibility::SetMultiplayerNoTraffic(true);
			QuestTrafficVisibility::ClearMultiplayerClusterCaps();
			renderSettings.traffic = false;
			renderSettings.pedestrians = false;
		}else{
			QuestTrafficVisibility::SetMultiplayerNoTraffic(false);
			const auto q = ComputeClusterSpawnQuota(server->LowestConnectedTier(), m.traffic, activePlayers);
			QuestTrafficVisibility::SetMultiplayerClusterCaps(true, q.perClientVehicles, q.perClientPeds);
			renderSettings.traffic = true;
			renderSettings.pedestrians = true;
		}
		// Keep native re3 CWanted cap aligned with the lobby manifest.
		const int32 wantedCap = (m.wanted == WantedPolicy::Disabled)
			? 0
			: static_cast<int32>(std::clamp<uint8_t>(m.maxWantedStars, 1u, 6u));
		if(CWanted::MaximumWantedLevel != wantedCap)
			CWanted::SetMaximumWantedLevel(wantedCap);

		// 2. Reconcile synced world entities FIRST (vehicles + seated AI drivers + police / wave enemies).
		const auto &ents = server->Ownership().Entities();
		CVehiclePool *vPool = CPools::GetVehiclePool();
		CPedPool *pPool = CPools::GetPedPool();

		auto destroyProxyDriver = [&](StudioEntityProxy &ep) {
			if(ep.driverPoolRef >= 0 && pPool != nil){
				if(CPed *dp = pPool->GetAt(ep.driverPoolRef)){
					CWorld::Remove(dp);
					delete dp;
				}
			}
			ep.driverPoolRef = -1;
			ep.driverModelId = 0;
			ep.driverLastAnimId = -1;
		};

		for(auto it = entityProxies.begin(); it != entityProxies.end(); ){
			if(ents.find(it->first) == ents.end()){
				destroyProxyDriver(it->second);
				if(it->second.poolRef >= 0){
					if(it->second.kind == NetEntityKind::Vehicle && vPool){
						if(CVehicle *v = vPool->GetAt(it->second.poolRef)){
							CWorld::Remove(v);
							delete v;
						}
					}else if(it->second.kind == NetEntityKind::AmbientPed && pPool){
						if(CPed *p = pPool->GetAt(it->second.poolRef)){
							CWorld::Remove(p);
							delete p;
						}
					}
				}
				it = entityProxies.erase(it);
			}else{
				++it;
			}
		}

		for(const auto &kv : ents){
			const ManagedNetEntity &ent = kv.second;
			if(bridgedNetToVehRef.count(ent.entityId) || bridgedNetToPedRef.count(ent.entityId))
				continue; // Already backed by a live local GTA III entity

			auto pIt = entityProxies.find(ent.entityId);
			if(ent.kind == NetEntityKind::Vehicle && vPool){
				CVehicle *veh = (pIt != entityProxies.end() && pIt->second.poolRef >= 0) ? vPool->GetAt(pIt->second.poolRef) : nil;
				if(veh == nil){
					const uint16_t mid = ent.modelId ? ent.modelId : static_cast<uint16_t>(MI_KURUMA);
					if(!CStreaming::HasModelLoaded(mid)){
						CStreaming::RequestModel(mid, STREAMFLAGS_DONT_REMOVE);
						CStreaming::LoadAllRequestedModels(false);
					}
					if(CStreaming::HasModelLoaded(mid)){
						PrepareVehicleExtrasBeforeSpawn(mid, ent.extra0, ent.extra1);
						CAutomobile *car = new CAutomobile(mid, MISSION_VEHICLE);
						ResetVehicleExtrasAfterSpawn();
						if(car != nil){
							ApplyVehicleVisualAppearance(car, ent.colour1, ent.colour2);
							car->SetPosition(ClampToSafeWorldSectorBounds(ent.position));
							car->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
							car->SetStatus(STATUS_ABANDONED);
							car->m_nDoorLock = CARLOCK_UNLOCKED;
							car->bUsesCollision = true;
							car->m_bSirenOrAlarm = IsLawVehicleModel(mid);
							car->SetMoveSpeed(0.0f, 0.0f, 0.0f);
							car->SetTurnSpeed(0.0f, 0.0f, 0.0f);
							CWorld::Add(car);
							car->RemoveFromMovingList();
							car->SetIsStatic(true);
							entityProxies[ent.entityId] = { NetEntityKind::Vehicle, CPools::GetVehicleRef(car), -1, -1, 0, -1, 0 };
							veh = car;
						}
					}
				}
				if(veh != nil){
					auto &ep = entityProxies[ent.entityId];
					// If a previously player-owned car returned to server ownership (driver disconnected or released
					// lease while moving), transfer it cleanly back into live Studio physics preserving momentum!
					if(ent.ownerPlayerId == kServerWorldOwnerId){
						NetVehicleSnapshot handoffSnap{};
						if(server->GetLatestVehicleSnapshot(ent.entityId, handoffSnap)){
							veh->SetPosition(ClampToSafeWorldSectorBounds(handoffSnap.position));
							VrRemoteBodyIK::Vec3 r{}, f{}, u{};
							VrRemoteBodyIK::QuatToBasis(NormalizeQuat(handoffSnap.orientation), r, f, u);
							veh->GetMatrix().GetRight() = CVector(r.x, r.y, r.z);
							veh->GetMatrix().GetForward() = CVector(f.x, f.y, f.z);
							veh->GetMatrix().GetUp() = CVector(u.x, u.y, u.z);
							veh->SetMoveSpeed(handoffSnap.linearVel.x / 50.0f,
							                  handoffSnap.linearVel.y / 50.0f,
							                  handoffSnap.linearVel.z / 50.0f);
							veh->SetTurnSpeed(handoffSnap.angularVel.x / 50.0f,
							                  handoffSnap.angularVel.y / 50.0f,
							                  handoffSnap.angularVel.z / 50.0f);
							veh->m_fHealth = static_cast<float>(handoffSnap.health);
						}
						if(ep.driverPoolRef >= 0)
							destroyProxyDriver(ep);
						const int32 vRef = ep.poolRef;
						entityProxies.erase(ent.entityId);
						bridgedNetToVehRef[ent.entityId] = vRef;
						bridgedVehRefToNet[vRef] = ent.entityId;
						veh->SetIsStatic(false);
						veh->AddToMovingList();
						veh->SetStatus(ent.destroyed ? STATUS_WRECKED : STATUS_PHYSICS);
						veh->AutoPilot.m_nCruiseSpeed = 0;
						veh->AutoPilot.m_nCarMission = MISSION_NONE;
						veh->AutoPilot.m_nDrivingStyle = DRIVINGSTYLE_STOP_FOR_CARS;
						veh->m_fGasPedal = 0.0f;
						veh->m_fBrakePedal = 0.25f;
						veh->GetMatrix().UpdateRW();
						veh->UpdateRwFrame();
						veh->RemoveAndAdd();
						continue;
					}
					if(!veh->GetIsStatic() || veh->m_movingListNode != nil){
						veh->RemoveFromMovingList();
						veh->SetIsStatic(true);
					}
					veh->bUsesCollision = true;
					NetVehicleSnapshot vs{};
					const bool playerDriven = (ent.seatOccupants[0] != kInvalidPlayerId);
					const uint32_t vehInterpMs = playerDriven
						? 55u
						: ((ent.tier == OwnershipTier::PromotedActive)
							? 75u
							: VehicleSnapshotBuffer::kDefaultInterpDelayMs);
					const bool hasSnap = server->SampleVehicleSnapshot(ent.entityId, renderServerMs, vs, vehInterpMs);
					if(hasSnap){
						veh->SetPosition(ClampToSafeWorldSectorBounds(vs.position));
						VrRemoteBodyIK::Vec3 r{}, f{}, u{};
						const Quat q = NormalizeQuat(vs.orientation);
						VrRemoteBodyIK::QuatToBasis(q, r, f, u);
						veh->GetMatrix().GetRight() = CVector(r.x, r.y, r.z);
						veh->GetMatrix().GetForward() = CVector(f.x, f.y, f.z);
						veh->GetMatrix().GetUp() = CVector(u.x, u.y, u.z);
						veh->SetMoveSpeed(vs.linearVel.x / 50.0f, vs.linearVel.y / 50.0f, vs.linearVel.z / 50.0f);
						veh->SetTurnSpeed(vs.angularVel.x / 50.0f, vs.angularVel.y / 50.0f, vs.angularVel.z / 50.0f);
						veh->m_fHealth = static_cast<float>(vs.health);
						veh->m_bSirenOrAlarm = vs.SirenOn() || IsLawVehicleModel(veh->GetModelIndex());
						veh->bLightsOn = vs.LightsOn() ? 1 : 0;
						veh->bEngineOn = vs.EngineOn() ? 1 : 0;
						veh->m_nCarHornTimer = vs.HornOn() ? 2 : 0;
						AdvanceRemoteVehicleWheelVisuals(veh, vs, dtSec);
						if(vs.Braking())
							veh->m_fBrakePedal = 1.0f;
						ApplyVehicleDamageMask(veh, vs.damageMask, ep.appliedDamageMask);
					}else{
						veh->SetPosition(ClampToSafeWorldSectorBounds(ent.position));
						veh->SetMoveSpeed(0.0f, 0.0f, 0.0f);
						veh->SetTurnSpeed(0.0f, 0.0f, 0.0f);
					}
					if(ent.destroyed || (hasSnap && vs.health == 0))
						ApplyStudioVehicleWreckedVisuals(veh);
					veh->GetMatrix().UpdateRW();
					veh->UpdateRwFrame();
					veh->RemoveAndAdd();

					// Materialize visible seated AI driver inside proxy vehicles (e.g. authoritative police cruisers).
					const uint16_t wantDriverModel = (hasSnap && !ent.destroyed && ent.seatOccupants[0] == kInvalidPlayerId && !veh->bIsBus)
						? vs.DriverModelId()
						: 0u;
					if(wantDriverModel == 0u){
						if(ep.driverPoolRef >= 0)
							destroyProxyDriver(ep);
					}else if(pPool != nil){
						CPed *drv = (ep.driverPoolRef >= 0) ? pPool->GetAt(ep.driverPoolRef) : nil;
						if(drv != nil && ep.driverModelId != wantDriverModel){
							destroyProxyDriver(ep);
							drv = nil;
						}
						if(drv == nil){
							drv = SpawnSeatedVehicleDriverProxy(wantDriverModel, veh->GetPosition());
							if(drv != nil){
								ep.driverPoolRef = CPools::GetPedRef(drv);
								ep.driverModelId = wantDriverModel;
								ep.driverLastAnimId = -1;
							}
						}
						if(drv != nil){
							PositionPedInVehicleSeat(drv, veh, 0u, ep.driverLastAnimId, dtSec, !vs.DriverDead());
						}
					}
				}
			}else if(ent.kind == NetEntityKind::AmbientPed && pPool){
				CPed *ped = (pIt != entityProxies.end() && pIt->second.poolRef >= 0) ? pPool->GetAt(pIt->second.poolRef) : nil;
				if(ped == nil){
					const int32 mid = ent.modelId ? static_cast<int32>(ent.modelId) : MI_MALE01;
					if(!CStreaming::HasModelLoaded(mid)){
						CStreaming::RequestModel(mid, STREAMFLAGS_DONT_REMOVE);
						CStreaming::LoadAllRequestedModels(false);
					}
					if(CStreaming::HasModelLoaded(mid)){
						CCivilianPed *cp = new CCivilianPed(PEDTYPE_CIVMALE, mid);
						if(cp != nil){
							cp->SetPosition(ClampToSafeWorldSectorBounds(ent.position));
							cp->SetObjective(OBJECTIVE_NONE);
							cp->SetIdle();
							cp->CharCreatedBy = MISSION_CHAR;
							cp->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
							cp->bBulletProof = true;
							cp->bFireProof = true;
							cp->bCollisionProof = true;
							cp->bMeleeProof = true;
							cp->bExplosionProof = true;
							cp->bUsesCollision = false;
							cp->SetMoveSpeed(0.0f, 0.0f, 0.0f);
							cp->SetTurnSpeed(0.0f, 0.0f, 0.0f);
							CWorld::Add(cp);
							cp->RemoveFromMovingList();
							cp->SetIsStatic(true);
							entityProxies[ent.entityId] = { NetEntityKind::AmbientPed, CPools::GetPedRef(cp), -1, -1, 0, -1 };
							ped = cp;
						}
					}
				}
				if(ped != nil){
					auto &ep = entityProxies[ent.entityId];
					if(!ped->GetIsStatic() || ped->m_movingListNode != nil){
						ped->RemoveFromMovingList();
						ped->SetIsStatic(true);
					}
					float spd = 0.0f;
					bool alive = !ent.destroyed;
					uint8_t animSt = 0;
					bool appliedAnimStack = false;
					NetAmbientPedSnapshot ps{};
					if(server->SampleAmbientPedSnapshot(ent.entityId, renderServerMs, ps)){
						ped->SetPosition(ClampToSafeWorldSectorBounds(ps.position));
						ped->SetHeading(ps.headingRad);
						spd = std::hypot(ps.velocity.x, ps.velocity.y);
						alive = alive && (ps.health > 0);
						animSt = ps.animState;
						appliedAnimStack = anim_sync::ApplyReplicatedPedAnimStack(ped, ps, ep.lastAnimId, dtSec);
					}else{
						ped->SetPosition(ClampToSafeWorldSectorBounds(ent.position));
					}
					if(!appliedAnimStack)
						UpdatePedLocomotionAnim(ped, ep.lastAnimId, spd, alive, spd >= 5.6f, dtSec, false, 0, false, animSt);
					ped->SetMoveSpeed(0.0f, 0.0f, 0.0f);
					ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
					ped->GetMatrix().UpdateRW();
					ped->UpdateRwFrame();
					ped->RemoveAndAdd();
				}
			}
		}

		// 3. Reconcile player avatar proxies (Claude model 0 + held weapons + seated/on-foot + full 6DoF VrBodyIK).
		auto findVehicleByNetId = [&](uint16_t netVehId) -> CVehicle * {
			if(vPool == nil || netVehId == kInvalidEntityId)
				return nil;
			auto epIt = entityProxies.find(netVehId);
			if(epIt != entityProxies.end() && epIt->second.kind == NetEntityKind::Vehicle && epIt->second.poolRef >= 0)
				return vPool->GetAt(epIt->second.poolRef);
			auto brIt = bridgedNetToVehRef.find(netVehId);
			if(brIt != bridgedNetToVehRef.end() && brIt->second >= 0)
				return vPool->GetAt(brIt->second);
			return nil;
		};

		std::unordered_set<uint8_t> livePlayers;
		for(const auto &row : server->GetScoreboard()){
			NetVrRigSnapshot rig{};
			if(!server->SamplePlayerRig(row.playerId, renderServerMs, rig))
				continue;
			livePlayers.insert(row.playerId);
			auto &proxy = avatarProxies[row.playerId];
			proxy.lastRig = rig;
			if(proxy.ped != nil && (proxy.ped->DyingOrDead() || proxy.ped->m_rwObject == nil || proxy.ped->GetClump() == nil)){
				ClearProxyLeftWeapon(proxy.ped, proxy.leftWeaponAtomic, proxy.equippedLeftWeaponType);
				VrBodyIK::UnregisterRemoteRig(proxy.ped);
				CWorld::Remove(proxy.ped);
				delete proxy.ped;
				proxy.ped = nil;
				proxy.lastAnimId = -1;
				proxy.equippedWeaponType = WEAPONTYPE_UNARMED;
			}
			if(proxy.ped == nil){
				proxy.ped = SpawnClaudeAvatarProxy(rig.rootPos);
				proxy.lastAnimId = -1;
				proxy.equippedWeaponType = WEAPONTYPE_UNARMED;
				proxy.equippedLeftWeaponType = WEAPONTYPE_UNARMED;
				proxy.leftWeaponAtomic = nil;
			}
			if(proxy.ped != nil){
				const bool alive = (rig.postureFlags & VR_POSTURE_ALIVE) != 0;
				const auto bodyMode = static_cast<NetPlayerBodyAnimMode>(rig.weaponAimMode);
				const bool carTransition =
					bodyMode == NetPlayerBodyAnimMode::EnteringCar ||
					bodyMode == NetPlayerBodyAnimMode::ExitingCar ||
					bodyMode == NetPlayerBodyAnimMode::Carjacking;
				const bool fullBodyOverride = !alive ||
					bodyMode == NetPlayerBodyAnimMode::Knockdown ||
					bodyMode == NetPlayerBodyAnimMode::GetUp ||
					bodyMode == NetPlayerBodyAnimMode::Dead ||
					carTransition;
				uint8_t explicitAnim = 0;
				if(!alive || bodyMode == NetPlayerBodyAnimMode::Dead)
					explicitAnim = static_cast<uint8_t>(NetPedAnimState::Dead);
				else if(bodyMode == NetPlayerBodyAnimMode::Knockdown)
					explicitAnim = static_cast<uint8_t>(NetPedAnimState::Knockdown);
				else if(bodyMode == NetPlayerBodyAnimMode::GetUp)
					explicitAnim = static_cast<uint8_t>(NetPedAnimState::GetUp);
				else if(bodyMode == NetPlayerBodyAnimMode::EnteringCar)
					explicitAnim = static_cast<uint8_t>(NetPedAnimState::EnteringCar);
				else if(bodyMode == NetPlayerBodyAnimMode::ExitingCar)
					explicitAnim = static_cast<uint8_t>(NetPedAnimState::ExitingCar);
				else if(bodyMode == NetPlayerBodyAnimMode::Carjacking)
					explicitAnim = static_cast<uint8_t>(NetPedAnimState::Carjacking);

				SyncProxyHeldWeapon(proxy.ped, proxy.equippedWeaponType,
					proxy.equippedLeftWeaponType, proxy.leftWeaponAtomic, rig);
				proxy.ped->m_fHealth = 100.0f;
				proxy.ped->bRespondsToThreats = false;

				CVehicle *transitionVeh = (carTransition && rig.vehicleNetId != kInvalidEntityId)
					? findVehicleByNetId(rig.vehicleNetId)
					: nil;
				if(transitionVeh != nil && transitionVeh->IsCar()){
					if(rig.vehicleSeat >= 1u && rig.vehicleSeat <= 3u){
						OpenStudioVehicleDoorForSeat(transitionVeh, rig.vehicleSeat, 1.0f);
					}else{
						const uint8_t aid = rig.bodyAnim.animId;
						const bool rhsDoor =
							aid == static_cast<uint8_t>(ANIM_STD_CAR_OPEN_DOOR_RHS) ||
							aid == static_cast<uint8_t>(ANIM_STD_CAR_GET_IN_RHS) ||
							aid == static_cast<uint8_t>(ANIM_STD_CAR_GET_IN_LO_RHS) ||
							aid == static_cast<uint8_t>(ANIM_STD_GETOUT_RHS) ||
							aid == static_cast<uint8_t>(ANIM_STD_GETOUT_LO_RHS) ||
							aid == static_cast<uint8_t>(ANIM_STD_CAR_PULL_OUT_PED_RHS) ||
							aid == static_cast<uint8_t>(ANIM_STD_CAR_PULL_OUT_PED_LO_RHS);
						static_cast<CAutomobile *>(transitionVeh)->OpenDoor(
							rhsDoor ? CAR_DOOR_RF : CAR_DOOR_LF,
							rhsDoor ? DOOR_FRONT_RIGHT : DOOR_FRONT_LEFT,
							1.0f);
					}
				}

				CVehicle *seatVeh = (rig.inVehicle && !carTransition) ? findVehicleByNetId(rig.vehicleNetId) : nil;
				if(rig.inVehicle && !carTransition && seatVeh == nil && vPool != nil){
					// Fallback: locate a vehicle whose seat or ownership belongs to this player so they stay locked to the seat.
					for(const auto &ekv : server->Ownership().Entities()){
						const ManagedNetEntity &me = ekv.second;
						if(me.kind != NetEntityKind::Vehicle) continue;
						bool seated = (me.ownerPlayerId == row.playerId);
						for(uint8_t s = 0; s < 4 && !seated; ++s)
							if(me.seatOccupants[s] == row.playerId) seated = true;
						if(seated){
							seatVeh = findVehicleByNetId(me.entityId);
							if(seatVeh != nil) break;
						}
					}
				}

				NetVrRigSnapshot ikRig = rig;
				if(seatVeh != nil){
					proxy.ped->bInVehicle = true;
					proxy.ped->m_pMyVehicle = seatVeh;
					proxy.ped->bUsesCollision = false;
					if(!proxy.ped->GetIsStatic() || proxy.ped->m_movingListNode != nil){
						proxy.ped->RemoveFromMovingList();
						proxy.ped->SetIsStatic(true);
					}
					PositionPedInVehicleSeat(proxy.ped, seatVeh, rig.vehicleSeat, proxy.lastAnimId, dtSec, alive, &rig.bodyAnim);
					const CVector sp = proxy.ped->GetPosition();
					ikRig.rootPos = { sp.x, sp.y, sp.z };
					ikRig.bodyYawRad = proxy.ped->m_fRotationCur;
					ikRig.inVehicle = true;
				}else{
					proxy.ped->bInVehicle = false;
					proxy.ped->m_pMyVehicle = nil;
					proxy.ped->bUsesCollision = alive && !fullBodyOverride && !rig.inVehicle;
					proxy.ped->bIsInTheAir = false;
					if(proxy.ped->m_nPedState != PED_IDLE){
						proxy.ped->SetObjective(OBJECTIVE_NONE);
						proxy.ped->SetIdle();
					}
					if(!proxy.ped->GetIsStatic() || proxy.ped->m_movingListNode != nil){
						proxy.ped->RemoveFromMovingList();
						proxy.ped->SetIsStatic(true);
					}
					proxy.ped->SetPosition(ClampToSafeWorldSectorBounds(rig.rootPos));
					proxy.ped->SetMoveSpeed(rig.velocity.x / 50.0f, rig.velocity.y / 50.0f, rig.velocity.z / 50.0f);
					proxy.ped->SetTurnSpeed(0.0f, 0.0f, 0.0f);
					proxy.ped->m_fRotationCur = rig.bodyYawRad;
					proxy.ped->m_fRotationDest = rig.bodyYawRad;
					proxy.ped->SetHeading(rig.bodyYawRad);
					proxy.ped->bIsDucking = rig.crouchFraction > 0.45f;
					const bool isJumpOrFallAnim = rig.bodyAnim.Valid() &&
						rig.bodyAnim.animId >= static_cast<uint8_t>(ANIM_STD_JUMP_LAUNCH) &&
						rig.bodyAnim.animId <= static_cast<uint8_t>(ANIM_STD_FALL_COLLAPSE);
					if((fullBodyOverride || isJumpOrFallAnim) && rig.bodyAnim.Valid() &&
					   anim_sync::ApplyReplicatedPlayerBodyAnim(proxy.ped, rig.bodyAnim, proxy.lastAnimId, dtSec)){
						// Replicated exact directional death/knockdown/getup/car-entry/jump animation.
					}else{
						UpdatePedLocomotionAnim(
							proxy.ped, proxy.lastAnimId,
							std::hypot(rig.velocity.x, rig.velocity.y),
							alive, (rig.postureFlags & VR_POSTURE_SPRINTING) != 0, dtSec,
							rig.inVehicle && !carTransition, rig.vehicleSeat,
							transitionVeh != nil ? transitionVeh->bLowVehicle : false, explicitAnim);
					}
					proxy.ped->GetMatrix().UpdateRW();
					proxy.ped->UpdateRwFrame();
					proxy.ped->RemoveAndAdd();
				}
				const bool nowInVeh = (seatVeh != nil);
				const uint16_t curVehId = nowInVeh ? rig.vehicleNetId : kInvalidEntityId;
				if(nowInVeh && (!proxy.prevInVehicle || proxy.prevVehicleSeat != rig.vehicleSeat)){
					if(rig.vehicleSeat >= 1u){
						proxy.doorSwingVehId = curVehId;
						proxy.doorSwingSeat = rig.vehicleSeat;
						proxy.doorSwingUntilMs = renderServerMs + 650u;
					}
				}else if(!nowInVeh && proxy.prevInVehicle && proxy.prevVehicleNetId != kInvalidEntityId && proxy.prevVehicleSeat >= 1u){
					proxy.doorSwingVehId = proxy.prevVehicleNetId;
					proxy.doorSwingSeat = proxy.prevVehicleSeat;
					proxy.doorSwingUntilMs = renderServerMs + 650u;
				}
				proxy.prevInVehicle = nowInVeh;
				proxy.prevVehicleSeat = nowInVeh ? rig.vehicleSeat : 7u;
				proxy.prevVehicleNetId = curVehId;
				if(proxy.doorSwingUntilMs != 0u){
					CVehicle *swingVeh = findVehicleByNetId(proxy.doorSwingVehId);
					if(swingVeh != nil && renderServerMs < proxy.doorSwingUntilMs){
						OpenStudioVehicleDoorForSeat(swingVeh, proxy.doorSwingSeat, 1.0f);
					}else{
						if(swingVeh != nil)
							OpenStudioVehicleDoorForSeat(swingVeh, proxy.doorSwingSeat, 0.0f);
						proxy.doorSwingUntilMs = 0u;
					}
				}
				if(alive && !fullBodyOverride)
					VrBodyIK::RegisterRemoteRig(proxy.ped, VrRemoteBodyIK::BuildRemoteVrRigInput(ikRig));
				else
					VrBodyIK::UnregisterRemoteRig(proxy.ped);
			}
		}
		for(auto it = avatarProxies.begin(); it != avatarProxies.end(); ){
			if(!livePlayers.count(it->first)){
				if(it->second.ped != nil && it->second.ped->IsPlayer())
					WorldSession::DetachPlayerPedWanted(static_cast<CPlayerPed *>(it->second.ped));
				ClearProxyLeftWeapon(it->second.ped, it->second.leftWeaponAtomic, it->second.equippedLeftWeaponType);
				if(it->second.ped != nil){
					VrBodyIK::UnregisterRemoteRig(it->second.ped);
					CWorld::Remove(it->second.ped);
					delete it->second.ped;
				}
				it = avatarProxies.erase(it);
			}else{
				++it;
			}
		}

		// Publish all live server-side CPlayerPed proxies to WorldSession so native re3 AI
		// (CCopPed, CCarAI, CHeli, CRoadBlocks, CEmergencyPed, CPedAI) targets the nearest/wanted player!
		std::vector<WorldSession::ServerFocusTarget> focusList;
		focusList.reserve(avatarProxies.size());
		for(const auto &kv : avatarProxies){
			if(kv.second.ped == nil || !kv.second.ped->IsPlayer()) continue;
			CPlayerPed *pp = static_cast<CPlayerPed *>(kv.second.ped);
			const uint8_t pStars = (m.wanted == WantedPolicy::Disabled) ? 0u : server->GetPlayerWantedStars(kv.first);
			if(pp->m_pWanted != nil && pp->m_pWanted->GetWantedLevel() != static_cast<int32>(pStars))
				pp->m_pWanted->SetWantedLevel(static_cast<int32>(pStars));
			WorldSession::ServerFocusTarget ft{};
			ft.ped = pp;
			ft.vehicle = pp->bInVehicle ? pp->m_pMyVehicle : nullptr;
			ft.playerId = kv.first;
			ft.wantedStars = pStars;
			ft.alive = (kv.second.lastRig.postureFlags & VR_POSTURE_ALIVE) != 0;
			focusList.push_back(ft);
		}
		WorldSession::SetServerFocusTargets(focusList.data(), focusList.size());

		// 4. Render remote weapon fire VFX (muzzle flash, tracers, sparks) & 3D gunshot SFX.
		WeaponFireNotification fireEv{};
		while(server->PopServerWeaponFireEvent(fireEv)){
			CPed *shooterPed = nil;
			auto aIt = avatarProxies.find(fireEv.shooterPlayerId);
			if(aIt != avatarProxies.end())
				shooterPed = aIt->second.ped;
			PlayRemoteWeaponFireEffects(shooterPed, fireEv);
		}

		// 5. Render incoming remote world effects & live projectiles (grenades, molotovs, rockets, fires, destructible props).
		WorldEffectNotification fxEv{};
		while(server->PopServerWorldEffectEvent(fxEv))
			ApplyStudioWorldEffect(fxEv, renderServerMs);
		NetProjectileEvent projEv{};
		while(server->PopServerProjectileEvent(projEv))
			ApplyStudioProjectileEvent(projEv, renderServerMs);
		StepStudioActiveProjectiles(dtSec, renderServerMs);
		StepStudioActiveFires(renderServerMs);
	}

	SimulatedHmdCamera ResolveViewportCamera(const ViewportCameraConfig &cfg, int &hiddenPidOut) const
	{
		hiddenPidOut = -1;
		if(cfg.mode == ViewportCamMode::FreeFlycam || !serverRunning || !server)
			return FromRenderDebugCam(flycam);

		NetVrRigSnapshot rig{};
		if(!server->SamplePlayerRig(static_cast<uint8_t>(cfg.targetPlayerId), ServerClockMs(), rig))
			return FromRenderDebugCam(flycam);

		if(cfg.mode == ViewportCamMode::HeadsetPov){
			hiddenPidOut = cfg.targetPlayerId;
			return ComputeSimulatedHeadsetCamera(rig, hmdFovDeg);
		}

		// Orbit third-person follow camera behind and slightly above the player.
		const float backYaw = rig.bodyYawRad;
		const float fx = -std::sin(backYaw);
		const float fy = std::cos(backYaw);
		SimulatedHmdCamera orbit{};
		orbit.eyePos = {
			rig.rootPos.x - fx * 4.2f,
			rig.rootPos.y - fy * 4.2f,
			rig.rootPos.z + 2.35f
		};
		orbit.worldRot = sim_math::YawPitchQuat(backYaw, -0.22f);
		sim_math::QuatToBasis(orbit.worldRot, orbit.right, orbit.forward, orbit.up);
		orbit.horizontalFovDeg = 85.0f;
		return orbit;
	}

	void HandleInput(double dt, uint32_t nowMs)
	{
		const auto &in = Desktop::Input();
		const auto &o = Desktop::Settings();
		auto &io = ImGui::GetIO();

		// Toggle Puppet capture with Tab or F3 when a Puppet is spawned.
		const bool tabDown = in.keys[Desktop::Key_Tab];
		const bool f3Down = in.keys[Desktop::Key_F3];
		if((tabDown && !prevTabDown) || (f3Down && !prevF3Down)){
			if(FindPuppet() != nullptr && !io.WantTextInput)
				puppetCaptured = !puppetCaptured;
		}
		prevTabDown = tabDown;
		prevF3Down = f3Down;

		if(FindPuppet() == nullptr || !in.focused)
			puppetCaptured = false;

		if(puppetCaptured){
			Desktop::SetToolCameraCapture(true);
		}else{
			const bool flyCap = flyCapture.Update(
				in.focused, o.keyboard, in.buttons[1],
				ImGui::IsAnyWindowHovered() || io.WantCaptureMouse, false);
			Desktop::SetToolCameraCapture(flyCap);
			if(flyCap && showWorld){
				if(in.deltaX != 0.0f || in.deltaY != 0.0f){
					flyYaw -= in.deltaX * 0.18 * (kPi / 180.0);
					flyPitch = std::clamp(flyPitch - in.deltaY * 0.18 * (kPi / 180.0), -1.52, 1.52);
					const Quat q = sim_math::YawPitchQuat(float(flyYaw), float(flyPitch));
					flycam.rotation = { q.x, q.y, q.z, q.w };
				}
				auto k = [&](unsigned key) { return in.keys[key] ? 1.0 : 0.0; };
				const double fwd = k('W') - k('S');
				const double rgt = k('D') - k('A');
				const double up = k('E') - k('Q');
				const double spd = dt * 28.0 * (in.keys[Desktop::Key_Shift] ? 3.5 : 1.0) * (in.keys[Desktop::Key_Control] ? 0.25 : 1.0);
				Vec3 rv{}, fv{}, uv{};
				sim_math::QuatToBasis({ float(flycam.rotation[0]), float(flycam.rotation[1]), float(flycam.rotation[2]), float(flycam.rotation[3]) }, rv, fv, uv);
				const double len = std::max(1.0, std::sqrt(fwd * fwd + rgt * rgt + up * up));
				flycam.position[0] += spd / len * (fwd * fv.x + rgt * rv.x);
				flycam.position[1] += spd / len * (fwd * fv.y + rgt * rv.y);
				flycam.position[2] += spd / len * (fwd * fv.z + rgt * rv.z + up);
			}
		}

		// Step virtual VR peers (Puppet + Sim-VR Bots).
		VrPuppetInputs puppetIn{};
		if(VirtualVrPeerInstance *pup = FindPuppet()){
			if(followPuppetPovPending && pup->Client() &&
			   pup->Client()->GetState() == NetClientSession::State::Connected &&
			   pup->Client()->LocalPlayerId() != kInvalidPlayerId){
				leftCam.mode = ViewportCamMode::HeadsetPov;
				leftCam.targetPlayerId = pup->Client()->LocalPlayerId();
				followPuppetPovPending = false;
			}
			if(opts.multiIslandTest && !multiIslandPuppetPlaced && pup->Client() &&
			   pup->Client()->GetState() == NetClientSession::State::Connected){
				// Place Virtual VR Puppet on Staunton Island (Bedford Point / Belleville street)
				// while autonomous Sim-VR Bot(s) stay on Portland to verify simultaneous multi-island streaming.
				Vec3 stauntonSpot{ 115.0f, -912.0f, 26.0f };
				float gz = stauntonSpot.z;
				if(StudioProbeGround(stauntonSpot.x, stauntonSpot.y, stauntonSpot.z + 4.0f, gz, nullptr))
					stauntonSpot.z = gz + 1.05f;
				pup->Puppet().SetPosition(stauntonSpot);
				multiIslandPuppetPlaced = true;
			}
			if(opts.puppetSelfTest && pup->Client() &&
			   pup->Client()->GetState() == NetClientSession::State::Connected){
				if(leftCam.mode != ViewportCamMode::HeadsetPov){
					leftCam.mode = ViewportCamMode::HeadsetPov;
					leftCam.targetPlayerId = pup->Client()->LocalPlayerId();
				}
				// Scripted full-lifecycle Virtual VR Puppet stress sequence across 5+ seconds:
				// 0..1s walk+sprint+look -> 1s spawn & drive car + 2 wanted stars -> 3.2s leave car + shoot + ping -> 4.0s re-enter car + clear wanted.
				puppetIn.moveForward = 1.0f;
				puppetIn.sprint = true;
				puppetIn.yawDeltaRad = std::sin(float(nowMs) * 0.002f) * 0.025f;
				puppetIn.pitchDeltaRad = std::cos(float(nowMs) * 0.003f) * 0.008f;
				if(puppetTestStage == 0 && nowMs >= 1000u){
					puppetTestStage = 1;
					pup->RequestSpawnDriverVehicle(MI_KURUMA);
					// Milestone #8: escalate to 4* (SWAT Enforcer, roadblocks, Police Helicopter)
					pup->Client()->ReportLocalWantedLevel(4);
				}else if(puppetTestStage == 1 && nowMs >= 3200u){
					puppetTestStage = 2;
					if(pup->Client()->LocalVehicleId() != kInvalidEntityId)
						pup->Client()->RequestLeaveVehicleSeat(pup->Client()->LocalVehicleId());
					// Milestone #8: escalate to 6* (Army Rhino + Barracks + M16) and shoot the Police Helicopter
					pup->Client()->ReportLocalWantedLevel(6);
					if(pup->Client()->HasPoliceHeliState() && pup->Client()->CurrentPoliceHeliState().IsActive())
						pup->Client()->SendPoliceHeliDamage(pup->Client()->CurrentPoliceHeliState().heliId, 600u, kWeaponM16);
					puppetIn.aimHeld = true;
					puppetIn.firePressed = true;
					puppetIn.fireHeld = true;
					// Exercise Milestone 2 ped reactions (kill, melee stagger, gunshot panic, vehicle bump knockdown).
					const Vec3 pupPos = pup->Puppet().Position();
					int pedActionIdx = 0;
					for(const auto &kv : bridgedNetToPedRef){
						if(pedActionIdx == 0){
							pup->Client()->SendWorldEntityDamage(kv.first, 250u, pup->Puppet().WeaponType());
						}else if(pedActionIdx == 1){
							pup->Client()->SendWorldEntityDamage(kv.first, 20u, 0u);
							pup->Client()->SendEntityInteraction(kv.first, EntityInteractionKind::MeleeHit, pupPos, { 1.0f, 0.0f, 0.0f }, 20.0f);
						}else if(pedActionIdx == 2){
							pup->Client()->SendEntityInteraction(kv.first, EntityInteractionKind::GunshotPanic, pupPos, { 0.0f, 1.0f, 0.0f }, 1.0f);
						}else if(pedActionIdx == 3){
							pup->Client()->SendEntityInteraction(kv.first, EntityInteractionKind::VehicleBump, pupPos, { 0.0f, 1.0f, 0.0f }, 5.5f);
						}else{
							break;
						}
						++pedActionIdx;
					}
					const SimulatedHmdCamera hmd = ComputeSimulatedHeadsetCamera(pup->Puppet().LastSnapshot(), hmdFovDeg);
					pup->Client()->SendPing3d({
						hmd.eyePos.x + hmd.forward.x * 15.0f,
						hmd.eyePos.y + hmd.forward.y * 15.0f,
						hmd.eyePos.z + hmd.forward.z * 15.0f
					}, 0);
					// Exercise Milestone 3 world effects & Milestone 6 live projectiles (Grenade, Molotov, RPG) + Flamethrower stream!
					NetProjectileEvent gLaunch{};
					gLaunch.op = NetProjectileOp::Launch;
					gLaunch.type = NetProjectileType::Grenade;
					gLaunch.clientSeq = 1u;
					gLaunch.fuseRemainingMs = 700u;
					gLaunch.position = { hmd.eyePos.x + hmd.forward.x * 1.2f, hmd.eyePos.y + hmd.forward.y * 1.2f, pupPos.z + 0.5f };
					gLaunch.velocity = { hmd.forward.x * 14.0f, hmd.forward.y * 14.0f, 6.5f };
					pup->Client()->SendProjectileEvent(gLaunch);

					NetProjectileEvent mLaunch{};
					mLaunch.op = NetProjectileOp::Launch;
					mLaunch.type = NetProjectileType::Molotov;
					mLaunch.clientSeq = 2u;
					mLaunch.fuseRemainingMs = 600u;
					mLaunch.position = { hmd.eyePos.x + hmd.forward.x * 1.2f, hmd.eyePos.y + hmd.forward.y * 1.2f, pupPos.z + 0.5f };
					mLaunch.velocity = { hmd.forward.x * 11.0f, hmd.forward.y * 11.0f, 5.0f };
					pup->Client()->SendProjectileEvent(mLaunch);

					NetProjectileEvent rLaunch{};
					rLaunch.op = NetProjectileOp::Launch;
					rLaunch.type = NetProjectileType::Rocket;
					rLaunch.clientSeq = 3u;
					rLaunch.fuseRemainingMs = 500u;
					rLaunch.position = { hmd.eyePos.x + hmd.forward.x * 1.5f, hmd.eyePos.y + hmd.forward.y * 1.5f, pupPos.z + 0.6f };
					rLaunch.velocity = { hmd.forward.x * 55.0f, hmd.forward.y * 55.0f, 0.0f };
					pup->Client()->SendProjectileEvent(rLaunch);

					pup->Client()->SendWeaponFire(
						kWeaponTypeFlamethrower, 1u,
						{ hmd.eyePos.x + hmd.forward.x * 0.8f, hmd.eyePos.y + hmd.forward.y * 0.8f, pupPos.z + 0.4f },
						hmd.forward,
						{ hmd.eyePos.x + hmd.forward.x * 5.0f, hmd.eyePos.y + hmd.forward.y * 5.0f, pupPos.z - 0.6f },
						true, nowMs, 0u, WEAPON_HIT_WORLD, kInvalidEntityId);
				}else if(puppetTestStage == 2 && nowMs >= 6200u){
					puppetTestStage = 3;
					if(pup->Client()->HasPoliceHeliState() && pup->Client()->CurrentPoliceHeliState().IsActive())
						pup->Client()->SendPoliceHeliDamage(pup->Client()->CurrentPoliceHeliState().heliId, 500u, kWeaponM16);
					const SimulatedHmdCamera hmd = ComputeSimulatedHeadsetCamera(pup->Puppet().LastSnapshot(), hmdFovDeg);
					const Vec3 pupPos = pup->Puppet().Position();
					for(uint16_t seq = 1u; seq <= 3u; ++seq){
						NetProjectileEvent det{};
						det.op = NetProjectileOp::Detonate;
						det.type = (seq == 1u) ? NetProjectileType::Grenade
							: ((seq == 2u) ? NetProjectileType::Molotov : NetProjectileType::Rocket);
						det.clientSeq = seq;
						det.position = {
							hmd.eyePos.x + hmd.forward.x * (8.0f + float(seq) * 3.0f),
							hmd.eyePos.y + hmd.forward.y * (8.0f + float(seq) * 3.0f),
							pupPos.z
						};
						pup->Client()->SendProjectileEvent(det);
					}
					// Exercise hijacking a server-bridged ambient traffic car (ejecting its AI driver into a synced fleeing ped).
					uint16_t hijackTarget = kInvalidEntityId;
					for(const auto &kv : bridgedNetToVehRef){
						hijackTarget = kv.first;
						break;
					}
					if(hijackTarget != kInvalidEntityId)
						pup->Client()->RequestVehicleSeat(hijackTarget, 0);
					else
						pup->RequestSpawnDriverVehicle(MI_KURUMA);
					pup->Client()->ReportLocalWantedLevel(0);
				}
			}else if(puppetCaptured && !io.WantTextInput){
				puppetIn.moveForward = (in.keys['W'] ? 1.0f : 0.0f) - (in.keys['S'] ? 1.0f : 0.0f);
				puppetIn.moveRight = (in.keys['D'] ? 1.0f : 0.0f) - (in.keys['A'] ? 1.0f : 0.0f);
				puppetIn.sprint = in.keys[Desktop::Key_Shift];
				puppetIn.crouch = in.keys['C'];
				puppetIn.aimHeld = in.buttons[1];
				puppetIn.fireHeld = in.buttons[0];
				puppetIn.firePressed = in.buttons[0] && !prevLmbDown;
				if(wasPuppetCaptured){
					const float clampedDx = std::isfinite(in.deltaX) ? std::clamp(in.deltaX, -240.0f, 240.0f) : 0.0f;
					const float clampedDy = std::isfinite(in.deltaY) ? std::clamp(in.deltaY, -240.0f, 240.0f) : 0.0f;
					puppetIn.yawDeltaRad = -clampedDx * 0.0028f;
					puppetIn.pitchDeltaRad = -clampedDy * 0.0028f;
				}

				if(in.keys['R'] && !prevRKeyDown) pup->Puppet().CycleWeapon(1);
				if(in.keys['F'] && !prevFKeyDown){
					if(pup->Client() && pup->Client()->LocalVehicleId() != kInvalidEntityId)
						pup->Client()->RequestLeaveVehicleSeat(pup->Client()->LocalVehicleId());
					else
						pup->RequestSpawnDriverVehicle(MI_KURUMA);
				}
				if(in.keys['G'] && !prevGKeyDown && pup->Client()){
					// Claim right-side VR shotgun passenger seat in the nearest synced vehicle!
					uint16_t nearestVeh = kInvalidEntityId;
					float bestDistSq = 25.0f * 25.0f;
					const Vec3 pp = pup->Puppet().Position();
					for(const auto &kv : pup->Client()->KnownEntities()){
						if(kv.second.kind != NetEntityKind::Vehicle) continue;
						const float dx = kv.second.position.x - pp.x;
						const float dy = kv.second.position.y - pp.y;
						if(dx * dx + dy * dy < bestDistSq){
							bestDistSq = dx * dx + dy * dy;
							nearestVeh = kv.first;
						}
					}
					if(nearestVeh != kInvalidEntityId)
						pup->Client()->RequestVehicleSeat(nearestVeh, 1);
				}
				if(in.keys['V'] && !prevVKeyDown && pup->Client()){
					const SimulatedHmdCamera hmd = ComputeSimulatedHeadsetCamera(pup->Puppet().LastSnapshot(), hmdFovDeg);
					pup->Client()->SendPing3d({
						hmd.eyePos.x + hmd.forward.x * 15.0f,
						hmd.eyePos.y + hmd.forward.y * 15.0f,
						hmd.eyePos.z + hmd.forward.z * 15.0f
					}, 0);
				}
				for(int s = 0; s <= 6; ++s){
					const bool down = in.keys['0' + s];
					if(down && !prevNumDown[s] && pup->Client())
						pup->Client()->ReportLocalWantedLevel(static_cast<uint8_t>(s));
					prevNumDown[s] = down;
				}
			}
			wasPuppetCaptured = puppetCaptured;
			prevLmbDown = in.buttons[0];
			prevFKeyDown = in.keys['F'];
			prevGKeyDown = in.keys['G'];
			prevRKeyDown = in.keys['R'];
			prevVKeyDown = in.keys['V'];
		}else{
			wasPuppetCaptured = false;
			followPuppetPovPending = false;
		}

		const bool worldSimActive = showWorld || serverRunning;
		PuppetGroundQuery worldGq{};
		worldGq.probeGround = worldSimActive ? &StudioProbeGround : nullptr;
		worldGq.canMoveTo = worldSimActive ? &StudioCanPuppetMoveTo : nullptr;
		worldGq.findNextPathTarget = worldSimActive ? &StudioFindNextPathTarget : nullptr;
		for(auto &vp : virtualPeers){
			if(!vp) continue;
			vp->Step(nowMs, float(dt), vp->IsPuppet() ? &puppetIn : nullptr, worldSimActive ? &worldGq : nullptr);
		}
	}

	void DrawViewportOverlays()
	{
		const ImGuiIO &io = ImGui::GetIO();
		const float dispW = io.DisplaySize.x;
		const float dispH = io.DisplaySize.y;
		if(dispW < 64.0f || dispH < 64.0f)
			return;

		ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowSize(ImVec2(dispW, dispH));
		ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
		const ImGuiWindowFlags flags =
			ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
			ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings |
			ImGuiWindowFlags_NoBringToFrontOnFocus;
		ImGui::Begin("##NetStudioViewportOverlay", nullptr, flags);
		ImDrawList *dl = ImGui::GetWindowDrawList();

		if(showWorld){
			const int paneCount = dualPov ? 2 : 1;
			if(dualPov){
				dl->AddLine(ImVec2(dispW * 0.5f, 0.0f), ImVec2(dispW * 0.5f, dispH), IM_COL32(255, 200, 60, 220), 2.0f);
			}

			const auto board = (serverRunning && server) ? server->GetScoreboard() : std::vector<PlayerScoreEntry>{};
			for(int pane = 0; pane < paneCount; ++pane){
				const float vpX = dualPov ? (pane == 0 ? 0.0f : dispW * 0.5f) : 0.0f;
				const float vpY = 0.0f;
				const float vpW = dualPov ? (dispW * 0.5f) : dispW;
				const float vpH = dispH;
				const ViewportCameraConfig &vc = (pane == 0) ? leftCam : rightCam;
				const SimulatedHmdCamera &cam = (pane == 0) ? activeLeftHmd : activeRightHmd;

				// Pane header badge
				char badge[128];
				if(vc.mode == ViewportCamMode::FreeFlycam){
					std::snprintf(badge, sizeof(badge), "%sFREE SPECTATOR FLYCAM (Hold RMB + WASD/QE)", dualPov ? (pane == 0 ? "[LEFT] " : "[RIGHT] ") : "");
				}else if(vc.mode == ViewportCamMode::OrbitPlayer){
					std::snprintf(badge, sizeof(badge), "%sFOLLOW ORBIT: PLAYER P%d", dualPov ? (pane == 0 ? "[LEFT] " : "[RIGHT] ") : "", vc.targetPlayerId);
				}else{
					std::snprintf(badge, sizeof(badge), "%sSIMULATED HEADSET POV: PLAYER P%d (%.0f deg FOV)", dualPov ? (pane == 0 ? "[LEFT] " : "[RIGHT] ") : "", vc.targetPlayerId, cam.horizontalFovDeg);
				}
				dl->AddRectFilled(ImVec2(vpX + 10.0f, vpY + 8.0f), ImVec2(vpX + 430.0f, vpY + 30.0f), IM_COL32(12, 16, 22, 195), 4.0f);
				dl->AddText(ImVec2(vpX + 18.0f, vpY + 12.0f), IM_COL32(255, 220, 90, 255), badge);

				// In Headset 6DoF POV: draw simulated VR left/right 6DoF hands, weapon laser, crosshair, and Headset HUD card!
				if(vc.mode == ViewportCamMode::HeadsetPov && serverRunning && server){
					NetVrRigSnapshot rig{};
					if(server->GetLatestPlayerRig(static_cast<uint8_t>(vc.targetPlayerId), rig)){
						for(int hand = 0; hand < 2; ++hand){
							const WorldHandVisual hv = ComputeWorldHandVisual(rig, hand);
							float hx = 0, hy = 0, hd = 0;
							if(ProjectWorldToViewport(cam, hv.worldPos, vpX, vpY, vpW, vpH, hx, hy, hd)){
								const ImU32 col = (hand == 0) ? IM_COL32(80, 220, 255, 230) : IM_COL32(255, 165, 65, 230);
								dl->AddCircleFilled(ImVec2(hx, hy), 6.0f, col);
								dl->AddText(ImVec2(hx + 8.0f, hy - 6.0f), col, hand == 0 ? "L-HAND" : (hv.propKind == VrHandPropKind::Weapon ? "R-WEAPON" : "R-HAND"));
								if(hv.propKind == VrHandPropKind::Weapon){
									const Vec3 tip{
										hv.worldPos.x + hv.aimDir.x * 12.0f,
										hv.worldPos.y + hv.aimDir.y * 12.0f,
										hv.worldPos.z + hv.aimDir.z * 12.0f
									};
									float tx = 0, ty = 0, td = 0;
									if(ProjectWorldToViewport(cam, tip, vpX, vpY, vpW, vpH, tx, ty, td)){
										const ImU32 rayCol = (hv.trigger > 0.5f) ? IM_COL32(255, 70, 70, 240) : IM_COL32(255, 230, 80, 185);
										dl->AddLine(ImVec2(hx, hy), ImVec2(tx, ty), rayCol, hv.trigger > 0.5f ? 2.5f : 1.5f);
										dl->AddCircle(ImVec2(tx, ty), 5.0f, rayCol);
									}
								}
							}
						}

						// Simulated Headset Client HUD card (top-right of pane)
						PlayerScoreEntry pe{};
						server->GetPlayerScore(static_cast<uint8_t>(vc.targetPlayerId), pe);
						const uint8_t stars = server->GetPlayerWantedStars(static_cast<uint8_t>(vc.targetPlayerId));
						const auto &m = server->Manifest();
						const auto boundRes = EvaluateArenaBoundary(m.arena, rig.rootPos);
						char hud[160];
						std::snprintf(hud, sizeof(hud),
							"%s (P%d | %s)\nHP:%u  K:%u D:%u  Stars:%u/%u\n%s%s",
							pe.name.empty() ? "Client" : pe.name.c_str(),
							vc.targetPlayerId,
							HostTierName(server->GetPlayerHostTier(static_cast<uint8_t>(vc.targetPlayerId))),
							static_cast<unsigned>(pe.health),
							static_cast<unsigned>(pe.kills),
							static_cast<unsigned>(pe.deaths),
							static_cast<unsigned>(stars),
							static_cast<unsigned>(m.wanted == WantedPolicy::Disabled ? 0 : m.maxWantedStars),
							rig.inVehicle ? (rig.vehicleSeat == 0 ? "DRIVING" : "VR PASSENGER") : "ON FOOT",
							boundRes.warningActive ? "  [ARENA EDGE]" : "");
						const float bx = vpX + vpW - 285.0f;
						const float by = vpY + 36.0f;
						dl->AddRectFilled(ImVec2(bx, by), ImVec2(vpX + vpW - 10.0f, by + 64.0f), IM_COL32(10, 18, 28, 195), 4.0f);
						dl->AddRect(ImVec2(bx, by), ImVec2(vpX + vpW - 10.0f, by + 64.0f), boundRes.warningActive ? IM_COL32(255, 80, 60, 230) : IM_COL32(80, 190, 255, 190), 4.0f);
						dl->AddText(ImVec2(bx + 8.0f, by + 6.0f), IM_COL32(235, 245, 255, 255), hud);
					}
				}

				// 3D Projected Entity Sync & Ownership Labels
				if(showSyncLabels && serverRunning && server){
					for(const auto &row : board){
						if(vc.mode == ViewportCamMode::HeadsetPov && row.playerId == vc.targetPlayerId)
							continue;
						NetVrRigSnapshot rig{};
						if(!server->GetLatestPlayerRig(row.playerId, rig))
							continue;
						float sx = 0, sy = 0, depth = 0;
						if(ProjectWorldToViewport(cam, { rig.rootPos.x, rig.rootPos.y, rig.rootPos.z + 2.05f }, vpX, vpY, vpW, vpH, sx, sy, depth) &&
						   depth < 180.0f && sx >= vpX && sx <= vpX + vpW){
							char lbl[96];
							std::snprintf(lbl, sizeof(lbl), "P%u %s | HP:%u | %u*",
								static_cast<unsigned>(row.playerId), row.name.c_str(),
								static_cast<unsigned>(row.health),
								static_cast<unsigned>(server->GetPlayerWantedStars(row.playerId)));
							dl->AddRectFilled(ImVec2(sx - 4.0f, sy - 2.0f), ImVec2(sx + 175.0f, sy + 16.0f), IM_COL32(15, 35, 18, 185), 3.0f);
							dl->AddText(ImVec2(sx, sy), IM_COL32(110, 255, 130, 255), lbl);
						}
					}

					for(const auto &kv : server->Ownership().Entities()){
						const ManagedNetEntity &e = kv.second;
						Vec3 p = e.position;
						if(e.kind == NetEntityKind::Vehicle){
							NetVehicleSnapshot vs{};
							if(server->GetLatestVehicleSnapshot(e.entityId, vs)) p = vs.position;
						}else if(e.kind == NetEntityKind::AmbientPed){
							NetAmbientPedSnapshot ps{};
							if(server->GetLatestAmbientPedSnapshot(e.entityId, ps)) p = ps.position;
						}
						float sx = 0, sy = 0, depth = 0;
						if(ProjectWorldToViewport(cam, { p.x, p.y, p.z + 1.8f }, vpX, vpY, vpW, vpH, sx, sy, depth) &&
						   depth < 140.0f && sx >= vpX && sx <= vpX + vpW){
							const bool isLawVeh = (e.kind == NetEntityKind::Vehicle) && IsLawVehicleModel(e.modelId);
							const bool isLawPed = (e.kind == NetEntityKind::AmbientPed) && IsLawPedModel(e.modelId);
							const char *tag = isLawVeh ? "POL" : (isLawPed ? "COP" : (e.kind == NetEntityKind::Vehicle ? "VEH" : "PED"));
							char ownerBuf[16];
							if(e.ownerPlayerId == kServerWorldOwnerId)
								std::snprintf(ownerBuf, sizeof(ownerBuf), "SRV");
							else
								std::snprintf(ownerBuf, sizeof(ownerBuf), "P%u", static_cast<unsigned>(e.ownerPlayerId));
							char lbl[96];
							std::snprintf(lbl, sizeof(lbl), "%s #%u | OWN %s | E%u %s",
								tag,
								static_cast<unsigned>(e.entityId),
								ownerBuf,
								static_cast<unsigned>(e.leaseEpoch),
								e.tier == OwnershipTier::PromotedActive ? "ACT" : "CRS");
							const ImU32 fg = (isLawVeh || isLawPed)
								? IM_COL32(95, 155, 255, 255)
								: ((e.kind == NetEntityKind::Vehicle) ? IM_COL32(100, 210, 255, 255) : IM_COL32(255, 215, 110, 255));
							dl->AddRectFilled(ImVec2(sx - 3.0f, sy - 1.0f), ImVec2(sx + 180.0f, sy + 15.0f), IM_COL32(12, 16, 24, 175), 3.0f);
							dl->AddText(ImVec2(sx, sy), fg, lbl);
						}
					}
				}
			}
		}

		ImGui::End();
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor();
	}

	void Draw2dRadarWindow()
	{
		if(!showRadar)
			return;
		ImGui::SetNextWindowSize(ImVec2(320, 355), ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowPos(ImVec2(945, 20), ImGuiCond_FirstUseEver);
		if(!ImGui::Begin("2D Tactical Radar & Sync Map", &showRadar)){
			ImGui::End();
			return;
		}
		const ArenaMapId arena = (serverRunning && server) ? server->Manifest().arena : SelectedArena();
		const ArenaBounds b = GetArenaBounds(arena);
		const float mapSize = 290.0f;
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const ImVec2 center(origin.x + mapSize * 0.5f, origin.y + mapSize * 0.5f);
		ImDrawList *dl = ImGui::GetWindowDrawList();
		dl->AddRectFilled(origin, ImVec2(origin.x + mapSize, origin.y + mapSize), IM_COL32(14, 18, 24, 240));
		dl->AddRect(origin, ImVec2(origin.x + mapSize, origin.y + mapSize), IM_COL32(70, 90, 115, 255));

		const float worldSpan = b.openWorld ? 900.0f : (b.radiusMeters * 1.15f);
		const float scale = (mapSize * 0.46f) / std::max(50.0f, worldSpan);
		auto toMap = [&](float wx, float wy) -> ImVec2 {
			return ImVec2(center.x + (wx - b.centerX) * scale, center.y - (wy - b.centerY) * scale);
		};

		// Arena boundary & 90% warning rings
		if(!b.openWorld){
			dl->AddCircle(center, b.radiusMeters * scale, IM_COL32(255, 90, 70, 220), 48, 1.8f);
			dl->AddCircle(center, b.radiusMeters * 0.90f * scale, IM_COL32(255, 200, 70, 140), 48, 1.0f);
		}

		// Local GTA III ambient cars/peds/police when 3D world is shown
		if(showWorld){
			if(CVehiclePool *vp = CPools::GetVehiclePool()){
				for(int32 i = 0; i < vp->GetSize(); ++i){
					CVehicle *v = vp->GetSlot(i);
					if(!v) continue;
					const CVector p = v->GetPosition();
					const bool copCar = IsLawVehicleModel(v->GetModelIndex());
					dl->AddCircleFilled(toMap(p.x, p.y), copCar ? 3.5f : 2.2f, copCar ? IM_COL32(80, 130, 255, 230) : IM_COL32(120, 130, 145, 160));
				}
			}
			if(CPedPool *pp = CPools::GetPedPool()){
				for(int32 i = 0; i < pp->GetSize(); ++i){
					CPed *p = pp->GetSlot(i);
					if(!p || p->bInVehicle) continue;
					const CVector pos = p->GetPosition();
					const bool isCop = (p->m_nPedType == PEDTYPE_COP);
					dl->AddCircleFilled(toMap(pos.x, pos.y), isCop ? 3.0f : 1.8f, isCop ? IM_COL32(60, 160, 255, 240) : IM_COL32(180, 180, 150, 130));
				}
			}
		}

		if(serverRunning && server){
			// Synced entities
			for(const auto &kv : server->Ownership().Entities()){
				const ManagedNetEntity &e = kv.second;
				Vec3 p = e.position;
				if(e.kind == NetEntityKind::Vehicle){
					NetVehicleSnapshot vs{};
					if(server->GetLatestVehicleSnapshot(e.entityId, vs)) p = vs.position;
					const bool isLaw = IsLawVehicleModel(e.modelId);
					const ImVec2 mp = toMap(p.x, p.y);
					dl->AddRectFilled(
						ImVec2(mp.x - (isLaw ? 3.8f : 3.0f), mp.y - (isLaw ? 3.8f : 3.0f)),
						ImVec2(mp.x + (isLaw ? 3.8f : 3.0f), mp.y + (isLaw ? 3.8f : 3.0f)),
						isLaw ? IM_COL32(95, 155, 255, 255) : IM_COL32(90, 220, 255, 255));
				}else if(e.kind == NetEntityKind::AmbientPed){
					NetAmbientPedSnapshot ps{};
					if(server->GetLatestAmbientPedSnapshot(e.entityId, ps)) p = ps.position;
					const bool isLaw = IsLawPedModel(e.modelId);
					dl->AddCircleFilled(toMap(p.x, p.y), isLaw ? 3.4f : 2.8f,
						isLaw ? IM_COL32(95, 155, 255, 255) : IM_COL32(255, 210, 80, 255));
				}
			}

			// Connected players + HMD gaze direction
			for(const auto &row : server->GetScoreboard()){
				NetVrRigSnapshot rig{};
				if(!server->GetLatestPlayerRig(row.playerId, rig)) continue;
				const SimulatedHmdCamera hmd = ComputeSimulatedHeadsetCamera(rig, hmdFovDeg);
				const ImVec2 pt = toMap(rig.rootPos.x, rig.rootPos.y);
				const ImVec2 tip(pt.x + hmd.forward.x * 14.0f, pt.y - hmd.forward.y * 14.0f);
				dl->AddLine(pt, tip, IM_COL32(120, 255, 140, 255), 2.0f);
				dl->AddCircleFilled(pt, 4.5f, IM_COL32(60, 255, 110, 255));
				char tag[16];
				std::snprintf(tag, sizeof(tag), "P%u", static_cast<unsigned>(row.playerId));
				dl->AddText(ImVec2(pt.x + 5.0f, pt.y - 6.0f), IM_COL32(235, 255, 235, 255), tag);
			}
		}

		ImGui::Dummy(ImVec2(mapSize, mapSize));
		ImGui::Text("Arena: %s | Green=Players Cyan=SyncVeh Gold=SyncPed Blue=Police", ArenaDisplayName(arena));
		ImGui::End();
	}

	void DrawUi()
	{
		DrawViewportOverlays();
		Draw2dRadarWindow();

		// Window 1: Dedicated Server & LovePad Controls
		if(showControlPanel){
			ImGui::SetNextWindowSize(ImVec2(450, 700), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowPos(ImVec2(16, 36), ImGuiCond_FirstUseEver);
			if(ImGui::Begin("Dedicated Server & World Studio (F1)", &showControlPanel)){
				ImGui::TextColored(serverRunning ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f) : ImVec4(1.0f, 0.8f, 0.35f, 1.0f),
					"%s", statusBanner.c_str());
				ImGui::Text("Content: %s | Frame: %.2f ms | World: %s",
					QuestUpstate::Active() ? "Upstate" : ModelSets::GetSourceName(ModelSets::GetActive()),
					lastFrameMs,
					showWorld ? (dualPov ? "3D Dual POV (Non-Stereo)" : "3D Monoscopic") : "HEADLESS (No 3D Draws)");

				if(!serverRunning){
					if(ImGui::Button("Start Dedicated Server", ImVec2(185, 28))) StartServer();
				}else{
					if(ImGui::Button("Stop Dedicated Server", ImVec2(185, 28))) StopServer();
				}
				ImGui::SameLine();
				if(ImGui::Button("Save Configuration", ImVec2(142, 28))) SaveConfigToDisk();
				if(ImGui::IsItemHovered())
					ImGui::SetTooltip("Save all server, display, and environment settings to:\n%s", ConfigFilePath().c_str());
				ImGui::SameLine();
				if(ImGui::Button("Quit / Exit", ImVec2(92, 28))) platform::requestExit();

				if(ImGui::CollapsingHeader("Multiplayer Settings (LovePad Parity)", ImGuiTreeNodeFlags_DefaultOpen)){
					if(serverRunning)
						ImGui::TextWrapped("Stop server to change lobby rules; live view & simulator controls remain active.");

					ImGui::InputText("Server Name", serverNameBuf, sizeof(serverNameBuf));
					ImGui::InputInt("UDP Port", &listenPort);
					listenPort = std::clamp(listenPort, 0, 65535);
					ImGui::SliderInt("Max Players", &maxPlayers, 2, 32);

					const char *modeNames[13]{};
					for(int i = 0; i < 13; ++i) modeNames[i] = GameModeDisplayName(kAllModes[i]);
					ImGui::Combo("Game Mode", &modeIdx, modeNames, 13);

					const char *arenaNames[9]{};
					for(int i = 0; i < 9; ++i) arenaNames[i] = ArenaDisplayName(kAllArenas[i]);
					if(ImGui::Combo("Arena Map", &arenaIdx, arenaNames, 9) && !serverRunning && showWorld){
						JumpFlycamToArena(SelectedArena());
					}
					if(ImGui::Button("Jump Flycam to Arena Street") && showWorld)
						JumpFlycamToArena(serverRunning && server ? server->Manifest().arena : SelectedArena());

					const char *trafficNames[] = { "OFF (Full Despawn)", "LOW (Partial Despawn)", "NORMAL (Quota)" };
					ImGui::Combo("Ambient Traffic", &trafficIdx, trafficNames, 3);

					const char *wantedNames[] = { "OFF", "PER-PLAYER", "SHARED CO-OP" };
					ImGui::Combo("Wanted / Police", &wantedIdx, wantedNames, 3);

					if(SelectedWanted() != WantedPolicy::Disabled){
						char starLabel[24];
						std::snprintf(starLabel, sizeof(starLabel), "%d %s", maxWantedStars, maxWantedStars == 1 ? "STAR" : "STARS");
						ImGui::SliderInt("Max Wanted Level", &maxWantedStars, 1, 6, starLabel);
					}

					ImGui::Checkbox("Allow Cheats in Multiplayer", &allowCheats);

					const char *voiceNames[] = { "OFF (MUTED)", "3D PROXIMITY", "TEAM RADIO" };
					ImGui::Combo("Voice Chat Mode", &voiceIdx, voiceNames, 3);

					ImGui::InputText("Room Broker IP (optional)", brokerIpBuf, sizeof(brokerIpBuf));
					ImGui::InputInt("Room Broker Port", &brokerPort);

					if(serverRunning && server){
						ImGui::Separator();
						ImGui::Text("Room Code: %s  |  UDP Port: %u  |  Players: %zu/%u",
							server->RoomCode().c_str(),
							static_cast<unsigned>(server->BoundPort()),
							server->ConnectedPlayerCount(),
							static_cast<unsigned>(server->Manifest().maxPlayers));
						ImGui::Text("Shared Wanted: %u/%u stars  |  Cheats: %s",
							static_cast<unsigned>(server->SharedWantedStars()),
							static_cast<unsigned>(server->Manifest().wanted == WantedPolicy::Disabled ? 0 : server->Manifest().maxWantedStars),
							server->Manifest().allowCheats ? "ALLOWED" : "DISALLOWED");
					}
				}

				if(ImGui::CollapsingHeader("3D World Display & Camera POV", ImGuiTreeNodeFlags_DefaultOpen)){
					if(ImGui::Checkbox("Show 3D World (Non-Stereoscopic)", &showWorld)){
						worldClearedOnce = false;
						if(!showWorld) puppetCaptured = false;
					}
					if(showWorld){
						ImGui::Checkbox("Side-by-Side Dual POV Comparison", &dualPov);
						ImGui::Checkbox("Show 3D Entity Sync & Owner Labels", &showSyncLabels);
						ImGui::SliderFloat("Simulated HMD FOV (deg)", &hmdFovDeg, 70.0f, 115.0f);

						const char *camModes[] = { "Free Spectator Flycam", "Orbit Follow Player", "Client Headset 6DoF POV" };
						int lm = static_cast<int>(leftCam.mode);
						if(ImGui::Combo(dualPov ? "Left Viewport Camera" : "Main Viewport Camera", &lm, camModes, 3))
							leftCam.mode = static_cast<ViewportCamMode>(lm);
						if(leftCam.mode != ViewportCamMode::FreeFlycam)
							ImGui::SliderInt(dualPov ? "Left Target Player ID" : "Target Player ID", &leftCam.targetPlayerId, 0, 15);

						if(dualPov){
							int rm = static_cast<int>(rightCam.mode);
							if(ImGui::Combo("Right Viewport Camera", &rm, camModes, 3))
								rightCam.mode = static_cast<ViewportCamMode>(rm);
							if(rightCam.mode != ViewportCamMode::FreeFlycam)
								ImGui::SliderInt("Right Target Player ID", &rightCam.targetPlayerId, 0, 15);
						}
					}
					ImGui::Checkbox("Show 2D Tactical Radar Map", &showRadar);
				}

				if(ImGui::CollapsingHeader("Shared World Environment (Clock & Weather)", ImGuiTreeNodeFlags_DefaultOpen)){
					float hr = static_cast<float>(renderSettings.hour);
					if(ImGui::SliderFloat("Time of Day (Hour)", &hr, 0.0f, 23.95f, "%.2f h")){
						renderSettings.hour = static_cast<double>(hr);
						envSyncDirty = true;
					}
					if(ImGui::Checkbox("Advance Game Clock", &renderSettings.clock))
						envSyncDirty = true;
					const char *weatherNames[] = { "Sunny", "Cloudy", "Rainy", "Foggy" };
					int wIdx = std::clamp(renderSettings.weather, 0, 3);
					if(ImGui::Combo("Weather", &wIdx, weatherNames, 4)){
						renderSettings.weather = wIdx;
						renderSettings.nextWeather = wIdx;
						renderSettings.weatherBlend = 0.0;
						envSyncDirty = true;
					}
					ImGui::Text("Synced Clock: %02u:%02u | Traffic Light Phase: %u ms",
						static_cast<unsigned>(CClock::ms_nGameClockHours),
						static_cast<unsigned>(CClock::ms_nGameClockMinutes),
						static_cast<unsigned>(CTimer::GetTimeInMilliseconds() & 16383u));
				}

				if(ImGui::CollapsingHeader("Live Scoreboard", ImGuiTreeNodeFlags_DefaultOpen)){
					if(!serverRunning || !server || server->GetScoreboard().empty()){
						ImGui::TextUnformatted("No players connected yet (spawn a Virtual Puppet / Bot or join from headset).");
					}else{
						for(const auto &r : server->GetScoreboard()){
							ImGui::Text("P%u %-16s | HP:%3u | K:%u D:%u | %u* | %s",
								static_cast<unsigned>(r.playerId),
								r.name.c_str(),
								static_cast<unsigned>(r.health),
								static_cast<unsigned>(r.kills),
								static_cast<unsigned>(r.deaths),
								static_cast<unsigned>(server->GetPlayerWantedStars(r.playerId)),
								HostTierName(server->GetPlayerHostTier(r.playerId)));
						}
					}
				}
			}
			ImGui::End();
		}

		// Window 2: Headset-Free Client Simulator & Sync Inspector
		if(showSimPanel){
			ImGui::SetNextWindowSize(ImVec2(440, 620), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowPos(ImVec2(480, 36), ImGuiCond_FirstUseEver);
			if(ImGui::Begin("Client Simulator & Sync Inspector (F2)", &showSimPanel)){
				if(!serverRunning || !server){
					ImGui::TextWrapped("Start the Dedicated Server first to spawn headset-free Virtual VR Puppet and Sim-VR Bot clients.");
				}else{
					if(ImGui::CollapsingHeader("Virtual VR Puppet (WASD + Mouse)", ImGuiTreeNodeFlags_DefaultOpen)){
						VirtualVrPeerInstance *pup = FindPuppet();
						if(ImGui::Button(pup ? "Disconnect Virtual VR Puppet" : "Spawn Virtual VR Puppet (PC Controls)")){
							SpawnOrRemovePuppet();
							pup = FindPuppet();
						}
						if(pup && pup->Client()){
							const bool pupConnected =
								pup->Client()->GetState() == NetClientSession::State::Connected &&
								pup->Client()->LocalPlayerId() != kInvalidPlayerId;
							ImGui::Checkbox("Capture Mouse/Keys for Puppet (Tab / F3)", &puppetCaptured);
							ImGui::TextWrapped("Controls: WASD move, Shift sprint, C crouch, RMB aim/laser, LMB fire, R weapon, F car, G passenger, V ping, 0-6 wanted stars.");
							if(ImGui::Button("View Puppet Headset POV")){
								if(pupConnected){
									leftCam.mode = ViewportCamMode::HeadsetPov;
									leftCam.targetPlayerId = pup->Client()->LocalPlayerId();
									followPuppetPovPending = false;
								}else{
									followPuppetPovPending = true;
								}
							}
							ImGui::SameLine();
							if(ImGui::Button("Spawn/Leave Car (F)") && pupConnected){
								if(pup->Client()->LocalVehicleId() != kInvalidEntityId)
									pup->Client()->RequestLeaveVehicleSeat(pup->Client()->LocalVehicleId());
								else
									pup->RequestSpawnDriverVehicle(MI_KURUMA);
							}
							if(pupConnected){
								ImGui::Text("Puppet ID: P%u | Pos: (%.1f, %.1f, %.1f) | Weapon: %u | Stars: %u",
									static_cast<unsigned>(pup->Client()->LocalPlayerId()),
									pup->Puppet().Position().x, pup->Puppet().Position().y, pup->Puppet().Position().z,
									static_cast<unsigned>(pup->Puppet().WeaponType()),
									static_cast<unsigned>(pup->Client()->EffectiveWantedStars()));
							}else{
								ImGui::TextUnformatted("Puppet connecting to local dedicated server...");
							}
						}
					}

					if(ImGui::CollapsingHeader("Autonomous Sim-VR Bots (Real ENet Clients)", ImGuiTreeNodeFlags_DefaultOpen)){
						const char *behaviors[] = { "Patrol & Combat", "Street Driver & Traffic Sync", "Stationary IK Target" };
						ImGui::Combo("New Bot Behavior", &newBotBehaviorIdx, behaviors, 3);
						if(ImGui::Button("+ Add Sim-VR Bot"))
							SpawnSimBot(static_cast<SimVrBotBehavior>(newBotBehaviorIdx));
						ImGui::SameLine();
						if(ImGui::Button("Remove All Bots")){
							for(auto it = virtualPeers.begin(); it != virtualPeers.end(); ){
								if(*it && !(*it)->IsPuppet()){
									(*it)->Disconnect();
									it = virtualPeers.erase(it);
								}else{
									++it;
								}
							}
						}

						for(size_t i = 0; i < virtualPeers.size(); ++i){
							auto &vp = virtualPeers[i];
							if(!vp || vp->IsPuppet()) continue;
							ImGui::PushID(static_cast<int>(i));
							const uint8_t pid = vp->Client() ? vp->Client()->LocalPlayerId() : kInvalidPlayerId;
							ImGui::Text("P%u %s (%s)",
								static_cast<unsigned>(pid), vp->Name().c_str(), SimVrBotBehaviorName(vp->Behavior()));
							ImGui::SameLine();
							if(ImGui::Button("View HMD")){
								if(dualPov){
									rightCam.mode = ViewportCamMode::HeadsetPov;
									rightCam.targetPlayerId = pid;
								}else{
									leftCam.mode = ViewportCamMode::HeadsetPov;
									leftCam.targetPlayerId = pid;
								}
							}
							ImGui::SameLine();
							if(ImGui::Button("X")){
								vp->Disconnect();
								virtualPeers.erase(virtualPeers.begin() + static_cast<ptrdiff_t>(i));
								ImGui::PopID();
								break;
							}
							ImGui::PopID();
						}
					}

					if(ImGui::CollapsingHeader("Sync Assessment & Bandwidth Telemetry", ImGuiTreeNodeFlags_DefaultOpen)){
						const TransportStats ts = server->GetTransportStats();
						ImGui::Text("Packets TX:%llu RX:%llu | Bytes TX:%.1f KB RX:%.1f KB",
							static_cast<unsigned long long>(ts.packetsSent),
							static_cast<unsigned long long>(ts.packetsReceived),
							double(ts.bytesSent) / 1024.0,
							double(ts.bytesReceived) / 1024.0);
						ImGui::Text("Entities: %zu Vehicles, %zu Ambient Peds (Active:%zu Cruise:%zu)",
							lastSyncReport.totalVehicles, lastSyncReport.totalAmbientPeds,
							lastSyncReport.activeLeases, lastSyncReport.cruiseLeases);
						ImGui::Text("Max Sync Drift -> Players: %.1f cm | Vehicles/Peds: %.1f cm",
							lastSyncReport.maxPlayerDriftCm, lastSyncReport.maxEntityDriftCm);

						const int localPeds = CPools::GetPedPool() ? CPools::GetPedPool()->GetNoOfUsedSpaces() : 0;
						const int maxPeds = CPools::GetPedPool() ? CPools::GetPedPool()->GetSize() : 0;
						const int localVehs = CPools::GetVehiclePool() ? CPools::GetVehiclePool()->GetNoOfUsedSpaces() : 0;
						const int maxVehs = CPools::GetVehiclePool() ? CPools::GetVehiclePool()->GetSize() : 0;
						if(ServerWorldRuntime::IsWorldDormant()){
							ImGui::TextColored(ImVec4(0.75f, 0.85f, 1.0f, 1.0f),
								"World State: DORMANT (0 players — observer camera read-only)");
						}else{
							ImGui::TextColored(ImVec4(0.55f, 1.0f, 0.65f, 1.0f),
								"World State: LIVE (%zu cluster%s x SP density)",
								activeStreamingClusters.size(),
								activeStreamingClusters.size() == 1u ? "" : "s");
						}
						ImGui::Text("Server Pools: %d/%d Peds, %d/%d Vehicles", localPeds, maxPeds, localVehs, maxVehs);

						if(serverRunning && server){
							ImGui::Separator();
							CWanted *sw = WorldSession::HighestWanted();
							const int curStars = sw ? sw->GetWantedLevel() : 0;
							const int curHelis = (CHeli::pHelis[HELI_RANDOM0] != nil ? 1 : 0) +
							                     (CHeli::pHelis[HELI_RANDOM1] != nil ? 1 : 0);
							const int h0Hp = CHeli::pHelis[HELI_RANDOM0]
								? std::max(0, 700 - static_cast<int>(CHeli::pHelis[HELI_RANDOM0]->m_nBulletDamage))
								: 0;
							ImGui::Text("Native Police (%s): %d* | Cops: %d | Law Cars: %d | Helis: %d (H0: %d/700 HP)",
								WorldSession::IsPerPlayerWanted() ? "Per-Player" : "Shared",
								curStars,
								static_cast<int>(CPopulation::ms_nNumCop),
								static_cast<int>(CCarCtrl::NumLawEnforcerCars),
								curHelis, h0Hp);
							ImGui::Text("Emergency Services: %d Ambulance, %d Firetruck | Fires: %u | Accidents: %u",
								static_cast<int>(CCarCtrl::NumAmbulancesOnDuty),
								static_cast<int>(CCarCtrl::NumFiretrucksOnDuty),
								static_cast<unsigned>(gFireManager.GetTotalActiveFires()),
								static_cast<unsigned>(gAccidentManager.CountActiveAccidents()));
							if(ImGui::Button("Dispatch Ambulance")){
								CStreaming::RequestModel(MI_AMBULAN, STREAMFLAGS_DEPENDENCY);
								CStreaming::RequestModel(MI_MEDIC, STREAMFLAGS_DONT_REMOVE);
								CStreaming::LoadAllRequestedModels(false);
								if(CStreaming::HasModelLoaded(MI_AMBULAN) && CStreaming::HasModelLoaded(MI_MEDIC)){
									const CVector dst = FindPlayerPed()
										? FindPlayerCoors()
										: CVector(float(flycam.position[0]), float(flycam.position[1]), float(flycam.position[2]));
									CCarCtrl::GenerateOneEmergencyServicesCar(MI_AMBULAN, dst);
								}
							}
							ImGui::SameLine();
							if(ImGui::Button("Dispatch Firetruck")){
								CStreaming::RequestModel(MI_FIRETRUCK, STREAMFLAGS_DEPENDENCY);
								CStreaming::RequestModel(MI_FIREMAN, STREAMFLAGS_DONT_REMOVE);
								CStreaming::LoadAllRequestedModels(false);
								if(CStreaming::HasModelLoaded(MI_FIRETRUCK) && CStreaming::HasModelLoaded(MI_FIREMAN)){
									const CVector dst = FindPlayerPed()
										? FindPlayerCoors()
										: CVector(float(flycam.position[0]), float(flycam.position[1]), float(flycam.position[2]));
									gFireManager.StartFire(dst + CVector(4.0f, 0.0f, 0.0f), 1.8f, true);
									CCarCtrl::GenerateOneEmergencyServicesCar(MI_FIRETRUCK, dst);
								}
							}
						}

						if(!activeStreamingClusters.empty()){
							ImGui::Separator();
							ImGui::Text("Multi-Anchor Streaming (%zu %s):",
								activeStreamingClusters.size(),
								activeStreamingClusters.size() == 1 ? "cluster" : "clusters");
							for(size_t ci = 0; ci < activeStreamingClusters.size(); ++ci){
								const auto &c = activeStreamingClusters[ci];
								ImGui::Text("  C%zu %-9s | %up | Veh %u/%u | Ped %u/%u%s",
									ci,
									LibertyIslandName(c.island),
									static_cast<unsigned>(c.playerCount),
									static_cast<unsigned>(c.currentVehicles),
									static_cast<unsigned>(c.vehicleBudget),
									static_cast<unsigned>(c.currentPeds),
									static_cast<unsigned>(c.pedBudget),
									(static_cast<int>(ci) == activeStreamingClusterIdx) ? " [ACTIVE]" : "");
							}
						}

						const auto aoiBoard = server->GetScoreboard();
						if(!aoiBoard.empty()){
							ImGui::Separator();
							ImGui::TextUnformatted("Per-Client AOI Relevancy:");
							for(const auto &r : aoiBoard){
								const HostTier pt = server->GetPlayerHostTier(r.playerId);
								const AoiTierProfile ap = ComputeAoiTierProfile(pt);
								ImGui::Text("  P%u %-12s [%s | AOI:%zu/%u | R:%.0fm]",
									static_cast<unsigned>(r.playerId),
									r.name.c_str(),
									HostTierName(pt),
									server->GetPlayerAoiEntityCount(r.playerId),
									static_cast<unsigned>(ap.maxAmbientPeds + ap.maxAmbientVehicles),
									ap.farRadiusMeters);
							}
						}

						ImGui::Separator();
						int shown = 0;
						for(const auto &kv : server->Ownership().Entities()){
							if(++shown > 14){ ImGui::TextUnformatted("..."); break; }
							const ManagedNetEntity &e = kv.second;
							char ownerBuf[16];
							if(e.ownerPlayerId == kServerWorldOwnerId)
								std::snprintf(ownerBuf, sizeof(ownerBuf), "SRV");
							else
								std::snprintf(ownerBuf, sizeof(ownerBuf), "P%u", static_cast<unsigned>(e.ownerPlayerId));
							ImGui::Text("#%u %-3s M:%u Own:%s Ep:%u %s (%.0f,%.0f)",
								static_cast<unsigned>(e.entityId),
								e.kind == NetEntityKind::Vehicle ? "VEH" : "PED",
								static_cast<unsigned>(e.modelId),
								ownerBuf,
								static_cast<unsigned>(e.leaseEpoch),
								e.tier == OwnershipTier::PromotedActive ? "ACTIVE" : "CRUISE",
								e.position.x, e.position.y);
						}
					}
				}
			}
			ImGui::End();
		}
	}
};

static void DisableVrCullingForStudioViewer()
{
	// Non-VR monoscopic flycam uses a single view with identity VR headPose; VR stereo/Hi-Z occlusion
	// reprojection and static-mesh culling drop ground tiles and buildings in Studio, so disable them
	// strictly inside the Studio executable while leaving VR headset gameplay untouched.
	// IMPORTANT: call get() first so LoadVrSettings() runs before our overrides, and keep
	// WorldLodMode = 1 (WorldLodPolicy::On) — mode 0 ("Off") suppresses all LOD scenery!
	size_t count = 0;
	const RendererSettings::Control *ctrls = RendererSettings::Controls(count);
	for(size_t i = 0; i < count; ++i){
		if(ctrls[i].name == nullptr || ctrls[i].set == nullptr)
			continue;
		if(std::strcmp(ctrls[i].name, "OcclusionCullingModeV2") == 0 ||
		   std::strcmp(ctrls[i].name, "WorldOcclusion") == 0 ||
		   std::strcmp(ctrls[i].name, "WorldBackface") == 0 ||
		   std::strcmp(ctrls[i].name, "StaticMeshCull") == 0){
			if(ctrls[i].get) (void)ctrls[i].get();
			ctrls[i].set(0);
		}else if(std::strcmp(ctrls[i].name, "WorldLodMode") == 0){
			if(ctrls[i].get) (void)ctrls[i].get();
			ctrls[i].set(1); // WorldLodPolicy::On (standard GTA III LOD + high-detail coverage)
		}
	}
	RendererSettings::ApplySideEffects();
	RendererSettings::ApplyFrame(false);
}

static void LoadAllIslandBigBuildingsForStudio()
{
	// CGame::Initialise only requests LEVEL_GENERIC big buildings in Viewer mode; explicitly load
	// Portland, Staunton, and Shoreside Vale big-building LODs and keep high island residency so
	// every zone across Liberty City renders solidly in Studio's free flycam and POV views.
	FrontEndMenuManager.m_PrefsIslandLoading = CMenuManager::ISLAND_LOADING_HIGH;
#ifdef NO_ISLAND_LOADING
	if(!CCollision::bAlreadyLoaded){
		if(CGame::currLevel == LEVEL_GENERIC)
			CGame::currLevel = LEVEL_INDUSTRIAL;
		CCollision::ms_collisionInMemory = LEVEL_GENERIC;
		CCollision::SortOutCollisionAfterLoad();
	}
#endif
	CStreaming::RequestBigBuildings(LEVEL_GENERIC);
	CStreaming::RequestBigBuildings(LEVEL_INDUSTRIAL);
	CStreaming::RequestBigBuildings(LEVEL_COMMERCIAL);
	CStreaming::RequestBigBuildings(LEVEL_SUBURBAN);
	CStreaming::LoadAllRequestedModels(false);
}

static StudioState *gStudio = nullptr;
static void DrawStudioUiCallback()
{
	if(gStudio) gStudio->DrawUi();
}

} // namespace

int Run(const StartupOptions &opts)
{
	StudioState st{};
	st.opts = opts;
	st.showWorld = opts.showWorld;
	st.listenPort = opts.port;
	st.maxPlayers = opts.maxPlayers;
	st.maxWantedStars = std::clamp<int>(opts.maxWantedStars, 1, 6);
	st.allowCheats = opts.allowCheats;
	std::snprintf(st.serverNameBuf, sizeof(st.serverNameBuf), "%s", opts.serverName.c_str());
	std::snprintf(st.brokerIpBuf, sizeof(st.brokerIpBuf), "%s", opts.brokerIp.c_str());
	st.brokerPort = opts.brokerPort;
	for(int i = 0; i < int(sizeof(kAllModes) / sizeof(kAllModes[0])); ++i){
		if(kAllModes[i] == opts.mode){ st.modeIdx = i; break; }
	}
	for(int i = 0; i < int(sizeof(kAllArenas) / sizeof(kAllArenas[0])); ++i){
		if(kAllArenas[i] == opts.arena){ st.arenaIdx = i; break; }
	}
	st.trafficIdx = static_cast<int>(opts.traffic);
	st.wantedIdx = static_cast<int>(opts.wanted);
	st.voiceIdx = static_cast<int>(opts.voice);

	st.renderSettings.width = 1280;
	st.renderSettings.height = 720;
	st.renderSettings.views = 1; // Non-stereoscopic monoscopic renderer (zero multiview required)
	st.renderSettings.windowWidth = 1440;
	st.renderSettings.windowHeight = 820;
	st.renderSettings.vsync = true;
	st.renderSettings.hour = 12.0;
	if(st.LoadConfigFromDisk(opts.cliOverrideMask))
		st.statusBanner = "Loaded saved configuration (net-studio.ini)";
	st.renderSettings.traffic = (st.SelectedTraffic() != TrafficDensityMode::Off);
	st.renderSettings.pedestrians = (st.SelectedTraffic() != TrafficDensityMode::Off);

	gStudio = &st;
	RenderDebug::Vulkan gpu;
	DualLayerRenderTarget compositeTarget;
	bool engineInitialized = false;

	try {
		auto &o = Desktop::Settings();
		o.panel = true;
		o.statistics = true;
		o.capture = false;
		o.fitSource = true;
		o.vsync = true;
		o.eye = 0;
		o.sideBySide = false;
		SDL_Window *studioWin = static_cast<SDL_Window *>(Desktop::WindowHandle());
		SDL_SetWindowResizable(studioWin, true);
		SDL_SetWindowSize(studioWin, st.renderSettings.windowWidth, st.renderSettings.windowHeight);
		SDL_SetWindowTitle(studioWin,
			"Liberty City VR — Dedicated Server & World Studio (Non-VR)");
		SDL_MaximizeWindow(studioWin);

		gpu.Open(st.renderSettings);
		const auto &a = gpu.context;
		RenderDebug::sessionGraphics = {};
		RenderDebug::sessionGraphics.instance = a.instance;
		RenderDebug::sessionGraphics.physicalDevice = a.physicalDevice;
		RenderDebug::sessionGraphics.device = a.device;
		RenderDebug::sessionGraphics.fragmentStoresAndAtomicsEnabled = a.fragmentStoresAndAtomicsEnabled;
		RenderDebug::sessionGraphics.fragmentDensityMapEnabled = a.fragmentDensityMapEnabled;
		RenderDebug::sessionGraphics.enabledFeatures = a.enabledFeatures;
		RenderDebug::sessionGraphics.maxSamplerAnisotropy = a.maxSamplerAnisotropy;
		RenderDebug::sessionGraphics.queue = a.queue;
		RenderDebug::sessionGraphics.queueFamilyIndex = a.queueFamilyIndex;
		RenderDebug::sessionGraphics.width = a.width;
		RenderDebug::sessionGraphics.height = a.height;
		RenderDebug::sessionGraphics.renderScaleEffectivePercent = a.renderScaleEffectivePercent;
		RenderDebug::sessionGraphics.viewCount = a.viewCount;
		RenderDebug::sessionGraphics.colourFormat = a.colourFormat;

		RenderDebug::Check(compositeTarget.Create(a), "Create dual-layer composite target");
		RenderDebug::Check(androidgame::Initialise(a), "Initialize shared renderer");
		engineInitialized = true;
		ServerWorldRuntime::Initialize();
		DisableVrCullingForStudioViewer();
		st.JumpFlycamToArena(st.SelectedArena(), /*loadStreaming=*/false);
		auto buildEnvConfig = [&](const StudioState &s) {
			ServerWorldRuntime::EnvironmentConfig ec{};
			ec.hour = s.renderSettings.hour;
			ec.clock = s.renderSettings.clock;
			ec.weather = s.renderSettings.weather;
			ec.nextWeather = s.renderSettings.nextWeather;
			ec.weatherBlend = s.renderSettings.weatherBlend;
			ec.paused = s.renderSettings.paused;
			ec.traffic = s.renderSettings.traffic;
			ec.pedestrians = s.renderSettings.pedestrians;
			return ec;
		};
		ServerWorldRuntime::Reset(buildEnvConfig(st), st.flycam);
		DisableVrCullingForStudioViewer();
		CWeaponInfo::Initialise();
		st.JumpFlycamToArena(st.SelectedArena(), /*loadStreaming=*/true);
		LoadAllIslandBigBuildingsForStudio();

		Desktop::SetToolUi(DrawStudioUiCallback);

		if(opts.autoHost){
			if(st.StartServer()){
				if(opts.puppetSelfTest || opts.multiIslandTest){
					st.simulationSeconds = 45.0; // Exercise high CTimer (>45 s) immediately
					st.SpawnOrRemovePuppet();
					st.followPuppetPovPending = true;
				}
				for(int b = 0; b < std::clamp(opts.initialBots, 0, 8); ++b){
					st.SpawnSimBot(b == 0 ? SimVrBotBehavior::StreetDriverAndTraffic : SimVrBotBehavior::PatrolAndCombat);
				}
			}
		}

		auto prevClock = Clock::now();
		unsigned rendered = 0;
		const uint32_t minRunMs = opts.minSeconds > 0.0 ? static_cast<uint32_t>(opts.minSeconds * 1000.0) : 0u;
		auto shouldContinue = [&]() -> bool {
			if(platform::exitRequested() || Desktop::QuitRequested())
				return false;
			if(opts.frameLimit == 0 && minRunMs == 0u)
				return true;
			const bool framesDone = (opts.frameLimit == 0) || (rendered >= opts.frameLimit);
			const bool timeDone = (minRunMs == 0u) || (st.ServerClockMs() >= minRunMs);
			return !(framesDone && timeDone);
		};
		while(shouldContinue()){
			const auto frameStart = Clock::now();
			const double dt = std::clamp(
				std::chrono::duration<double>(frameStart - prevClock).count(), 0.001, 0.1);
			prevClock = frameStart;

			Desktop::Pump();
			// F1 / F2 map to Desktop::Settings().panel / statistics in DesktopWindow.cpp.
			st.showControlPanel = Desktop::Settings().panel;
			st.showSimPanel = Desktop::Settings().statistics;
			Desktop::BeginUi();

			const uint32_t nowMs = st.ServerClockMs();
			if(st.serverRunning && st.server){
				st.server->Step(nowMs);
				if(st.lanResponder.IsRunning())
					st.lanResponder.PollAndRespond(st.server->BuildDiscoveryBeacon());
				if(st.brokerClient.IsRunning()){
					st.brokerClient.Poll(nowMs);
					if(st.brokerIpBuf[0] != '\0' && nowMs - st.lastBrokerRegMs >= 5000u){
						st.lastBrokerRegMs = nowMs;
						st.brokerClient.SendRegister(
							st.brokerIpBuf, static_cast<uint16_t>(std::clamp(st.brokerPort, 1, 65535)),
							st.server->BuildDiscoveryBeacon(), st.brokerToken);
					}
				}
			}

			st.HandleInput(dt, nowMs);

			if(st.serverRunning && st.server){
				st.lastSyncReport = EvaluateEntitySyncSummary(*st.server, st.virtualPeers, nowMs);
			}

			if(st.showWorld || st.serverRunning){
				st.simulationSeconds += dt;
				if(st.showWorld){
					st.worldClearedOnce = false;
					st.activeLeftHmd = st.ResolveViewportCamera(st.leftCam, st.activeLeftHiddenPid);
					st.activeRightHmd = st.dualPov
						? st.ResolveViewportCamera(st.rightCam, st.activeRightHiddenPid)
						: st.activeLeftHmd;
				}else if(st.serverRunning && st.server){
					// Headless server simulation: anchor streaming & traffic around first connected player.
					SimulatedHmdCamera simCam = FromRenderDebugCam(st.flycam);
					for(const auto &row : st.server->GetScoreboard()){
						NetVrRigSnapshot rig{};
						if(st.server->GetLatestPlayerRig(row.playerId, rig)){
							simCam.eyePos = { rig.rootPos.x, rig.rootPos.y, rig.rootPos.z + 18.0f };
							break;
						}
					}
					st.activeLeftHmd = simCam;
				}

				if(st.serverRunning && st.server){
					st.Sync3dWorldProxies(float(dt));
					st.ManageNativePoliceAndHelis(nowMs);
				}

				st.ScrubOutOfBoundsEntities();

				// Multi-Anchor Server World Streaming (Decoupled ServerWorldRuntime):
				// - 0 connected players -> world stays DORMANT (observer camera never spawns peds/cars).
				// - Last player leaves  -> flush dynamic entities back to 0 and enter dormant idle.
				// - 1+ players          -> every cluster spawns full single-player street density.
				st.RefreshStreamingClusters();
				const bool hasActivePlayers = st.serverRunning && st.server && !st.activeStreamingClusters.empty();
				if(st.hadConnectedPlayers && !hasActivePlayers){
					st.DestroyWorldProxies();
					ServerWorldRuntime::FlushDynamicWorldToDormant();
				}
				st.hadConnectedPlayers = hasActivePlayers;
				st.activeStreamingClusterIdx = hasActivePlayers
					? st.multiAnchor.SelectActiveClusterIndex(st.activeStreamingClusters, nowMs)
					: -1;

				{
					// Stream static map geometry around the active player cluster AND (if 3D observer is open)
					// around the read-only observer camera so buildings stay loaded without spawning traffic there.
					if(hasActivePlayers && st.activeStreamingClusterIdx >= 0 &&
					   static_cast<size_t>(st.activeStreamingClusterIdx) < st.activeStreamingClusters.size()){
						const auto &ac = st.activeStreamingClusters[static_cast<size_t>(st.activeStreamingClusterIdx)];
						const CVector anchorPos(ac.center.x, ac.center.y, ac.center.z + 16.0f);
						if(st.activeStreamingClusters.size() <= 1u){
							const eLevelName anchorLvl = CTheZones::GetLevelFromPosition(&anchorPos);
							if(anchorLvl != LEVEL_GENERIC && anchorLvl != CGame::currLevel){
								CGame::currLevel = anchorLvl;
								CCollision::SortOutCollisionAfterLoad();
							}
						}
						static CVector lastStreamAnchor(0.0f, 0.0f, 0.0f);
						static bool hasStreamAnchor = false;
						const bool movedAnchor = !hasStreamAnchor || ((anchorPos - lastStreamAnchor).MagnitudeSqr() > 35.0f * 35.0f);
						if(movedAnchor){
							lastStreamAnchor = anchorPos;
							hasStreamAnchor = true;
							CStreaming::AddModelsToRequestList(anchorPos);
							if(nowMs - st.lastZoneStreamMs >= 250u || st.lastZoneStreamMs == 0u){
								st.lastZoneStreamMs = nowMs;
								CStreaming::StreamZoneModels(anchorPos);
							}
						}
					}
					if(st.showWorld){
						const CVector camPos(st.activeLeftHmd.eyePos.x, st.activeLeftHmd.eyePos.y, st.activeLeftHmd.eyePos.z);
						static CVector lastCamStreamPos(0.0f, 0.0f, 0.0f);
						static bool hasCamStream = false;
						if(!hasCamStream || (camPos - lastCamStreamPos).MagnitudeSqr() > 45.0f * 45.0f){
							lastCamStreamPos = camPos;
							hasCamStream = true;
							CStreaming::AddModelsToRequestList(camPos);
						}
					}
				}

				{
					// Protect live bridged entities across all active clusters from single-camera
					// CPopulation::ManagePopulation() / abandoned-zone culling while each cluster spawns.
					struct MultiAnchorBridgeGuard {
						struct SavedVeh { int32 ref; uint8 createdBy; int8 zoneLevel; };
						struct SavedPed { int32 ref; uint8 createdBy; int8 zoneLevel; };
						std::vector<SavedVeh> savedVehs;
						std::vector<SavedPed> savedPeds;

						MultiAnchorBridgeGuard(StudioState &s)
						{
							if(!s.serverRunning || !s.server || s.activeStreamingClusters.empty())
								return;
							CVehiclePool *vp = CPools::GetVehiclePool();
							CPedPool *pp = CPools::GetPedPool();
							const uint32 nowGameMs = CTimer::GetTimeInMilliseconds();
							auto protectPed = [&](CPed *p) {
								if(p == nil) return;
								const int32 pref = CPools::GetPedRef(p);
								if(pref < 0) return;
								savedPeds.push_back({ pref, p->CharCreatedBy, p->m_nZoneLevel });
								p->CharCreatedBy = MISSION_CHAR;
								p->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
								p->m_nExtendedRangeTimer = nowGameMs + 10000u;
							};
							if(vp != nil){
								savedVehs.reserve(s.bridgedNetToVehRef.size());
								for(const auto &kv : s.bridgedNetToVehRef){
									if(CVehicle *v = vp->GetAt(kv.second)){
										const CVector p = v->GetPosition();
										if(!ShouldPruneFromAllClusters({ p.x, p.y, p.z }, s.activeStreamingClusters, 235.0f)){
											savedVehs.push_back({ kv.second, v->VehicleCreatedBy, v->m_nZoneLevel });
											v->VehicleCreatedBy = MISSION_VEHICLE;
											v->m_nZoneLevel = static_cast<int8>(LEVEL_INDUSTRIAL);
											if(v->pDriver != nil)
												protectPed(v->pDriver);
											for(int32 j = 0; j < v->m_nNumMaxPassengers; ++j){
												if(v->pPassengers[j] != nil)
													protectPed(v->pPassengers[j]);
											}
										}
									}
								}
							}
							if(pp != nil){
								savedPeds.reserve(savedPeds.size() + s.bridgedNetToPedRef.size());
								for(const auto &kv : s.bridgedNetToPedRef){
									if(CPed *p = pp->GetAt(kv.second)){
										const CVector pos = p->GetPosition();
										const bool expiredCorpse = p->DyingOrDead() &&
											(nowGameMs - p->m_bloodyFootprintCountOrDeathTime > 12000u);
										if(!expiredCorpse &&
										   !ShouldPruneFromAllClusters({ pos.x, pos.y, pos.z }, s.activeStreamingClusters, 215.0f)){
											protectPed(p);
										}
									}
								}
							}
						}

						~MultiAnchorBridgeGuard()
						{
							if(CVehiclePool *vp = CPools::GetVehiclePool()){
								for(const auto &e : savedVehs){
									if(CVehicle *v = vp->GetAt(e.ref)){
										v->VehicleCreatedBy = e.createdBy;
										v->m_nZoneLevel = e.zoneLevel;
									}
								}
							}
							if(CPedPool *pp = CPools::GetPedPool()){
								for(const auto &e : savedPeds){
									if(CPed *p = pp->GetAt(e.ref)){
										p->CharCreatedBy = e.createdBy;
										p->m_nZoneLevel = e.zoneLevel;
									}
								}
							}
						}
					};

					std::vector<ServerWorldRuntime::SimClusterAnchor> simAnchors;
					if(hasActivePlayers){
						simAnchors.reserve(st.activeStreamingClusters.size());
						for(const auto &cl : st.activeStreamingClusters){
							ServerWorldRuntime::SimClusterAnchor a{};
							a.x = cl.center.x;
							a.y = cl.center.y;
							a.z = cl.center.z;
							a.allowTrafficSpawn = (cl.currentVehicles < cl.vehicleBudget);
							a.allowPedSpawn = (cl.currentPeds < cl.pedBudget);
							a.vehicleDeficit = (cl.vehicleBudget > cl.currentVehicles)
								? static_cast<uint16_t>(cl.vehicleBudget - cl.currentVehicles) : 0u;
							a.pedDeficit = (cl.pedBudget > cl.currentPeds)
								? static_cast<uint16_t>(cl.pedBudget - cl.currentPeds) : 0u;
							simAnchors.push_back(a);
						}
					}
					MultiAnchorBridgeGuard bridgeGuard(st);
					ServerWorldRuntime::StepSimulation(
						buildEnvConfig(st), st.simulationSeconds, dt,
						simAnchors.data(), simAnchors.size());
				}

				if(hasActivePlayers)
					st.BridgeStudioAmbientWorldToNetwork(nowMs);
			}

			if(st.showWorld){
				ServerWorldRuntime::ObserverRenderConfig obsRc{};
				obsRc.width = st.renderSettings.width;
				obsRc.height = st.renderSettings.height;
				obsRc.nearClip = st.renderSettings.nearClip;
				obsRc.farClip = st.renderSettings.farClip;
				auto renderPane = [&](int layerIdx, const SimulatedHmdCamera &cam, int hidePid) {
					CPed *hiddenPed = nil;
					bool prevVis = true;
					if(hidePid >= 0){
						auto it = st.avatarProxies.find(static_cast<uint8_t>(hidePid));
						if(it != st.avatarProxies.end() && it->second.ped != nil){
							hiddenPed = it->second.ped;
							prevVis = hiddenPed->bIsVisible;
							hiddenPed->bIsVisible = false;
						}
					}
					RenderDebug::Check(rw::vulkan::beginFrame(compositeTarget.image, compositeTarget.layerView[layerIdx]),
						"Begin studio frame");
					ServerWorldRuntime::RenderObserverView(ToRenderDebugCam(cam), obsRc);
					rw::vulkan::endFrame();
					if(hiddenPed != nil)
						hiddenPed->bIsVisible = prevVis;
				};

				renderPane(0, st.activeLeftHmd, st.activeLeftHiddenPid);
				if(st.dualPov){
					renderPane(1, st.activeRightHmd, st.activeRightHiddenPid);
				}
				Desktop::Settings().sideBySide = st.dualPov;
				Desktop::Settings().eye = 0;
				Desktop::Present(compositeTarget.image, compositeTarget.arrayView,
					compositeTarget.width, compositeTarget.height, 0.0f, 2);
			}else{
				// Headless-world mode: 0 3D scene draws per frame; present dark slate + ImGui dashboard.
				if(!st.worldClearedOnce){
					RenderDebug::Check(rw::vulkan::beginFrame(compositeTarget.image, compositeTarget.layerView[0]),
						"Clear studio backdrop");
					DoRWStuffStartOfFrame_Horizon(16, 20, 28, 10, 12, 18, 255);
					RwCameraEndUpdate(Scene.camera);
					rw::vulkan::endFrame();
					st.worldClearedOnce = true;
				}
				Desktop::Settings().sideBySide = false;
				Desktop::Settings().eye = 0;
				Desktop::Present(compositeTarget.image, compositeTarget.arrayView,
					compositeTarget.width, compositeTarget.height, 0.0f, 2);
			}

			Desktop::EndUi();
			st.lastFrameMs = std::chrono::duration<double, std::milli>(Clock::now() - frameStart).count();
			++rendered;
			if(!st.showWorld)
				std::this_thread::sleep_for(std::chrono::milliseconds(16));
		}

		if(opts.frameLimit > 0 || opts.minSeconds > 0.0){
			std::fprintf(stderr, "[NetStudio] frames=%u running=%d port=%u players=%zu maxEntityId=%u bridgedVeh=%zu bridgedPed=%zu status=\"%s\"\n",
				rendered,
				st.serverRunning ? 1 : 0,
				st.server ? unsigned(st.server->BoundPort()) : 0u,
				st.server ? st.server->ConnectedPlayerCount() : 0u,
				unsigned(st.maxObservedEntityId),
				st.bridgedNetToVehRef.size(),
				st.bridgedNetToPedRef.size(),
				st.statusBanner.c_str());
		}
		if(opts.multiIslandTest){
			st.RefreshStreamingClusters();
			std::fprintf(stderr, "[MultiIslandTest] frames=%u maxEntityId=%u bridgedVeh=%zu bridgedPed=%zu clusters=%zu",
				rendered,
				unsigned(st.maxObservedEntityId),
				st.bridgedNetToVehRef.size(),
				st.bridgedNetToPedRef.size(),
				st.activeStreamingClusters.size());
			for(size_t ci = 0; ci < st.activeStreamingClusters.size(); ++ci){
				const auto &c = st.activeStreamingClusters[ci];
				std::fprintf(stderr, " | C%zu(%s %up V:%u/%u P:%u/%u)",
					ci, LibertyIslandName(c.island), unsigned(c.playerCount),
					unsigned(c.currentVehicles), unsigned(c.vehicleBudget),
					unsigned(c.currentPeds), unsigned(c.pedBudget));
			}
			std::fprintf(stderr, "\n");
		}
		st.StopServer();
		Desktop::SetToolUi(nullptr);
		ServerWorldRuntime::Shutdown();
		androidgame::Shutdown();
		engineInitialized = false;
		compositeTarget.Destroy();
		Desktop::ShutdownGpu();
		gpu.Close();
		gStudio = nullptr;
		return 0;
	}catch(...){
		st.StopServer();
		Desktop::SetToolUi(nullptr);
		if(engineInitialized){
			ServerWorldRuntime::Shutdown();
			androidgame::Shutdown();
		}
		compositeTarget.Destroy();
		Desktop::ShutdownGpu();
		gpu.Close();
		gStudio = nullptr;
		throw;
	}
}

} // namespace NetStudio
