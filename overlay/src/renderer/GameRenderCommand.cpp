#include "common.h"

#include "Entity.h"
#include "Building.h"
#include "World.h"
#include "QuestVisualization.h"
#include "GameRenderCommand.h"
#ifdef RW_VULKAN
#include "ModelInfo.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "vulkan/rwvk.h"
#include "vulkan/DebugVisualization.h"
#if defined(GTA_VR_OCULUS) || defined(GTA_VR_WEAPONS)
#include "PlayerPed.h"
#include "PedModelInfo.h"
#ifdef PED_SKIN
#include "Bones.h"
#endif
#include "VrBodyIK.h"
#include "OculusVR.h"
#endif
#endif

#ifdef RW_D3D12
namespace rw { namespace d3d12 {
void setImmediate2DStrictDepth(bool32 enabled);
} }
#endif
#ifdef RW_VULKAN
namespace rw { namespace vulkan {
void setImmediate2DStrictDepth(bool32 enabled);
void setIm3DWater(bool32 water);
int32 setPhysicalScopeDrawRole(int32 role);
} }
#if defined(GTA_VR_OCULUS) || defined(GTA_VR_WEAPONS)
extern bool gVrCameraInsidePlayerHead;
extern bool gVrHidePlayerBody;
#endif
#endif

namespace GameRender
{
static CEntity *sActiveProfileEntity = nullptr;

#ifdef RW_VULKAN
static bool
StartsWithCI(const char *s, const char *prefix)
{
	if(!s || !prefix) return false;
	while(*prefix){
		unsigned char a = (unsigned char)*s++;
		unsigned char b = (unsigned char)*prefix++;
		if(a >= 'A' && a <= 'Z') a += 32;
		if(b >= 'A' && b <= 'Z') b += 32;
		if(a != b) return false;
	}
	return true;
}

static bool
IsClassicFoliageModel(int32 modelIndex, CBaseModelInfo *info)
{
	if(!info || modelIndex < 0 || modelIndex >= MODELINFOSIZE)
		return false;
	static uint8_t cachedFoliage[MODELINFOSIZE] = {};
	static const CBaseModelInfo *cachedFoliageInfo[MODELINFOSIZE] = {};
	static ModelSets::eModelSet cachedModelSet = ModelSets::MODEL_SET_COUNT;
	static bool cachedUpstate = false;
	const ModelSets::eModelSet activeSet = ModelSets::GetActive();
	const bool upstate = QuestUpstate::Active();
	if(cachedModelSet != activeSet || cachedUpstate != upstate){
		memset(cachedFoliage, 0, sizeof(cachedFoliage));
		memset(cachedFoliageInfo, 0, sizeof(cachedFoliageInfo));
		cachedModelSet = activeSet;
		cachedUpstate = upstate;
	}
	if(activeSet != ModelSets::MODEL_SET_CLASSIC &&
	   activeSet != ModelSets::MODEL_SET_MODERN)
		return false;
	if(cachedFoliageInfo[modelIndex] == info)
		return cachedFoliage[modelIndex] != 0;

	const char *name = info->GetModelName();
	bool match = false;
	if(name){
		match = StartsWithCI(name, "veg_tree") ||
		        StartsWithCI(name, "veg_bush") ||
		        StartsWithCI(name, "vegclubtree") ||
		        StartsWithCI(name, "vegpathtree") ||
		        StartsWithCI(name, "indtreepatch") ||
		        StartsWithCI(name, "treepatch") ||
		        StartsWithCI(name, "pinetree_");
		if(!match && upstate){
			match = StartsWithCI(name, "LOD_tree") ||
			        StartsWithCI(name, "LOD_fir_") ||
			        StartsWithCI(name, "ulv_tree") ||
			        StartsWithCI(name, "ulv_fir_") ||
			        StartsWithCI(name, "ulv_bush") ||
			        StartsWithCI(name, "ulv_flowerpatch") ||
			        QuestUpstate::HasTrait(modelIndex, "tree");
		}
	}
	cachedFoliage[modelIndex] = match ? 1 : 0;
	cachedFoliageInfo[modelIndex] = info;
	return match;
}
#endif

ProfileEntity::ProfileEntity(CEntity *entity){
	if(entity != nullptr && entity == sActiveProfileEntity){
		skipped = true;
		return;
	}
	previousEntity = sActiveProfileEntity;
	sActiveProfileEntity = entity;
#ifdef RW_VULKAN
	previousPedestrianRim=rw::vulkan::setPedestrianRimPass(entity && entity->IsPed())!=0;
	const bool isRoadBuilding=entity && entity->IsBuilding() &&
		!entity->bIsBIGBuilding && !entity->bDistanceFade;
	previousWetRoad=rw::vulkan::setWetRoadDraw(isRoadBuilding?1:0)!=0;
	const bool foliageCutout=rw::vulkan::getClassicFoliageCutoutEnabled();
	if(entity){
		CBaseModelInfo *info=CModelInfo::GetModelInfo(entity->GetModelIndex());
		const char *name=info?info->GetModelName():nullptr;
		const bool classicFoliage=foliageCutout && info &&
			entity->IsBuilding() && !entity->bDistanceFade &&
			!entity->bRenderDamaged && !entity->bRenderScorched &&
			IsClassicFoliageModel(entity->GetModelIndex(),info);
		const int entityClass=entity->IsBuilding()?0:entity->IsVehicle()?1:entity->IsPed()?2:entity->IsObject()?3:4;
		const uint32_t entityFlags=entity->bDistanceFade?DrawProfile::Distance:0;
		instanceActive=rw::vulkan::beginStaticInstanceEntity(entity->GetModelIndex(),
			entityClass,name,entityFlags,classicFoliage)!=0;
		if(rw::vulkan::gpuProfileSampling())active=rw::vulkan::beginGpuProfileEntity(entity->GetModelIndex(),
			entityClass,name,entityFlags)!=0;
	}
#else
	(void)entity;
#endif
}
ProfileEntity::~ProfileEntity(){
	if(skipped)
		return;
	sActiveProfileEntity = previousEntity;
#ifdef RW_VULKAN
	rw::vulkan::setPedestrianRimPass(previousPedestrianRim);
	rw::vulkan::setWetRoadDraw(previousWetRoad?1:0);
	if(active)rw::vulkan::endGpuProfileEntity();
	if(instanceActive)rw::vulkan::endStaticInstanceEntity();
#endif
}
namespace
{
#if defined(RW_VULKAN) && (defined(GTA_VR_OCULUS) || defined(GTA_VR_WEAPONS))
RwObject *
RenderSelfieAtomicCB(RwObject *object, void *)
{
	if(object && RwObjectGetType(object) == rpATOMIC &&
	   (RpAtomicGetFlags((RpAtomic *)object) & rpATOMICRENDER) != 0)
		RpAtomicRender((RpAtomic *)object);
	return object;
}
#endif

class RenderWareBackend : public IBackend
{
public:
	void DrawEntity(const EntityDrawCommand &command)
	{
		if(command.entity == nil || command.entity->m_rwObject == nil || !QuestVisualization::Visible(command.entity))
			return;
#ifdef RW_VULKAN
		if(!rw::vulkan::isSunShadowOnlyPass() &&
		   rw::vulkan::isGpuWorldOcclusionActive() &&
		   command.role == ENTITY_DRAW_WORLD &&
		   !command.entity->IsBuilding()){
			CEntity *e = command.entity;
			const bool isPlayerOrRide =
				(e == (CEntity *)FindPlayerPed()) ||
				(e == (CEntity *)FindPlayerVehicle());
			if(!isPlayerOrRide){
				const float r = e->GetBoundRadius();
				if(r > 0.0f && r < 250.0f){
					const CVector c = e->GetBoundCentre();
					const float minW[3] = { c.x - r, c.y - r, c.z - r };
					const float maxW[3] = { c.x + r, c.y + r, c.z + r };
					const float expand = (e->IsVehicle() || e->IsPed()) ? 1.5f : 0.35f;
					if(rw::vulkan::isWorldBoundsOccluded(minW, maxW, expand))
						return;
				}
			}
		}
#endif
		ProfileEntity profile(command.entity);
		bool handled = false;
#if defined(RW_VULKAN) && (defined(GTA_VR_OCULUS) || defined(GTA_VR_WEAPONS))
		if(rw::vulkan::isPdaCameraCaptureActive()) {
			CPlayerPed *player = FindPlayerPed();
			if(player != nil && command.entity == (CEntity *)player &&
			   ::gVrCameraInsidePlayerHead && !::gVrHidePlayerBody &&
			   !OculusVR::IsTrackedScopeOverlayActive() &&
			   !player->DyingOrDead() &&
			   !(player->bBodyPartJustCameOff && player->m_bodyPartBleeding == PED_HEAD) &&
			   !(player->bInVehicle && player->m_nPedState != PED_EXIT_CAR &&
			     player->m_nPedState != PED_DRAG_FROM_CAR && !player->bRenderPedInCar) &&
			   player->GetClump() != nil) {
#ifdef PED_SKIN
				if(IsClumpSkinned(player->GetClump())) {
					if(VrBodyIK::HasSelfieSkinnedPose(player)) {
						CPedModelInfo *mi = (CPedModelInfo *)CModelInfo::GetModelInfo(player->GetModelIndex());
						RpAtomic *detachedHead = mi ? mi->getHead() : nil;
						if(detachedHead == nil) {
							const int32 savedRole = rw::vulkan::setPhysicalScopeDrawRole(rw::vulkan::AUXILIARY_DRAW_EXCLUDE_PDA);
							command.entity->Render();
							if(VrBodyIK::BeginSelfieSkinnedPose(player)) {
								rw::vulkan::setPhysicalScopeDrawRole(rw::vulkan::AUXILIARY_DRAW_PDA_ONLY);
								RpClumpRender(player->GetClump());
								VrBodyIK::EndSelfieSkinnedPose(player);
							}
							rw::vulkan::setPhysicalScopeDrawRole(savedRole);
							handled = true;
						} else {
							command.entity->Render();
							if(VrBodyIK::BeginSelfieSkinnedPose(player)) {
								RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(player->GetClump());
								RwMatrix *mats = hier ? RpHAnimHierarchyGetMatrixArray(hier) : nil;
								int idx = hier ? RpHAnimIDGetIndex(hier, player->m_pFrames[PED_HEAD] ? player->m_pFrames[PED_HEAD]->nodeID : BONE_head) : -1;
								if(mats && idx >= 0) {
									RwFrame *hFrame = RpAtomicGetFrame(detachedHead);
									*RwFrameGetMatrix(hFrame) = mats[idx];
									RwFrameUpdateObjects(hFrame);
									const int32 savedRole = rw::vulkan::setPhysicalScopeDrawRole(rw::vulkan::AUXILIARY_DRAW_PDA_ONLY);
									RpAtomicRender(detachedHead);
									rw::vulkan::setPhysicalScopeDrawRole(savedRole);
								}
								VrBodyIK::EndSelfieSkinnedPose(player);
							}
							handled = true;
						}
					}
				} else
#endif
				{
					command.entity->Render();
					if(player->m_pFrames[PED_HEAD] && player->m_pFrames[PED_HEAD]->frame) {
						const int32 savedRole = rw::vulkan::setPhysicalScopeDrawRole(rw::vulkan::AUXILIARY_DRAW_PDA_ONLY);
						RwFrameForAllObjects(player->m_pFrames[PED_HEAD]->frame, RenderSelfieAtomicCB, nil);
						rw::vulkan::setPhysicalScopeDrawRole(savedRole);
					}
					handled = true;
				}
			}
		}
#endif
		if(!handled)
			command.entity->Render();
#if defined(RW_VULKAN) && (defined(GTA_VR_OCULUS) || defined(GTA_VR_WEAPONS))
		if(rw::vulkan::getSunShadowActiveRange() > 0.0f) {
			CPlayerPed *player = FindPlayerPed();
			if(player != nil && command.entity == (CEntity *)player &&
			   ::gVrCameraInsidePlayerHead &&
			   !player->DyingOrDead() &&
			   !(player->bInVehicle && player->m_nPedState != PED_EXIT_CAR &&
			     player->m_nPedState != PED_DRAG_FROM_CAR && !player->bRenderPedInCar) &&
			   player->GetClump() != nil) {
				const bool32 prevShadowOnly = rw::vulkan::setSunShadowOnlyPass(1);
				if(::gVrHidePlayerBody) {
					RpClumpRender(player->GetClump());
				} else if(!(player->bBodyPartJustCameOff && player->m_bodyPartBleeding == PED_HEAD)) {
#ifdef PED_SKIN
					if(IsClumpSkinned(player->GetClump())) {
						if(VrBodyIK::HasSelfieSkinnedPose(player)) {
							CPedModelInfo *mi = (CPedModelInfo *)CModelInfo::GetModelInfo(player->GetModelIndex());
							RpAtomic *detachedHead = mi ? mi->getHead() : nil;
							if(detachedHead == nil) {
								if(VrBodyIK::BeginSelfieSkinnedPose(player)) {
									RpClumpRender(player->GetClump());
									VrBodyIK::EndSelfieSkinnedPose(player);
								}
							} else if(VrBodyIK::BeginSelfieSkinnedPose(player)) {
								RpHAnimHierarchy *hier = GetAnimHierarchyFromSkinClump(player->GetClump());
								RwMatrix *mats = hier ? RpHAnimHierarchyGetMatrixArray(hier) : nil;
								int idx = hier ? RpHAnimIDGetIndex(hier, player->m_pFrames[PED_HEAD] ? player->m_pFrames[PED_HEAD]->nodeID : BONE_head) : -1;
								if(mats && idx >= 0) {
									RwFrame *hFrame = RpAtomicGetFrame(detachedHead);
									*RwFrameGetMatrix(hFrame) = mats[idx];
									RwFrameUpdateObjects(hFrame);
									RpAtomicRender(detachedHead);
								}
								VrBodyIK::EndSelfieSkinnedPose(player);
							}
						}
					} else
#endif
					if(player->m_pFrames[PED_HEAD] && player->m_pFrames[PED_HEAD]->frame) {
						RwFrameForAllObjects(player->m_pFrames[PED_HEAD]->frame, RenderSelfieAtomicCB, nil);
					}
				}
				rw::vulkan::setSunShadowOnlyPass(prevShadowOnly);
			}
		}
#endif
		QuestVisualization::Overlay(command.entity);
	}

	void DrawAtomic(const AtomicDrawCommand &command)
	{
#ifdef RW_VULKAN
        using namespace rw::vulkan::DebugVisualization;
        if((command.role==OBJECT_DRAW_WATER && (!Show(Water)||IsOverdraw())) ||
           (command.role==OBJECT_DRAW_SHADOW && (!Show(Shadows)||IsOverdraw())) ||
           (command.role==OBJECT_DRAW_SPECIAL_FX && (!Show(Particles)||IsOverdraw())) ||
           (command.role==OBJECT_DRAW_PED_LIMB && !Show(Pedestrians))) return;
#endif
		if(command.atomic){
#ifdef RW_VULKAN
			const bool32 previousRim=rw::vulkan::setPedestrianRimPass(command.role==OBJECT_DRAW_PED_LIMB);
			const int32 savedScopeRole = rw::vulkan::setPhysicalScopeDrawRole(
				command.role == OBJECT_DRAW_VR_WEAPON ? rw::vulkan::AUXILIARY_DRAW_VR_WEAPON :
				command.role == OBJECT_DRAW_PLAYER_PREVIEW ? 1 : 0);
			// The near water is not immediate-mode at all: the wavy and
			// mask patches are atomics. Without this hint the modern-water
			// path only ever touched the far flat sectors.
			rw::vulkan::setIm3DWater(
				command.role == OBJECT_DRAW_WATER);
#endif
			RpAtomicRender(command.atomic);
#ifdef RW_VULKAN
			rw::vulkan::setPedestrianRimPass(previousRim);
			rw::vulkan::setIm3DWater(0);
			rw::vulkan::setPhysicalScopeDrawRole(savedScopeRole);
#endif
		}
	}

	void DrawClump(const ClumpDrawCommand &command)
	{
#ifdef RW_VULKAN
        using namespace rw::vulkan::DebugVisualization;
        if((command.role==OBJECT_DRAW_WATER && (!Show(Water)||IsOverdraw())) ||
           (command.role==OBJECT_DRAW_SHADOW && (!Show(Shadows)||IsOverdraw())) ||
           (command.role==OBJECT_DRAW_SPECIAL_FX && (!Show(Particles)||IsOverdraw())) ||
           (command.role==OBJECT_DRAW_PED_LIMB && !Show(Pedestrians))) return;
#endif
#ifdef RW_VULKAN
		const int32 savedScopeRole = rw::vulkan::setPhysicalScopeDrawRole(
			command.role == OBJECT_DRAW_VR_WEAPON ? rw::vulkan::AUXILIARY_DRAW_VR_WEAPON :
			command.role == OBJECT_DRAW_PLAYER_PREVIEW ? 1 : 0);
#endif
		if(command.clump)
			RpClumpRender(command.clump);
#ifdef RW_VULKAN
		rw::vulkan::setPhysicalScopeDrawRole(savedScopeRole);
#endif
	}

	bool BeginImmediate3D(const Immediate3DBeginCommand &command)
	{
#ifdef RW_VULKAN
        using namespace rw::vulkan::DebugVisualization;
        const bool interfaceDraw=command.role>=IMMEDIATE3D_DRAW_VR_HAND;
        if((IsOverdraw() && !interfaceDraw) ||
           (command.role==IMMEDIATE3D_DRAW_WATER && !Show(Water)) ||
           ((command.role==IMMEDIATE3D_DRAW_EFFECT || command.role==IMMEDIATE3D_DRAW_WEATHER) && !Show(Particles)) ||
           (command.role==IMMEDIATE3D_DRAW_VEHICLE && !Show(Vehicles))) return false;
		// The backend's modern-water path needs to know which immediate
		// draws ARE the water; the role already says so.
		rw::vulkan::setIm3DWater(
			command.role == IMMEDIATE3D_DRAW_WATER);
		rw::vulkan::setPhysicalScopeDrawRole(
			command.role == IMMEDIATE3D_DRAW_VR_HAND_MESH ? rw::vulkan::AUXILIARY_DRAW_MIRROR_HAND :
			command.role == IMMEDIATE3D_DRAW_VR_SCOPE ? 2 :
			(command.role == IMMEDIATE3D_DRAW_VR_HAND ||
			 command.role == IMMEDIATE3D_DRAW_VR_LASER ? 1 : 0));
#endif
		const bool began = RwIm3DTransform(command.vertices,
			command.vertexCount, command.transform,
			command.flags) != nil;
#ifdef RW_VULKAN
		// A refused transform means EndImmediate3D never runs, so the
		// hint would stay set and colour whatever drew next as water.
		if(!began){
			rw::vulkan::setIm3DWater(0);
			rw::vulkan::setPhysicalScopeDrawRole(0);
		}
#endif
		return began;
	}

	bool DrawImmediate3DIndexed(const Immediate3DIndexedCommand &command)
	{
		return RwIm3DRenderIndexedPrimitive(command.primitiveType,
			command.indices, command.indexCount) != FALSE;
	}

	bool DrawImmediate3DLine(const Immediate3DLineCommand &command)
	{
		return RwIm3DRenderLine(command.firstVertex, command.secondVertex) != FALSE;
	}

	void EndImmediate3D(void)
	{
		RwIm3DEnd();
#ifdef RW_VULKAN
		rw::vulkan::setIm3DWater(0);
		rw::vulkan::setPhysicalScopeDrawRole(0);
#endif
	}

	bool DrawImmediate2D(const Immediate2DCommand &command)
	{
#ifdef RW_D3D12
		rw::d3d12::setImmediate2DStrictDepth(
			command.role == IMMEDIATE2D_DRAW_RADAR);
#endif
#ifdef RW_VULKAN
		rw::vulkan::setImmediate2DStrictDepth(
			command.role == IMMEDIATE2D_DRAW_RADAR);
#endif
		return RwIm2DRenderPrimitive(command.primitiveType, command.vertices,
			command.vertexCount) != FALSE;
	}

	bool DrawImmediate2DIndexed(const Immediate2DIndexedCommand &command)
	{
#ifdef RW_D3D12
		rw::d3d12::setImmediate2DStrictDepth(
			command.role == IMMEDIATE2D_DRAW_RADAR);
#endif
#ifdef RW_VULKAN
		rw::vulkan::setImmediate2DStrictDepth(
			command.role == IMMEDIATE2D_DRAW_RADAR);
#endif
		return RwIm2DRenderIndexedPrimitive(command.primitiveType, command.vertices,
			command.vertexCount, command.indices, command.indexCount) != FALSE;
	}
};

RenderWareBackend gRenderWareBackend;
IBackend *gBackend = &gRenderWareBackend;
}

void
SetBackend(IBackend *backend)
{
	gBackend = backend ? backend : &gRenderWareBackend;
}

IBackend *
GetBackend(void)
{
	return gBackend;
}

void
SubmitEntity(CEntity *entity, eEntityDrawRole role)
{
	EntityDrawCommand command = { entity, role };
	gBackend->DrawEntity(command);
}

void
SubmitAtomic(RpAtomic *atomic, eObjectDrawRole role)
{
	AtomicDrawCommand command = { atomic, role };
	gBackend->DrawAtomic(command);
}

void
SubmitClump(RpClump *clump, eObjectDrawRole role)
{
	ClumpDrawCommand command = { clump, role };
	gBackend->DrawClump(command);
}

bool
BeginImmediate3D(RwIm3DVertex *vertices, uint32 vertexCount, RwMatrix *transform,
	uint32 flags, eImmediate3DDrawRole role)
{
	Immediate3DBeginCommand command = { vertices, vertexCount, transform, flags, role };
	return gBackend->BeginImmediate3D(command);
}

bool
SubmitImmediate3DIndexed(RwPrimitiveType primitiveType, RwImVertexIndex *indices, int32 indexCount)
{
	Immediate3DIndexedCommand command = { primitiveType, indices, indexCount };
	return gBackend->DrawImmediate3DIndexed(command);
}

bool
SubmitImmediate3DLine(int32 firstVertex, int32 secondVertex)
{
	Immediate3DLineCommand command = { firstVertex, secondVertex };
	return gBackend->DrawImmediate3DLine(command);
}

void
EndImmediate3D(void)
{
	gBackend->EndImmediate3D();
}

bool
SubmitImmediate2D(RwPrimitiveType primitiveType, RwIm2DVertex *vertices, int32 vertexCount,
	eImmediate2DDrawRole role)
{
	Immediate2DCommand command = { primitiveType, vertices, vertexCount, role };
	return gBackend->DrawImmediate2D(command);
}

bool
SubmitImmediate2DIndexed(RwPrimitiveType primitiveType, RwIm2DVertex *vertices, int32 vertexCount,
	RwImVertexIndex *indices, int32 indexCount, eImmediate2DDrawRole role)
{
	Immediate2DIndexedCommand command = {
		primitiveType, vertices, vertexCount, indices, indexCount, role
	};
	return gBackend->DrawImmediate2DIndexed(command);
}
}
