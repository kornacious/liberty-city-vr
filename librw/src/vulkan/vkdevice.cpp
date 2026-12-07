#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <math.h>
#include <time.h>
#include <vector>
#include <new>

#include "../rwbase.h"
#include "../rwerror.h"
#include "../rwplg.h"
#include "../rwrender.h"
#include "../rwpipeline.h"
#include "../rwobjects.h"
#include "../rwengine.h"
#include "rwvk.h"
#include "rwvkimpl.h"
#include "DebugVisualization.h"
#include "NeoRim.h"
#include "PhysicalScopeMath.h"
#include "VehicleMirrorProjection.h"
#include "PostFxPolicy.h"

#define PLUGIN_ID ID_DRIVER

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

static const uint32_t kPostFxVertSpv[] =
#include "rw_postfx_vert.h"
;
static const uint32_t kPostFxFragSpv[] =
#include "rw_postfx_frag.h"
;
static const uint32_t kPostFxNativeFragSpv[] =
#include "rw_postfx_native_frag.h"
;
static const uint32_t kPostFxNativeFilteredFragSpv[] =
#include "rw_postfx_native_filtered_frag.h"
;
static const uint32_t kMotionFragSpv[] =
#include "rw_motion_frag.h"
;
static const uint32_t kSgsr2ConvertFragSpv[] =
#include "rw_sgsr2_convert_frag.h"
;
static const uint32_t kHizReduceCompSpv[] =
#include "rw_hiz_reduce_comp.h"
;
static const uint32_t kHizReduceMsaaCompSpv[] =
#include "rw_hiz_reduce_msaa_comp.h"
;
static const uint32_t kSpaceWarpFragSpv[] =
#include "rw_spacewarp_frag.h"
;
static const uint32_t kSpaceWarpMsaaFragSpv[] =
#include "rw_spacewarp_msaa_frag.h"
;
#endif

namespace rw {
namespace vulkan {

static bool32 gLastDeviceOpenRenderTargetFailure;
static bool32 gFxaaIntegerStencilEnabled=0,gFxaaIntegerStencilActive=0;
static bool32 gPlayerInVehicle=0;
void setFxaaIntegerStencilEnabled(bool32 value){gFxaaIntegerStencilEnabled=value!=0;}
bool32 getFxaaIntegerStencilEnabled(void){return gFxaaIntegerStencilEnabled;}
bool32 getFxaaIntegerStencilActive(void){return gFxaaIntegerStencilActive;}
void setPlayerInVehicle(bool32 inVehicle){gPlayerInVehicle=inVehicle!=0;}

#ifdef RW_VULKAN

Globals gvk;
RenderState gstate;

static FrameBeginStats gFrameBeginStats;
static uint64 gGpuEpoch=0,gGpuSourceId=0,gGpuSourceStartNs=0;
static bool32 gGpuRecordingActive=0;
static GpuPassProfile::Result gGpuPassResult;

void setGpuProfileFrame(uint64 frameId,uint64 startNs){gGpuSourceId=frameId;gGpuSourceStartNs=startNs;}
static void writeGpuPassMarker(int query){
	if(query>=0) vkCmdWriteTimestamp(gvk.frameCommands,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
		gvk.frames[gvk.activeFrame].timestampQueryPool,(uint32)query);
}
static bool32 gpuPassRecording(void){
	return gGpuRecordingActive && gvk.frameTimestampEnabled &&
		gvk.frames[gvk.activeFrame].gpuEpoch==gGpuEpoch && gvk.frames[gvk.activeFrame].gpuProfile.sampled;
}
bool32 gpuProfileSampling(void){return gpuPassRecording();}
void beginGpuProfilePass(uint32 pass){flushStaticInstances();if(gpuPassRecording()){staticReuseBoundary();writeGpuPassMarker(gvk.frames[gvk.activeFrame].gpuProfile.Begin(pass));}}
void endGpuProfilePass(uint32 pass){flushStaticInstances();if(gpuPassRecording()){staticReuseBoundary();writeGpuPassMarker(gvk.frames[gvk.activeFrame].gpuProfile.End(pass));}}
void countGpuProfileDraw(uint32 count,uint32 topology,uint32 flags){if(gpuPassRecording()){gvk.frames[gvk.activeFrame].gpuProfile.Draw(count,topology,flags);finishStaticReuseDraw();}}
bool32 beginGpuProfileEntity(int32 model,int32 entityClass,const char *name,uint32 flags){
	if(!gpuPassRecording())return 0;
	gvk.frames[gvk.activeFrame].gpuProfile.geometry.Begin(DrawProfile::Entity(model,entityClass,name,flags));
	return 1;
}
void endGpuProfileEntity(void){if(gpuPassRecording())gvk.frames[gvk.activeFrame].gpuProfile.geometry.End();}
bool32 getGpuPassProfile(GpuPassProfile::Result *out){
	if(out==nil)return 0;
	*out=gGpuPassResult;
	return gvk.frameTimestampEnabled && out->frameId!=0;
}

static double
frameBeginNowMs(void)
{
	return VulkanPlatform::milliseconds();
}

void resetFrameBeginStats(void) { gFrameBeginStats = {}; }
bool32 getFrameBeginStats(FrameBeginStats *out)
{
	if(out == nil) return 0;
	*out = gFrameBeginStats;
	return gFrameBeginStats.valid;
}

static VkRenderPass gScopeStorePass, gScopeLoadPass;
static VkImage gFullDensityFdmImage;
static VkDeviceMemory gFullDensityFdmMemory;
static VkImageView gFullDensityFdmView;
static bool32 gScopeWanted, gScopeCapture, gScopeFrameValid;
static bool32 gPdaCameraWanted, gPdaCameraCapture, gPdaCameraFrameValid;
static bool32 gPdaCameraCullPoseValid, gPdaCameraCullProjValid, gPdaCameraCullProjDirty;
static float32 gPdaCameraPosition[3], gPdaCameraRight[3], gPdaCameraUp[3], gPdaCameraForward[3];
static float32 gPdaCameraFov = 1.0f, gPdaCameraAspect = 16.0f / 9.0f;
static float32 gPdaCameraCullProj[16];
static float32 gPdaCameraCullPlanes[5][4];
static uint64 gFrameSubmitSerial = 0;
static bool32 gMirrorCollect, gMirrorHands;
static uint32 gMirrorFrame;
static constexpr int32 PdaCameraTargetIndex = WRIST_PANEL_COUNT+1;
static constexpr int32 MirrorTargetStart = WRIST_PANEL_COUNT+2;
static constexpr int32 PanelTargetCount = MirrorTargetStart+VEHICLE_MIRROR_COUNT*VEHICLE_MIRROR_RESOLUTION_COUNT;
static struct MirrorHistory {
	uint32 seen, updated;
	int32 target;
	bool32 ready;
} gMirrorHistory[VEHICLE_MIRROR_COUNT];
static struct MirrorView {
	bool32 valid, refresh;
	int32 target;
	float32 projection[16];
	float32 cullPlanes[6][4];
	float32 virtualEye[3];
	float32 direction[3];
} gMirrorViews[VEHICLE_MIRROR_COUNT];
bool32 physicalScopeCaptureActive(void){return gScopeCapture || gMirrorCollect || gPdaCameraCapture;}
bool32 fullSceneAuxiliaryCaptureActive(void){return gScopeCapture || gPdaCameraCapture;}

static int32 gScopeDrawRole;

bool32 auxiliaryCaptureNeedsAtomic(Atomic *atomic)
{
	if(gvk.wristPanelOffscreen || gScopeDrawRole == 1)
		return 0;
	if(gScopeDrawRole == AUXILIARY_DRAW_MIRROR_HAND)
		return (gMirrorHands || gPdaCameraCapture) ? 1 : 0;
	if(gScopeDrawRole == AUXILIARY_DRAW_VR_WEAPON)
		return gPdaCameraCapture ? 1 : 0;
	if(gScopeDrawRole == AUXILIARY_DRAW_PDA_ONLY)
		return 1;
	if(gScopeCapture || gPdaCameraCapture)
		return 1;
	if(!gMirrorCollect)
		return 0;
	if(atomic == nil)
		return 1;
	const Sphere *sphere = atomic->getWorldBoundingSphere();
	if(!sphere || sphere->radius <= 0.0f)
		return 1;
	float32 playSphere[4] = {0.0f, 0.0f, 0.0f, sphere->radius};
	for(int i = 0; i < 3; i++)
		playSphere[i] = gvk.worldToPlay[i]*sphere->center.x +
			gvk.worldToPlay[4+i]*sphere->center.y +
			gvk.worldToPlay[8+i]*sphere->center.z +
			gvk.worldToPlay[12+i];
	for(const auto &view : gMirrorViews)
		if(view.valid && view.refresh && VehicleMirrorProjection::sphereVisiblePlanes(view.cullPlanes, playSphere))
			return 1;
	return 0;
}

void beginVehicleMirrors(bool32 resetHistory)
{
	gMirrorCollect = gMirrorHands = 0;
	if(resetHistory) memset(gMirrorHistory, 0, sizeof(gMirrorHistory));
	for(auto &view : gMirrorViews) view.valid = 0;
}

void endVehicleMirrorCapture(void) { gMirrorCollect = 0; }

static bool32 ensurePdaCameraCullProjection(void)
{
	if(!gPdaCameraCapture || !gPdaCameraCullPoseValid) return 0;
	if(gPdaCameraCullProjDirty || !gPdaCameraCullProjValid){
		float32 cullPos[3] = {
			gPdaCameraPosition[0] - gPdaCameraForward[0] * 0.5f,
			gPdaCameraPosition[1] - gPdaCameraForward[1] * 0.5f,
			gPdaCameraPosition[2] - gPdaCameraForward[2] * 0.5f
		};
		const float32 cullFov = fminf(gPdaCameraFov + 0.35f, 2.40f);
		gPdaCameraCullProjValid = PhysicalScopeMath::projection(
			gPdaCameraCullProj, gvk.worldToPlay,
			cullPos, gPdaCameraRight, gPdaCameraUp, gPdaCameraForward,
			cullFov, gPdaCameraAspect);
		if(gPdaCameraCullProjValid)
			PhysicalScopeMath::extractPlanes(gPdaCameraCullProj, gPdaCameraCullPlanes);
		gPdaCameraCullProjDirty = 0;
	}
	return gPdaCameraCullProjValid;
}

bool32 isVehicleMirrorWorldSphereVisible(const float32 centre[3], float32 radius)
{
	const bool32 checkMirrors = gMirrorCollect != 0;
	const bool32 checkPda = gPdaCameraCapture && ensurePdaCameraCullProjection();
	if(!checkMirrors && !checkPda) return 0;
	float32 sphere[4] = {0.0f, 0.0f, 0.0f, radius};
	for(int i = 0; i < 3; i++)
		sphere[i] = gvk.worldToPlay[i]*centre[0] + gvk.worldToPlay[4+i]*centre[1] +
			gvk.worldToPlay[8+i]*centre[2] + gvk.worldToPlay[12+i];
	if(checkMirrors){
		for(const auto &view : gMirrorViews)
			if(view.valid && view.refresh && VehicleMirrorProjection::sphereVisiblePlanes(view.cullPlanes, sphere)) return 1;
	}
	if(checkPda){
		float32 pdaSphere[4] = {
			sphere[0], sphere[1], sphere[2], fmaxf(0.0f, radius) + 1.5f
		};
		if(PhysicalScopeMath::sphereVisiblePlanes(gPdaCameraCullPlanes, pdaSphere)) return 1;
	}
	return 0;
}
static float32 gScopePosition[3], gScopeRight[3], gScopeUp[3], gScopeForward[3];
static float32 gScopeFov, gScopeAspect;
struct ScopeDraw {
	VkPipeline pipeline;
	VkDescriptorSet texture;
	PushConstants push;
	VkBuffer vertices, indices;
	VkDeviceSize vertexOffset, indexOffset;
	uint32 count, first, boneOffset;
	bool32 skinned;
	float32 bounds[4]; // play-space sphere; negative radius = immediate geometry
	VkDescriptorSet neoTextures[2];
	bool32 excludePda;
};
static std::vector<ScopeDraw> gScopeWorldDraws, gScopeLensDraws, gMirrorHandDraws, gPdaWeaponDraws;

void setPhysicalScopeWanted(bool32 wanted) { gScopeWanted = wanted; }
int32 setPhysicalScopeDrawRole(int32 role)
{
	const int32 previous = gScopeDrawRole;
	gScopeDrawRole = role;
	return previous;
}
void setPhysicalScopeFrame(const float32 position[3], const float32 right[3],
    const float32 up[3], const float32 forward[3], float32 verticalFov, float32 aspect)
{
	if(!gScopeCapture) return;
	memcpy(gScopePosition, position, sizeof(gScopePosition));
	memcpy(gScopeRight, right, sizeof(gScopeRight));
	memcpy(gScopeUp, up, sizeof(gScopeUp));
	memcpy(gScopeForward, forward, sizeof(gScopeForward));
	gScopeFov = verticalFov;
	gScopeAspect = aspect;
	float32 test[16];
	gScopeFrameValid = PhysicalScopeMath::projection(test, gvk.worldToPlay,
		position, right, up, forward, verticalFov, aspect);
}
bool32 capturePhysicalScopeDraw(VkPipeline pipeline, VkDescriptorSet texture,
    const PushConstants &push, VkBuffer vertices, VkDeviceSize vertexOffset,
    VkBuffer indices, VkDeviceSize indexOffset, uint32 count, uint32 first,
    const uint32 *boneOffset, Atomic *atomic, const VkDescriptorSet *neoTextures)
{
	const bool32 hand = gScopeDrawRole == AUXILIARY_DRAW_MIRROR_HAND;
	const bool32 weapon = gScopeDrawRole == AUXILIARY_DRAW_VR_WEAPON;
	const bool32 pdaOnly = gScopeDrawRole == AUXILIARY_DRAW_PDA_ONLY;
	const bool32 excludePda = gScopeDrawRole == AUXILIARY_DRAW_EXCLUDE_PDA;
	if(gvk.wristPanelOffscreen || gScopeDrawRole == 1 ||
	   (hand ? !(gMirrorHands || gPdaCameraCapture) :
	    (weapon || pdaOnly) ? !gPdaCameraCapture : !physicalScopeCaptureActive()))
		return pdaOnly;
	if(gScopeDrawRole == 2 && !gScopeFrameValid)
		return 0;
	const bool32 lens = gScopeDrawRole == 2 && gScopeFrameValid;
	ScopeDraw draw = { pipeline, texture, push, vertices, indices,
		vertexOffset, indexOffset, count, first, boneOffset ? *boneOffset : 0,
		boneOffset != nil, {0.0f,0.0f,0.0f,-1.0f}, {VK_NULL_HANDLE, VK_NULL_HANDLE}, excludePda };
	if(neoTextures) memcpy(draw.neoTextures,neoTextures,sizeof(draw.neoTextures));
	if(atomic){
		const Sphere *sphere = atomic->getWorldBoundingSphere();
		if(sphere && sphere->radius > 0.0f){
			for(int i = 0; i < 3; i++)
				draw.bounds[i] = gvk.worldToPlay[i]*sphere->center.x+
					gvk.worldToPlay[4+i]*sphere->center.y+
					gvk.worldToPlay[8+i]*sphere->center.z+gvk.worldToPlay[12+i];
			draw.bounds[3] = sphere->radius;
		}
	}
	if(!hand && !weapon && !pdaOnly && !lens && !gScopeCapture && !gPdaCameraCapture &&
	   gMirrorCollect && draw.bounds[3] >= 0.0f){
		bool32 mirrorVisible = 0;
		for(const auto &view : gMirrorViews){
			if(view.valid && view.refresh && VehicleMirrorProjection::sphereVisiblePlanes(view.cullPlanes, draw.bounds)){
				mirrorVisible = 1;
				break;
			}
		}
		if(!mirrorVisible)
			return 0;
	}
	((weapon || pdaOnly) ? gPdaWeaponDraws : hand ? gMirrorHandDraws : lens ? gScopeLensDraws : gScopeWorldDraws).push_back(draw);
	return lens || pdaOnly;
}

struct RetiredBuffer
{
	VkBuffer buffer;
	VkDeviceMemory memory;
};

struct RetiredImage
{
	VkImageView view;
	VkImage image;
	VkDeviceMemory memory;
};

// These vectors deliberately live outside Globals. Globals is a C-style
// backend record that is cleared with memset when the OpenXR device closes.
static std::vector<RetiredBuffer> retiredBuffers[NUM_FRAME_CONTEXTS];
static std::vector<RetiredImage> retiredImages[NUM_FRAME_CONTEXTS];
// Streaming uploads are recorded while the main frame command buffer is open,
// then submitted immediately before it in the same batch. The frame fence
// therefore owns both their temporary resources and their command buffers.
static std::vector<VkCommandBuffer> frameUploadCommands[NUM_FRAME_CONTEXTS];
static VkCommandBuffer activeUploadCmd[NUM_FRAME_CONTEXTS];
static uint32 activeUploadOps[NUM_FRAME_CONTEXTS];
static constexpr uint32 MaxOpsPerUploadCmd = 256;

struct FrameStagingSlab
{
	VkBuffer buffer;
	VkDeviceMemory memory;
	uint8 *mapped;
	VkDeviceSize capacity;
	VkDeviceSize offset;
};
static FrameStagingSlab frameStaging[NUM_FRAME_CONTEXTS];

static bool32
closeActiveUploadCommand(uint32 frameIndex)
{
	VkCommandBuffer cmd = activeUploadCmd[frameIndex];
	if(cmd == VK_NULL_HANDLE)
		return 1;
	activeUploadCmd[frameIndex] = VK_NULL_HANDLE;
	activeUploadOps[frameIndex] = 0;
	if(vkEndCommandBuffer(cmd) != VK_SUCCESS){
		vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &cmd);
		return 0;
	}
	try {
		frameUploadCommands[frameIndex].push_back(cmd);
	} catch(const std::bad_alloc &) {
		vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &cmd);
		return 0;
	}
	return 1;
}

static uint32
retirementFrame(void)
{
	if(gvk.inFrame)
		return gvk.activeFrame;
	if(gvk.hasSubmittedFrame)
		return gvk.lastSubmittedFrame;
	return gvk.activeFrame;
}

void
retireBuffer(VkBuffer buffer, VkDeviceMemory memory)
{
	flushStaticInstances();
	if(buffer == VK_NULL_HANDLE && memory == VK_NULL_HANDLE)
		return;
	if(!gvk.initialised || (!gvk.inFrame && !gvk.hasSubmittedFrame)){
		if(buffer) vkDestroyBuffer(gvk.device, buffer, nil);
		if(memory) vkFreeMemory(gvk.device, memory, nil);
		return;
	}
	RetiredBuffer retired = { buffer, memory };
	retiredBuffers[retirementFrame()].push_back(retired);
}

void
retireImage(VkImageView view, VkImage image, VkDeviceMemory memory)
{
	flushStaticInstances();
	if(view == VK_NULL_HANDLE && image == VK_NULL_HANDLE &&
	   memory == VK_NULL_HANDLE)
		return;
	if(!gvk.initialised || (!gvk.inFrame && !gvk.hasSubmittedFrame)){
		if(view) vkDestroyImageView(gvk.device, view, nil);
		if(image) vkDestroyImage(gvk.device, image, nil);
		if(memory) vkFreeMemory(gvk.device, memory, nil);
		return;
	}
	RetiredImage retired = { view, image, memory };
	retiredImages[retirementFrame()].push_back(retired);
}

static std::vector<VkDescriptorSet> retiredDescriptorSets[NUM_FRAME_CONTEXTS];

void
retireTextureDescriptorSets(VkDescriptorSet *sets, uint32 count)
{
	uint32 live = 0;
	for(uint32 i = 0; i < count; i++)
		if(sets[i] != VK_NULL_HANDLE)
			live++;
	if(live == 0)
		return;
	if(!gvk.initialised || (!gvk.inFrame && !gvk.hasSubmittedFrame)){
		freeTextureDescriptorSets(sets, count);
		return;
	}
	std::vector<VkDescriptorSet> &queue =
		retiredDescriptorSets[retirementFrame()];
	for(uint32 i = 0; i < count; i++){
		if(sets[i] == VK_NULL_HANDLE)
			continue;
		queue.push_back(sets[i]);
		sets[i] = VK_NULL_HANDLE;
	}
}

static void
flushRetired(uint32 frameIndex)
{
	if(activeUploadCmd[frameIndex] != VK_NULL_HANDLE){
		vkEndCommandBuffer(activeUploadCmd[frameIndex]);
		vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &activeUploadCmd[frameIndex]);
		activeUploadCmd[frameIndex] = VK_NULL_HANDLE;
		activeUploadOps[frameIndex] = 0;
	}
	frameStaging[frameIndex].offset = 0;
	if(!frameUploadCommands[frameIndex].empty()){
		vkFreeCommandBuffers(gvk.device, gvk.commandPool,
		                     (uint32)frameUploadCommands[frameIndex].size(),
		                     frameUploadCommands[frameIndex].data());
		frameUploadCommands[frameIndex].clear();
	}

	for(size_t i = 0; i < retiredBuffers[frameIndex].size(); i++){
		const RetiredBuffer &retired = retiredBuffers[frameIndex][i];
		if(retired.buffer) vkDestroyBuffer(gvk.device, retired.buffer, nil);
		if(retired.memory) vkFreeMemory(gvk.device, retired.memory, nil);
	}
	retiredBuffers[frameIndex].clear();

	for(size_t i = 0; i < retiredImages[frameIndex].size(); i++){
		const RetiredImage &retired = retiredImages[frameIndex][i];
		if(retired.view) vkDestroyImageView(gvk.device, retired.view, nil);
		if(retired.image) vkDestroyImage(gvk.device, retired.image, nil);
		if(retired.memory) vkFreeMemory(gvk.device, retired.memory, nil);
	}
	retiredImages[frameIndex].clear();

	if(!retiredDescriptorSets[frameIndex].empty()){
		freeTextureDescriptorSets(retiredDescriptorSets[frameIndex].data(),
			(uint32)retiredDescriptorSets[frameIndex].size());
		retiredDescriptorSets[frameIndex].clear();
	}
}

// ---------------------------------------------------------------------------
// Shared helpers
// ---------------------------------------------------------------------------

bool32
findMemoryType(uint32 typeBits, VkMemoryPropertyFlags properties, uint32 *indexOut)
{
	for(uint32 i = 0; i < gvk.memoryProperties.memoryTypeCount; i++){
		if((typeBits & (1u << i)) == 0)
			continue;
		if((gvk.memoryProperties.memoryTypes[i].propertyFlags & properties) == properties){
			*indexOut = i;
			return 1;
		}
	}
	VKERR("no memory type for bits 0x%x properties 0x%x", typeBits, properties);
	return 0;
}

bool32
createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
             VkMemoryPropertyFlags properties, VkBuffer *bufferOut,
             VkDeviceMemory *memoryOut, VkMemoryPropertyFlags *actualPropertiesOut)
{
	VkBufferCreateInfo bufferInfo = {};
	bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	bufferInfo.size = size;
	bufferInfo.usage = usage;
	bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	if(vkCreateBuffer(gvk.device, &bufferInfo, nil, bufferOut) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements requirements;
	vkGetBufferMemoryRequirements(gvk.device, *bufferOut, &requirements);

	uint32 typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits, properties, &typeIndex)){
		vkDestroyBuffer(gvk.device, *bufferOut, nil);
		*bufferOut = VK_NULL_HANDLE;
		return 0;
	}

	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, memoryOut) != VK_SUCCESS){
		vkDestroyBuffer(gvk.device, *bufferOut, nil);
		*bufferOut = VK_NULL_HANDLE;
		return 0;
	}
	vkBindBufferMemory(gvk.device, *bufferOut, *memoryOut, 0);
	if(actualPropertiesOut)
		*actualPropertiesOut = gvk.memoryProperties.memoryTypes[typeIndex].propertyFlags;
	return 1;
}

VkCommandBuffer
beginOneShot(void)
{
	if(gvk.inFrame){
		VkCommandBuffer &shared = activeUploadCmd[gvk.activeFrame];
		if(shared != VK_NULL_HANDLE)
			return shared;
		VkCommandBufferAllocateInfo allocInfo = {};
		allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		allocInfo.commandPool = gvk.commandPool;
		allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		allocInfo.commandBufferCount = 1;
		if(vkAllocateCommandBuffers(gvk.device, &allocInfo, &shared) != VK_SUCCESS){
			shared = VK_NULL_HANDLE;
			return VK_NULL_HANDLE;
		}
		VkCommandBufferBeginInfo beginInfo = {};
		beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
		beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		if(vkBeginCommandBuffer(shared, &beginInfo) != VK_SUCCESS){
			vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &shared);
			shared = VK_NULL_HANDLE;
			return VK_NULL_HANDLE;
		}
		activeUploadOps[gvk.activeFrame] = 0;
		return shared;
	}

	VkCommandBufferAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
	allocInfo.commandPool = gvk.commandPool;
	allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocInfo.commandBufferCount = 1;

	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	if(vkAllocateCommandBuffers(gvk.device, &allocInfo, &commandBuffer) != VK_SUCCESS)
		return VK_NULL_HANDLE;

	VkCommandBufferBeginInfo beginInfo = {};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	if(vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS){
		vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &commandBuffer);
		return VK_NULL_HANDLE;
	}
	return commandBuffer;
}

bool32
endOneShot(VkCommandBuffer commandBuffer)
{
	if(commandBuffer == VK_NULL_HANDLE)
		return 0;
	if(gvk.inFrame && commandBuffer == activeUploadCmd[gvk.activeFrame]){
		if(++activeUploadOps[gvk.activeFrame] >= MaxOpsPerUploadCmd)
			return closeActiveUploadCommand(gvk.activeFrame);
		return 1;
	}
	if(vkEndCommandBuffer(commandBuffer) != VK_SUCCESS){
		vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &commandBuffer);
		return 0;
	}

	if(gvk.inFrame){
		// Do not submit (or wait) once for every streamed texture/mesh. endFrame
		// prepends all of these command buffers to the main frame in one batch;
		// its fence then provides an exact lifetime boundary for staging data.
		try {
			frameUploadCommands[gvk.activeFrame].push_back(commandBuffer);
		} catch(const std::bad_alloc &) {
			vkFreeCommandBuffers(gvk.device,gvk.commandPool,1,&commandBuffer);
			return 0;
		}
		return 1;
	}

	// Startup uploads have no later frame fence to inherit. Keep the
	// synchronous fallback for that uncommon path.
	VkSubmitInfo submit = {};
	submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &commandBuffer;
	const VkResult submitted =
		vkQueueSubmit(gvk.queue, 1, &submit, VK_NULL_HANDLE);
	if(submitted != VK_SUCCESS){
		VKERR("one-shot submit failed: %d", (int)submitted);
		vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &commandBuffer);
		return 0;
	}
	const VkResult waited=vkQueueWaitIdle(gvk.queue);
	vkFreeCommandBuffers(gvk.device, gvk.commandPool, 1, &commandBuffer);
	return waited==VK_SUCCESS;
}

bool32
allocateFrameStaging(VkDeviceSize size, VkDeviceSize alignment,
                     VkBuffer *bufferOut, VkDeviceSize *offsetOut,
                     void **mappedOut)
{
	if(!gvk.inFrame || size == 0 || size > 4u * 1024u * 1024u)
		return 0;
	const VkDeviceSize align = alignment < 16 ? 16 : alignment;
	FrameStagingSlab &slab = frameStaging[gvk.activeFrame];
	VkDeviceSize aligned = (slab.offset + (align - 1)) & ~(align - 1);
	if(slab.buffer == VK_NULL_HANDLE || aligned + size > slab.capacity){
		const VkDeviceSize minCap = 2u * 1024u * 1024u;
		const VkDeviceSize doubled = slab.capacity > 0 ? slab.capacity * 2 : minCap;
		const VkDeviceSize needed = size < minCap ? minCap : size;
		const VkDeviceSize newCap = doubled > needed ? doubled : needed;
		VkBuffer newBuf = VK_NULL_HANDLE;
		VkDeviceMemory newMem = VK_NULL_HANDLE;
		if(!createBuffer(newCap, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
		                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                 &newBuf, &newMem))
			return 0;
		void *newMapped = nil;
		if(vkMapMemory(gvk.device, newMem, 0, newCap, 0, &newMapped) != VK_SUCCESS || newMapped == nil){
			vkDestroyBuffer(gvk.device, newBuf, nil);
			vkFreeMemory(gvk.device, newMem, nil);
			return 0;
		}
		if(slab.buffer != VK_NULL_HANDLE){
			if(slab.mapped){
				vkUnmapMemory(gvk.device, slab.memory);
				slab.mapped = nil;
			}
			RetiredBuffer retired = { slab.buffer, slab.memory };
			retiredBuffers[gvk.activeFrame].push_back(retired);
		}
		slab.buffer = newBuf;
		slab.memory = newMem;
		slab.mapped = (uint8 *)newMapped;
		slab.capacity = newCap;
		slab.offset = 0;
		aligned = 0;
	}
	*bufferOut = slab.buffer;
	*offsetOut = aligned;
	*mappedOut = slab.mapped + aligned;
	slab.offset = aligned + size;
	return 1;
}

void
transitionImageLayout(VkCommandBuffer commandBuffer, VkImage image,
                      VkImageAspectFlags aspect, uint32 levelCount,
                      VkImageLayout from, VkImageLayout to)
{
	VkImageMemoryBarrier barrier = {};
	barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barrier.oldLayout = from;
	barrier.newLayout = to;
	barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = image;
	barrier.subresourceRange.aspectMask = aspect;
	barrier.subresourceRange.levelCount = levelCount;
	barrier.subresourceRange.layerCount = 1;

	VkPipelineStageFlags sourceStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	VkPipelineStageFlags destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT;

	if(from == VK_IMAGE_LAYOUT_UNDEFINED &&
	   to == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL){
		barrier.srcAccessMask = 0;
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	}else if(from == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL &&
	         to == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL){
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		sourceStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
		destinationStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	}else if(from == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
	         to == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL){
		barrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		sourceStage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	}

	vkCmdPipelineBarrier(commandBuffer, sourceStage, destinationStage, 0,
	                     0, nil, 0, nil, 1, &barrier);
}

bool32
deviceSupportsBC(void)
{
	return gvk.supportsBC;
}

// ---------------------------------------------------------------------------
// Attachments
// ---------------------------------------------------------------------------

static bool32
createDepthBuffer(FrameContext &frame)
{
	static const VkFormat candidates[] = {
		VK_FORMAT_D24_UNORM_S8_UINT,
		VK_FORMAT_D32_SFLOAT_S8_UINT,
		VK_FORMAT_D32_SFLOAT,
		VK_FORMAT_D16_UNORM,
	};
	if(gvk.depthFormat == VK_FORMAT_UNDEFINED){
		for(uint32 i = 0; i < sizeof(candidates)/sizeof(candidates[0]); i++){
			VkFormatProperties properties;
			vkGetPhysicalDeviceFormatProperties(
				gvk.physicalDevice, candidates[i], &properties);
			VkFormatFeatureFlags required =
				VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
			if(gvk.sgsrMode != SGSR_OFF)
				required |= VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
			if((properties.optimalTilingFeatures & required) == required){
				gvk.depthFormat = candidates[i];
				gvk.depthSampledSupported =
					(properties.optimalTilingFeatures &
					 VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0 ? 1 : 0;
				break;
			}
		}
	}
	if(gvk.depthFormat == VK_FORMAT_UNDEFINED){
		VKERR("no depth format supported");
		return 0;
	}

	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = gvk.depthFormat;
	imageInfo.extent.width = gvk.sceneWidth;
	imageInfo.extent.height = gvk.sceneHeight;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = gvk.sceneSamples;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	const bool32 sampledDepth = gvk.sgsrMode != SGSR_OFF || gvk.depthSampledSupported != 0;
	if(sampledDepth)
		imageInfo.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
	else
		imageInfo.usage |= VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &frame.depthImage) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.depthImage, &requirements);
	uint32 typeIndex = 0;
	const bool32 lazyDepth = !sampledDepth &&
		findMemoryType(requirements.memoryTypeBits,
			VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
			VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT, &typeIndex);
	if(!lazyDepth &&
	   !findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;

	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &frame.depthMemory) != VK_SUCCESS)
		return 0;
	vkBindImageMemory(gvk.device, frame.depthImage, frame.depthMemory, 0);

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = frame.depthImage;
	viewInfo.viewType = gvk.viewCount > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
	                                      : VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = gvk.depthFormat;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	return vkCreateImageView(gvk.device, &viewInfo, nil,
	                         &frame.depthView) == VK_SUCCESS;
}

static bool32
createSceneColour(FrameContext &frame)
{
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = gvk.colourFormat;
	imageInfo.extent.width = gvk.sceneWidth;
	imageInfo.extent.height = gvk.sceneHeight;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	// TRANSFER_SRC as well: the reduced copy the reflection samples is
	// blitted out of this image once the frame is finished.
	imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
	                  VK_IMAGE_USAGE_SAMPLED_BIT |
	                  VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil,
	                 &frame.sceneColourImage) != VK_SUCCESS){
		VKERR("failed to create post-FX scene colour image");
		return 0;
	}

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.sceneColourImage,
	                             &requirements);

	// FXAA samples neighbouring texels in a separate pass, so this image must
	// be backed by ordinary device-local memory rather than transient/lazy
	// tile storage.
	uint32 typeIndex = UINT32_MAX;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex)){
		vkDestroyImage(gvk.device, frame.sceneColourImage, nil);
		frame.sceneColourImage = VK_NULL_HANDLE;
		return 0;
	}

	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil,
	                    &frame.sceneColourMemory) != VK_SUCCESS){
		vkDestroyImage(gvk.device, frame.sceneColourImage, nil);
		frame.sceneColourImage = VK_NULL_HANDLE;
		return 0;
	}
	if(vkBindImageMemory(gvk.device, frame.sceneColourImage,
	                     frame.sceneColourMemory, 0) != VK_SUCCESS)
		return 0;

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = frame.sceneColourImage;
	// The post shader always uses sampler2DArray so gl_ViewIndex can select the
	// correct eye. A one-layer array is valid for the mono fallback too.
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	viewInfo.format = gvk.colourFormat;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	if(vkCreateImageView(gvk.device, &viewInfo, nil,
	                     &frame.sceneColourView) != VK_SUCCESS){
		VKERR("failed to create post-FX scene colour view");
		return 0;
	}
	return 1;
}

// How far down the finished frame is taken before the reflection block
// samples it, when the player has not chosen. One reads the frame
// itself and needs no copy at all, which is the default: reducing it
// was tried against the frame time and bought nothing, and the water
// mirror is the sharper for reading the full picture.
enum { SCENE_REFLECTION_DIVISOR = 1 };

// Decides how big the reduced copy is and whether it can be produced at all.
// A format that cannot be blitted with a linear filter leaves the reflection
// on the full image rather than losing it.
static void
chooseSceneReflectionSize(void)
{
	VkFormatProperties properties = {};
	vkGetPhysicalDeviceFormatProperties(gvk.physicalDevice,
	                                    gvk.colourFormat, &properties);
	const VkFormatFeatureFlags needed =
		VK_FORMAT_FEATURE_BLIT_SRC_BIT |
		VK_FORMAT_FEATURE_BLIT_DST_BIT |
		VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
	uint32 divisor = gvk.sceneReflectionDivisor;
	if(divisor != 1 && divisor != 2 && divisor != 4 && divisor != 8)
		divisor = SCENE_REFLECTION_DIVISOR;
	// A divisor of one is the reflection reading the frame itself, so
	// there is no copy to make and none to allocate.
	gvk.sceneReflectionBlit = divisor > 1 &&
		(properties.optimalTilingFeatures & needed) == needed;
	gvk.sceneReflectionWidth = gvk.sceneWidth/divisor;
	gvk.sceneReflectionHeight = gvk.sceneHeight/divisor;
	if(gvk.sceneReflectionWidth < 1)
		gvk.sceneReflectionWidth = 1;
	if(gvk.sceneReflectionHeight < 1)
		gvk.sceneReflectionHeight = 1;
	if(gvk.sceneReflectionBlit)
		VKLOG("reflection scene copy %ux%u from %ux%u (1/%u)",
		      gvk.sceneReflectionWidth, gvk.sceneReflectionHeight,
		      gvk.sceneWidth, gvk.sceneHeight, divisor);
	else
		VKLOG("reflection reads the full %ux%u frame (%s)",
		      gvk.sceneWidth, gvk.sceneHeight,
		      divisor == 1 ? "by request" : "format cannot blit");
}

static bool32
createSceneReflection(FrameContext &frame)
{
	if(!gvk.sceneReflectionBlit)
		return 1;
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = gvk.colourFormat;
	imageInfo.extent.width = gvk.sceneReflectionWidth;
	imageInfo.extent.height = gvk.sceneReflectionHeight;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
	                  VK_IMAGE_USAGE_SAMPLED_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil,
	                 &frame.sceneReflectionImage) != VK_SUCCESS){
		VKERR("failed to create reflection scene copy");
		return 0;
	}

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.sceneReflectionImage,
	                             &requirements);
	uint32 typeIndex = UINT32_MAX;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex)){
		vkDestroyImage(gvk.device, frame.sceneReflectionImage, nil);
		frame.sceneReflectionImage = VK_NULL_HANDLE;
		return 0;
	}
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil,
	                    &frame.sceneReflectionMemory) != VK_SUCCESS){
		vkDestroyImage(gvk.device, frame.sceneReflectionImage, nil);
		frame.sceneReflectionImage = VK_NULL_HANDLE;
		return 0;
	}
	if(vkBindImageMemory(gvk.device, frame.sceneReflectionImage,
	                     frame.sceneReflectionMemory, 0) != VK_SUCCESS)
		return 0;

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = frame.sceneReflectionImage;
	// Bound where the full-resolution scene used to be, so the shader still
	// declares a sampler2DArray and nothing there changes.
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	viewInfo.format = gvk.colourFormat;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	if(vkCreateImageView(gvk.device, &viewInfo, nil,
	                     &frame.sceneReflectionView) != VK_SUCCESS){
		VKERR("failed to create reflection scene copy view");
		return 0;
	}
	return 1;
}

// Reduces the finished frame into that copy. Runs after the world pass and
// before the post pass, while the scene image holds the world and nothing
// else. Returns true when it ran, which leaves the scene image in
// TRANSFER_SRC rather than COLOR_ATTACHMENT for the barrier that follows.
static bool32
reduceSceneForReflection(FrameContext &frame)
{
	if(!sceneReflectionsActive() || !gvk.sceneReflectionBlit)
		return 0;
	if(frame.sceneReflectionImage == VK_NULL_HANDLE){
		if(!createSceneReflection(frame))
			return 0;
	}

	VkImageMemoryBarrier barriers[2] = {};
	barriers[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barriers[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	barriers[0].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barriers[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barriers[0].image = frame.sceneColourImage;
	barriers[0].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	barriers[0].subresourceRange.levelCount = 1;
	barriers[0].subresourceRange.layerCount = gvk.viewCount;
	// The copy is overwritten whole, so its old contents are discarded; only
	// the previous frame's sampling of it has to have finished.
	barriers[1] = barriers[0];
	barriers[1].srcAccessMask = frame.sceneReflectionInitialised ?
		VK_ACCESS_SHADER_READ_BIT : 0;
	barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	barriers[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	barriers[1].image = frame.sceneReflectionImage;
	vkCmdPipelineBarrier(gvk.frameCommands,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
		VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT,
		0, 0, nil, 0, nil, 2, barriers);

	VkImageBlit blit = {};
	blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	blit.srcSubresource.layerCount = gvk.viewCount;
	blit.srcOffsets[1].x = (int32)gvk.sceneWidth;
	blit.srcOffsets[1].y = (int32)gvk.sceneHeight;
	blit.srcOffsets[1].z = 1;
	blit.dstSubresource = blit.srcSubresource;
	blit.dstOffsets[1].x = (int32)gvk.sceneReflectionWidth;
	blit.dstOffsets[1].y = (int32)gvk.sceneReflectionHeight;
	blit.dstOffsets[1].z = 1;
	vkCmdBlitImage(gvk.frameCommands,
		frame.sceneColourImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		frame.sceneReflectionImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
		1, &blit, VK_FILTER_LINEAR);

	VkImageMemoryBarrier readBarrier = barriers[1];
	readBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	readBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	readBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	readBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	vkCmdPipelineBarrier(gvk.frameCommands,
		VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		0, 0, nil, 0, nil, 1, &readBarrier);
	frame.sceneReflectionInitialised = 1;
	return 1;
}

static bool32
createSceneMsaaColour(FrameContext &frame)
{
	if(gvk.sceneSamples == VK_SAMPLE_COUNT_1_BIT)
		return 1;
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = gvk.colourFormat;
	imageInfo.extent = { gvk.sceneWidth, gvk.sceneHeight, 1 };
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = gvk.sceneSamples;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
	                  VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil,
	                 &frame.sceneMsaaImage) != VK_SUCCESS)
		return 0;
	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.sceneMsaaImage,
	                             &requirements);
	uint32 typeIndex = UINT32_MAX;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
	                   VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT, &typeIndex) &&
	   !findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil,
	                    &frame.sceneMsaaMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, frame.sceneMsaaImage,
	                     frame.sceneMsaaMemory, 0) != VK_SUCCESS)
		return 0;
	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = frame.sceneMsaaImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	viewInfo.format = gvk.colourFormat;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	return vkCreateImageView(gvk.device, &viewInfo, nil,
	                         &frame.sceneMsaaView) == VK_SUCCESS;
}

static bool32
createResolvedHistory(FrameContext &frame)
{
	if(gvk.sgsrMode != SGSR2_RESOLVED_TEMPORAL_V3 &&
	   gvk.sgsrMode != SGSR2_OFFICIAL_QUALITY)
		return 1;

	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = gvk.colourFormat;
	imageInfo.extent = { gvk.width, gvk.height, 1 };
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
	                  VK_IMAGE_USAGE_SAMPLED_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil,
	                 &frame.resolvedHistoryImage) != VK_SUCCESS){
		VKERR("failed to create resolved temporal history image");
		return 0;
	}

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.resolvedHistoryImage,
	                             &requirements);
	uint32 typeIndex = UINT32_MAX;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil,
	                    &frame.resolvedHistoryMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, frame.resolvedHistoryImage,
	                     frame.resolvedHistoryMemory, 0) != VK_SUCCESS)
		return 0;

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = frame.resolvedHistoryImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	viewInfo.format = gvk.colourFormat;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	return vkCreateImageView(gvk.device, &viewInfo, nil,
	                         &frame.resolvedHistoryView) == VK_SUCCESS;
}

static bool32
createSgsr2ConvertImage(FrameContext &frame)
{
	if(gvk.sgsrMode != SGSR2_OFFICIAL_QUALITY)
		return 1;
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = VK_FORMAT_R16G16B16A16_SFLOAT;
	imageInfo.extent = { gvk.sceneWidth, gvk.sceneHeight, 1 };
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
	                  VK_IMAGE_USAGE_SAMPLED_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil,
	                 &frame.sgsrConvertImage) != VK_SUCCESS)
		return 0;
	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.sgsrConvertImage,
	                             &requirements);
	uint32 typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil,
	                    &frame.sgsrConvertMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, frame.sgsrConvertImage,
	                     frame.sgsrConvertMemory, 0) != VK_SUCCESS)
		return 0;
	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = frame.sgsrConvertImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	viewInfo.format = VK_FORMAT_R16G16B16A16_SFLOAT;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	return vkCreateImageView(gvk.device, &viewInfo, nil,
	                         &frame.sgsrConvertView) == VK_SUCCESS;
}

static bool32
createMotionImage(FrameContext &frame)
{
	if(gvk.sgsrMode == SGSR_OFF)
		return 1;
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = gvk.motionFormat;
	imageInfo.extent = { gvk.sceneWidth, gvk.sceneHeight, 1 };
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
	                  VK_IMAGE_USAGE_SAMPLED_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &frame.motionImage) != VK_SUCCESS)
		return 0;
	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.motionImage, &requirements);
	uint32 typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil,
	                    &frame.motionMemory) != VK_SUCCESS)
		return 0;
	if(vkBindImageMemory(gvk.device, frame.motionImage,
	                     frame.motionMemory, 0) != VK_SUCCESS)
		return 0;
	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = frame.motionImage;
	viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	viewInfo.format = gvk.motionFormat;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	return vkCreateImageView(gvk.device, &viewInfo, nil,
	                         &frame.motionView) == VK_SUCCESS;
}

static bool32
createRenderPass(void)
{
	VkAttachmentDescription attachments[4] = {};
	const bool32 multisampled = gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	const uint32 baseAttachmentCount =
		(multisampled || gvk.sgsrMode != SGSR_OFF) ? 3u : 2u;
	const bool32 useFdm = gvk.fragmentDensityMapEnabled != 0;
	// World/HUD target. It is stored because the following post pass samples
	// neighbouring texels for FXAA.
	attachments[0].format = gvk.colourFormat;
	attachments[0].samples = gvk.sceneSamples;
	attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	attachments[0].storeOp = multisampled ? VK_ATTACHMENT_STORE_OP_DONT_CARE :
	                                      VK_ATTACHMENT_STORE_OP_STORE;
	attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	// beginFrame performs an explicit read->write transition. This is required
	// once the alternating frame slot also serves as temporal history for the
	// following submission; UNDEFINED here would discard it without ordering
	// the preceding fragment read.
	attachments[0].initialLayout = multisampled ? VK_IMAGE_LAYOUT_UNDEFINED :
	                                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	attachments[1].format = gvk.depthFormat;
	attachments[1].samples = gvk.sceneSamples;
	attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	// Nothing reads depth after the pass. Discarding it spares the tiler a
	// writeback of a full two-layer depth surface every single frame, which is
	// one of the larger easy wins on a mobile GPU.
	attachments[1].storeOp = gvk.sgsrMode != SGSR_OFF ?
		VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[1].finalLayout = gvk.sgsrMode != SGSR_OFF ?
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL :
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	if(multisampled){
		attachments[2].format = gvk.colourFormat;
		attachments[2].samples = VK_SAMPLE_COUNT_1_BIT;
		attachments[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		attachments[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		attachments[2].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		attachments[2].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		attachments[2].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		attachments[2].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	}else if(gvk.sgsrMode != SGSR_OFF){
		attachments[2].format = gvk.motionFormat;
		attachments[2].samples = VK_SAMPLE_COUNT_1_BIT;
		attachments[2].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		attachments[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		attachments[2].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		attachments[2].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		attachments[2].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		attachments[2].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	}

	VkAttachmentReference colourRefs[2] = {};
	colourRefs[0].attachment = 0;
	colourRefs[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	colourRefs[1].attachment = 2;
	colourRefs[1].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	VkAttachmentReference depthRef = {};
	depthRef.attachment = 1;
	depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VkSubpassDescription subpass = {};
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount =
		gvk.sgsrMode != SGSR_OFF ? 2 : 1;
	subpass.pColorAttachments = colourRefs;
	subpass.pDepthStencilAttachment = &depthRef;
	VkAttachmentReference resolveRef = {};
	if(multisampled){
		resolveRef.attachment = 2;
		resolveRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		subpass.pResolveAttachments = &resolveRef;
	}

	const uint32 viewMask = gvk.viewCount > 1 ? 0x3u : 0x1u;
	const uint32 correlationMask = viewMask;
	const uint32 viewMasks[1] = { viewMask };
	VkRenderPassMultiviewCreateInfo multiview = {};
	multiview.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
	multiview.subpassCount = 1;
	multiview.pViewMasks = viewMasks;
	multiview.correlationMaskCount = 1;
	multiview.pCorrelationMasks = &correlationMask;

	VkRenderPassFragmentDensityMapCreateInfoEXT fdmCreateInfo = {};
	if(useFdm){
		attachments[baseAttachmentCount].format = VK_FORMAT_R8G8_UNORM;
		attachments[baseAttachmentCount].samples = VK_SAMPLE_COUNT_1_BIT;
		attachments[baseAttachmentCount].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		attachments[baseAttachmentCount].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		attachments[baseAttachmentCount].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		attachments[baseAttachmentCount].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		attachments[baseAttachmentCount].initialLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
		attachments[baseAttachmentCount].finalLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
		fdmCreateInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT;
		fdmCreateInfo.fragmentDensityMapAttachment.attachment = baseAttachmentCount;
		fdmCreateInfo.fragmentDensityMapAttachment.layout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
		if(gvk.viewCount > 1)
			multiview.pNext = &fdmCreateInfo;
	}

	VkRenderPassCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	info.pNext = gvk.viewCount > 1 ? (const void *)&multiview :
		(useFdm ? (const void *)&fdmCreateInfo : nil);
	info.attachmentCount = baseAttachmentCount + (useFdm ? 1u : 0u);
	info.pAttachments = attachments;
	info.subpassCount = 1;
	info.pSubpasses = &subpass;
	if(vkCreateRenderPass(gvk.device, &info, nil, &gvk.renderPass) != VK_SUCCESS)
		return 0;
	// Compatible render pass that stores depth for the GPU Hi-Z compute
	// reduction when WorldOcclusion is enabled.
	if(gvk.sgsrMode == SGSR_OFF){
		const VkAttachmentStoreOp prevDepthStore = attachments[1].storeOp;
		const VkImageLayout prevDepthFinal = attachments[1].finalLayout;
		attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		if(vkCreateRenderPass(gvk.device, &info, nil, &gvk.hizDepthStorePass) != VK_SUCCESS)
			gvk.hizDepthStorePass = VK_NULL_HANDLE;
		attachments[1].storeOp = prevDepthStore;
		attachments[1].finalLayout = prevDepthFinal;
	}
	// Compatible passes keep the existing scene pipelines. Only scope frames
	// store tile depth/MSAA colour, then load them to draw the completed lens.
	attachments[0].storeOp = attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	if(vkCreateRenderPass(gvk.device, &info, nil, &gScopeStorePass) != VK_SUCCESS)
		return 0;
	for(uint32 i = 0; i < baseAttachmentCount; i++){
		attachments[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		attachments[i].initialLayout = attachments[i].finalLayout;
	}
	if(vkCreateRenderPass(gvk.device, &info, nil, &gScopeLoadPass) != VK_SUCCESS)
		return 0;

	// V3 writes the same resolve pass to the OpenXR target and to a private
	// unfiltered temporal-history attachment. Older modes keep the exact
	// single-target render pass they used before.
	const bool32 resolvedHistory =
		gvk.sgsrMode == SGSR2_RESOLVED_TEMPORAL_V3 ||
		gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY;
	const uint32 postBaseAttachmentCount = resolvedHistory ? 2u : 1u;
	VkAttachmentDescription destinations[3] = {};
	destinations[0].format = gvk.colourFormat;
	destinations[0].samples = VK_SAMPLE_COUNT_1_BIT;
	destinations[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	destinations[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	destinations[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	destinations[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	destinations[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	destinations[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	if(resolvedHistory){
		destinations[1] = destinations[0];
		destinations[1].initialLayout =
			VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		destinations[1].finalLayout =
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	}
	VkAttachmentReference destinationRefs[2] = {};
	destinationRefs[0].attachment = 0;
	destinationRefs[0].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	destinationRefs[1].attachment = 1;
	destinationRefs[1].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	VkSubpassDescription postSubpass = {};
	postSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	postSubpass.colorAttachmentCount = postBaseAttachmentCount;
	postSubpass.pColorAttachments = destinationRefs;
	VkRenderPassMultiviewCreateInfo postMultiview = multiview;
	postMultiview.pNext = nil;
	VkRenderPassFragmentDensityMapCreateInfoEXT postFdmCreateInfo = {};
	if(useFdm){
		destinations[postBaseAttachmentCount].format = VK_FORMAT_R8G8_UNORM;
		destinations[postBaseAttachmentCount].samples = VK_SAMPLE_COUNT_1_BIT;
		destinations[postBaseAttachmentCount].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		destinations[postBaseAttachmentCount].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		destinations[postBaseAttachmentCount].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		destinations[postBaseAttachmentCount].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		destinations[postBaseAttachmentCount].initialLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
		destinations[postBaseAttachmentCount].finalLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
		postFdmCreateInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT;
		postFdmCreateInfo.fragmentDensityMapAttachment.attachment = postBaseAttachmentCount;
		postFdmCreateInfo.fragmentDensityMapAttachment.layout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
		if(gvk.viewCount > 1)
			postMultiview.pNext = &postFdmCreateInfo;
	}
	VkRenderPassCreateInfo postInfo = {};
	postInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	postInfo.pNext = gvk.viewCount > 1 ? (const void *)&postMultiview :
		(useFdm ? (const void *)&postFdmCreateInfo : nil);
	postInfo.attachmentCount = postBaseAttachmentCount + (useFdm ? 1u : 0u);
	postInfo.pAttachments = destinations;
	postInfo.subpassCount = 1;
	postInfo.pSubpasses = &postSubpass;
	if(vkCreateRenderPass(gvk.device, &postInfo, nil,
	                      &gvk.postFxRenderPass) != VK_SUCCESS){
		vkDestroyRenderPass(gvk.device, gvk.renderPass, nil);
		gvk.renderPass = VK_NULL_HANDLE;
		return 0;
	}

	if(gvk.sgsrMode != SGSR_OFF){
		VkAttachmentDescription motion = {};
		motion.format = gvk.motionFormat;
		motion.samples = VK_SAMPLE_COUNT_1_BIT;
		motion.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		motion.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		motion.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		motion.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		motion.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		motion.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		VkAttachmentReference motionRef = {};
		motionRef.attachment = 0;
		motionRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		VkSubpassDescription motionSubpass = {};
		motionSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		motionSubpass.colorAttachmentCount = 1;
		motionSubpass.pColorAttachments = &motionRef;
		VkRenderPassMultiviewCreateInfo motionMultiview = multiview;
		motionMultiview.pNext = nil;
		VkRenderPassCreateInfo motionInfo = {};
		motionInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
		motionInfo.pNext = gvk.viewCount > 1 ? &motionMultiview : nil;
		motionInfo.attachmentCount = 1;
		motionInfo.pAttachments = &motion;
		motionInfo.subpassCount = 1;
		motionInfo.pSubpasses = &motionSubpass;
		if(vkCreateRenderPass(gvk.device, &motionInfo, nil,
		                      &gvk.motionRenderPass) != VK_SUCCESS)
			return 0;
	}
	if(gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY){
		VkAttachmentDescription convert = {};
		convert.format = VK_FORMAT_R16G16B16A16_SFLOAT;
		convert.samples = VK_SAMPLE_COUNT_1_BIT;
		convert.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		convert.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		convert.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		convert.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		convert.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		convert.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		VkAttachmentReference convertRef = {};
		convertRef.attachment = 0;
		convertRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		VkSubpassDescription convertSubpass = {};
		convertSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		convertSubpass.colorAttachmentCount = 1;
		convertSubpass.pColorAttachments = &convertRef;
		VkRenderPassMultiviewCreateInfo convertMultiview = multiview;
		convertMultiview.pNext = nil;
		VkRenderPassCreateInfo convertInfo = {};
		convertInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
		convertInfo.pNext = gvk.viewCount > 1 ? &convertMultiview : nil;
		convertInfo.attachmentCount = 1;
		convertInfo.pAttachments = &convert;
		convertInfo.subpassCount = 1;
		convertInfo.pSubpasses = &convertSubpass;
		if(vkCreateRenderPass(gvk.device, &convertInfo, nil,
		                      &gvk.sgsrConvertRenderPass) != VK_SUCCESS)
			return 0;
	}
	return 1;
}

static VkShaderModule
createPostFxModule(const uint32_t *code, size_t byteSize)
{
	VkShaderModuleCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	info.codeSize = byteSize;
	info.pCode = code;

	VkShaderModule module = VK_NULL_HANDLE;
	if(vkCreateShaderModule(gvk.device, &info, nil, &module) != VK_SUCCESS)
		VKERR("failed to create post-FX shader module");
	return module;
}

static bool32
createFullDensityFdm(void)
{
	if(!gvk.fragmentDensityMapEnabled)
		return 1;
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = VK_FORMAT_R8G8_UNORM;
	imageInfo.extent = { 64, 64, 1 };
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_FRAGMENT_DENSITY_MAP_BIT_EXT |
	                  VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &gFullDensityFdmImage) != VK_SUCCESS)
		return 0;
	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, gFullDensityFdmImage, &requirements);
	uint32 typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &gFullDensityFdmMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, gFullDensityFdmImage, gFullDensityFdmMemory, 0) != VK_SUCCESS)
		return 0;
	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = gFullDensityFdmImage;
	viewInfo.viewType = gvk.viewCount > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = VK_FORMAT_R8G8_UNORM;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	if(vkCreateImageView(gvk.device, &viewInfo, nil, &gFullDensityFdmView) != VK_SUCCESS)
		return 0;
	VkCommandBuffer cmd = beginOneShot();
	if(cmd == VK_NULL_HANDLE)
		return 0;
	VkImageSubresourceRange range = {};
	range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	range.levelCount = 1;
	range.layerCount = gvk.viewCount;
	VkImageMemoryBarrier toClear = {};
	toClear.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	toClear.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	toClear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toClear.image = gFullDensityFdmImage;
	toClear.subresourceRange = range;
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
	                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
	                     0, nil, 0, nil, 1, &toClear);
	VkClearColorValue fullDensity = { { 1.0f, 1.0f, 1.0f, 1.0f } };
	vkCmdClearColorImage(cmd, gFullDensityFdmImage,
	                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
	                     &fullDensity, 1, &range);
	VkImageMemoryBarrier toFdm = {};
	toFdm.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	toFdm.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	toFdm.dstAccessMask = VK_ACCESS_FRAGMENT_DENSITY_MAP_READ_BIT_EXT;
	toFdm.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	toFdm.newLayout = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT;
	toFdm.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toFdm.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toFdm.image = gFullDensityFdmImage;
	toFdm.subresourceRange = range;
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
	                     VK_PIPELINE_STAGE_FRAGMENT_DENSITY_PROCESS_BIT_EXT, 0,
	                     0, nil, 0, nil, 1, &toFdm);
	return endOneShot(cmd);
}

static void
destroyFullDensityFdm(void)
{
	if(gFullDensityFdmView){
		vkDestroyImageView(gvk.device, gFullDensityFdmView, nil);
		gFullDensityFdmView = VK_NULL_HANDLE;
	}
	if(gFullDensityFdmImage){
		vkDestroyImage(gvk.device, gFullDensityFdmImage, nil);
		gFullDensityFdmImage = VK_NULL_HANDLE;
	}
	if(gFullDensityFdmMemory){
		vkFreeMemory(gvk.device, gFullDensityFdmMemory, nil);
		gFullDensityFdmMemory = VK_NULL_HANDLE;
	}
}

static void
destroyHizCompute(void)
{
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		FrameContext &frame = gvk.frames[i];
		if(frame.hizMapped && frame.hizMemory){
			vkUnmapMemory(gvk.device, frame.hizMemory);
			frame.hizMapped = nil;
		}
		if(frame.hizBuffer){
			vkDestroyBuffer(gvk.device, frame.hizBuffer, nil);
			frame.hizBuffer = VK_NULL_HANDLE;
		}
		if(frame.hizMemory){
			vkFreeMemory(gvk.device, frame.hizMemory, nil);
			frame.hizMemory = VK_NULL_HANDLE;
		}
		frame.hizDescriptor = VK_NULL_HANDLE;
		frame.hizValid = 0;
		frame.hizRecorded = 0;
	}
	if(gvk.hizPipeline){
		vkDestroyPipeline(gvk.device, gvk.hizPipeline, nil);
		gvk.hizPipeline = VK_NULL_HANDLE;
	}
	if(gvk.hizPipelineLayout){
		vkDestroyPipelineLayout(gvk.device, gvk.hizPipelineLayout, nil);
		gvk.hizPipelineLayout = VK_NULL_HANDLE;
	}
	if(gvk.hizDescriptorPool){
		vkDestroyDescriptorPool(gvk.device, gvk.hizDescriptorPool, nil);
		gvk.hizDescriptorPool = VK_NULL_HANDLE;
	}
	if(gvk.hizDescriptorLayout){
		vkDestroyDescriptorSetLayout(gvk.device, gvk.hizDescriptorLayout, nil);
		gvk.hizDescriptorLayout = VK_NULL_HANDLE;
	}
	if(gvk.hizSampler){
		vkDestroySampler(gvk.device, gvk.hizSampler, nil);
		gvk.hizSampler = VK_NULL_HANDLE;
	}
}

static bool32
createHizCompute(void)
{
	if(!gvk.depthSampledSupported || gvk.hizDepthStorePass == VK_NULL_HANDLE || gvk.viewCount > 2)
		return 1;
	VkSamplerCreateInfo samplerInfo = {};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_NEAREST;
	samplerInfo.minFilter = VK_FILTER_NEAREST;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	if(vkCreateSampler(gvk.device, &samplerInfo, nil, &gvk.hizSampler) != VK_SUCCESS){
		destroyHizCompute();
		return 1;
	}
	VkDescriptorSetLayoutBinding bindings[2] = {};
	bindings[0].binding = 0;
	bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	bindings[0].descriptorCount = 1;
	bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	bindings[1].binding = 1;
	bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	bindings[1].descriptorCount = 1;
	bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	VkDescriptorSetLayoutCreateInfo layoutInfo = {};
	layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	layoutInfo.bindingCount = 2;
	layoutInfo.pBindings = bindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &layoutInfo, nil, &gvk.hizDescriptorLayout) != VK_SUCCESS){
		destroyHizCompute();
		return 1;
	}
	VkDescriptorPoolSize poolSizes[2] = {
		{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NUM_FRAME_CONTEXTS },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NUM_FRAME_CONTEXTS }
	};
	VkDescriptorPoolCreateInfo poolInfo = {};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = NUM_FRAME_CONTEXTS;
	poolInfo.poolSizeCount = 2;
	poolInfo.pPoolSizes = poolSizes;
	if(vkCreateDescriptorPool(gvk.device, &poolInfo, nil, &gvk.hizDescriptorPool) != VK_SUCCESS){
		destroyHizCompute();
		return 1;
	}
	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(int32) * 4 + sizeof(float32) * 4;
	VkPipelineLayoutCreateInfo plInfo = {};
	plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	plInfo.setLayoutCount = 1;
	plInfo.pSetLayouts = &gvk.hizDescriptorLayout;
	plInfo.pushConstantRangeCount = 1;
	plInfo.pPushConstantRanges = &pushRange;
	if(vkCreatePipelineLayout(gvk.device, &plInfo, nil, &gvk.hizPipelineLayout) != VK_SUCCESS){
		destroyHizCompute();
		return 1;
	}
	const bool32 msaa = gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	VkShaderModule compModule = createPostFxModule(
		msaa ? kHizReduceMsaaCompSpv : kHizReduceCompSpv,
		msaa ? sizeof(kHizReduceMsaaCompSpv) : sizeof(kHizReduceCompSpv));
	if(compModule == VK_NULL_HANDLE){
		destroyHizCompute();
		return 1;
	}
	VkComputePipelineCreateInfo pipeInfo = {};
	pipeInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	pipeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	pipeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	pipeInfo.stage.module = compModule;
	pipeInfo.stage.pName = "main";
	pipeInfo.layout = gvk.hizPipelineLayout;
	const VkResult pipeRes = vkCreateComputePipelines(
		gvk.device, VK_NULL_HANDLE, 1, &pipeInfo, nil, &gvk.hizPipeline);
	vkDestroyShaderModule(gvk.device, compModule, nil);
	if(pipeRes != VK_SUCCESS){
		destroyHizCompute();
		return 1;
	}
	const VkDeviceSize bufferSize = (VkDeviceSize)(64u * 64u * 2u * sizeof(float32));
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		FrameContext &frame = gvk.frames[i];
		VkBufferCreateInfo bufInfo = {};
		bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
		bufInfo.size = bufferSize;
		bufInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
		bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		if(vkCreateBuffer(gvk.device, &bufInfo, nil, &frame.hizBuffer) != VK_SUCCESS){
			destroyHizCompute();
			return 1;
		}
		VkMemoryRequirements req;
		vkGetBufferMemoryRequirements(gvk.device, frame.hizBuffer, &req);
		uint32 typeIndex = 0;
		if(!findMemoryType(req.memoryTypeBits,
		                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
		                   VK_MEMORY_PROPERTY_HOST_CACHED_BIT, &typeIndex) &&
		   !findMemoryType(req.memoryTypeBits,
		                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &typeIndex)){
			destroyHizCompute();
			return 1;
		}
		VkMemoryAllocateInfo allocInfo = {};
		allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
		allocInfo.allocationSize = req.size;
		allocInfo.memoryTypeIndex = typeIndex;
		void *mapped = nil;
		if(vkAllocateMemory(gvk.device, &allocInfo, nil, &frame.hizMemory) != VK_SUCCESS ||
		   vkBindBufferMemory(gvk.device, frame.hizBuffer, frame.hizMemory, 0) != VK_SUCCESS ||
		   vkMapMemory(gvk.device, frame.hizMemory, 0, bufferSize, 0, &mapped) != VK_SUCCESS){
			destroyHizCompute();
			return 1;
		}
		frame.hizMapped = (float32 *)mapped;
		VkDescriptorSetAllocateInfo dsAlloc = {};
		dsAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		dsAlloc.descriptorPool = gvk.hizDescriptorPool;
		dsAlloc.descriptorSetCount = 1;
		dsAlloc.pSetLayouts = &gvk.hizDescriptorLayout;
		if(vkAllocateDescriptorSets(gvk.device, &dsAlloc, &frame.hizDescriptor) != VK_SUCCESS){
			destroyHizCompute();
			return 1;
		}
		VkDescriptorImageInfo depthInfo = {};
		depthInfo.sampler = gvk.hizSampler;
		depthInfo.imageView = frame.depthView;
		depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		VkDescriptorBufferInfo outInfo = {};
		outInfo.buffer = frame.hizBuffer;
		outInfo.offset = 0;
		outInfo.range = bufferSize;
		VkWriteDescriptorSet writes[2] = {};
		writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[0].dstSet = frame.hizDescriptor;
		writes[0].dstBinding = 0;
		writes[0].descriptorCount = 1;
		writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[0].pImageInfo = &depthInfo;
		writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[1].dstSet = frame.hizDescriptor;
		writes[1].dstBinding = 1;
		writes[1].descriptorCount = 1;
		writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		writes[1].pBufferInfo = &outInfo;
		vkUpdateDescriptorSets(gvk.device, 2, writes, 0, nil);
	}
	VKLOG("GPU Hi-Z occlusion compute ready (64x64x%u, msaa=%d)", gvk.viewCount, (int)msaa);
	return 1;
}

static bool32
createSceneFramebufferWithFdm(FrameContext &frame, VkImageView foveationView,
                              VkFramebuffer *outFramebuffer)
{
	const uint32 baseCount =
		(gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT ||
		 gvk.sgsrMode != SGSR_OFF) ? 3u : 2u;
	VkImageView attachments[4] = {
		gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT ? frame.sceneMsaaView :
			frame.sceneColourView,
		frame.depthView,
		gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT ? frame.sceneColourView :
			frame.motionView,
		VK_NULL_HANDLE
	};
	uint32 attachmentCount = baseCount;
	if(gvk.fragmentDensityMapEnabled){
		if(foveationView == VK_NULL_HANDLE)
			return 0;
		attachments[baseCount] = foveationView;
		attachmentCount = baseCount + 1u;
	}
	VkFramebufferCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	info.renderPass = gvk.renderPass;
	info.attachmentCount = attachmentCount;
	info.pAttachments = attachments;
	info.width = gvk.sceneWidth;
	info.height = gvk.sceneHeight;
	// Multiview derives the layers from the render-pass view mask.
	info.layers = 1;
	return vkCreateFramebuffer(gvk.device, &info, nil,
	                           outFramebuffer) == VK_SUCCESS;
}

static bool32
createSceneFramebuffer(FrameContext &frame)
{
	if(gvk.fragmentDensityMapEnabled)
		return 1;
	return createSceneFramebufferWithFdm(frame, VK_NULL_HANDLE, &frame.sceneFramebuffer);
}

static bool32
createMotionFramebuffer(FrameContext &frame)
{
	if(gvk.sgsrMode == SGSR_OFF)
		return 1;
	VkFramebufferCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	info.renderPass = gvk.motionRenderPass;
	info.attachmentCount = 1;
	info.pAttachments = &frame.motionView;
	info.width = gvk.sceneWidth;
	info.height = gvk.sceneHeight;
	info.layers = 1;
	return vkCreateFramebuffer(gvk.device, &info, nil,
	                           &frame.motionFramebuffer) == VK_SUCCESS;
}

static bool32
createSgsr2ConvertFramebuffer(FrameContext &frame)
{
	if(gvk.sgsrMode != SGSR2_OFFICIAL_QUALITY)
		return 1;
	VkFramebufferCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	info.renderPass = gvk.sgsrConvertRenderPass;
	info.attachmentCount = 1;
	info.pAttachments = &frame.sgsrConvertView;
	info.width = gvk.sceneWidth;
	info.height = gvk.sceneHeight;
	info.layers = 1;
	return vkCreateFramebuffer(gvk.device, &info, nil,
	                           &frame.sgsrConvertFramebuffer) == VK_SUCCESS;
}

static bool32
createPostFxResources(void)
{
	VkSamplerCreateInfo samplerInfo = {};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_LINEAR;
	samplerInfo.minFilter = VK_FILTER_LINEAR;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.minLod = 0.0f;
	samplerInfo.maxLod = 0.0f;
	if(vkCreateSampler(gvk.device, &samplerInfo, nil,
	                   &gvk.postFxSampler) != VK_SUCCESS){
		VKERR("failed to create post-FX sampler");
		return 0;
	}

	VkDescriptorSetLayoutBinding inputBindings[6] = {};
	for(uint32 binding = 0; binding < 3; binding++){
		inputBindings[binding].binding = binding;
		inputBindings[binding].descriptorType =
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		inputBindings[binding].descriptorCount = 1;
		inputBindings[binding].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	}
	inputBindings[3].binding = 3;
	inputBindings[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	inputBindings[3].descriptorCount = 1;
	inputBindings[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	inputBindings[4].binding = 4;
	inputBindings[4].descriptorType =
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	inputBindings[4].descriptorCount = 1;
	inputBindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

	inputBindings[5]=inputBindings[4];inputBindings[5].binding=5;
	VkDescriptorSetLayoutCreateInfo descriptorLayoutInfo = {};
	descriptorLayoutInfo.sType =
		VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	descriptorLayoutInfo.bindingCount = 6;
	descriptorLayoutInfo.pBindings = inputBindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &descriptorLayoutInfo, nil,
	                               &gvk.postFxDescriptorLayout) != VK_SUCCESS){
		VKERR("failed to create post-FX descriptor layout");
		return 0;
	}

	VkDescriptorPoolSize poolSizes[2] = {};
	poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	poolSizes[0].descriptorCount = NUM_FRAME_CONTEXTS*5;
	poolSizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	poolSizes[1].descriptorCount = NUM_FRAME_CONTEXTS;
	VkDescriptorPoolCreateInfo poolInfo = {};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = NUM_FRAME_CONTEXTS;
	poolInfo.poolSizeCount = 2;
	poolInfo.pPoolSizes = poolSizes;
	if(vkCreateDescriptorPool(gvk.device, &poolInfo, nil,
	                          &gvk.postFxDescriptorPool) != VK_SUCCESS){
		VKERR("failed to create post-FX descriptor pool");
		return 0;
	}

	VkDescriptorSetAllocateInfo descriptorInfo = {};
	descriptorInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	descriptorInfo.descriptorPool = gvk.postFxDescriptorPool;
	descriptorInfo.descriptorSetCount = NUM_FRAME_CONTEXTS;
	VkDescriptorSetLayout descriptorLayouts[NUM_FRAME_CONTEXTS];
	VkDescriptorSet descriptorSets[NUM_FRAME_CONTEXTS];
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++)
		descriptorLayouts[i] = gvk.postFxDescriptorLayout;
	descriptorInfo.pSetLayouts = descriptorLayouts;
	if(vkAllocateDescriptorSets(gvk.device, &descriptorInfo,
	                            descriptorSets) != VK_SUCCESS){
		VKERR("failed to allocate post-FX descriptor set");
		return 0;
	}

	VkDescriptorImageInfo imageDescriptors[NUM_FRAME_CONTEXTS][5] = {};
	VkDescriptorBufferInfo bufferDescriptors[NUM_FRAME_CONTEXTS] = {};
	VkWriteDescriptorSet writes[NUM_FRAME_CONTEXTS][6] = {};
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		gvk.frames[i].postFxDescriptor = descriptorSets[i];
		imageDescriptors[i][0].sampler = gvk.postFxSampler;
		imageDescriptors[i][0].imageView = gvk.frames[i].sceneColourView;
		imageDescriptors[i][0].imageLayout =
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		// Binding 1 is always valid. OFF points it at the ordinary scene image;
		// MOTION DEBUG points at the private RG16F vector image.
		imageDescriptors[i][1].sampler = gvk.postFxSampler;
		imageDescriptors[i][1].imageView =
			gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY ?
			gvk.frames[i].sgsrConvertView :
			(gvk.frames[i].motionView ? gvk.frames[i].motionView :
			 gvk.frames[i].sceneColourView);
		imageDescriptors[i][1].imageLayout =
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		imageDescriptors[i][2].sampler = gvk.motionDepthSampler;
		imageDescriptors[i][2].imageView = gvk.frames[i].depthView;
		imageDescriptors[i][2].imageLayout =
			VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		// Frame contexts rotate 0/1. The other slot therefore contains the
		// immediately preceding submitted scene and remains alive until this
		// queue submission has finished sampling it.
		const uint32 historyIndex =
			(i+NUM_FRAME_CONTEXTS-1)%NUM_FRAME_CONTEXTS;
		imageDescriptors[i][3].sampler = gvk.postFxSampler;
		imageDescriptors[i][3].imageView =
			(gvk.sgsrMode == SGSR2_RESOLVED_TEMPORAL_V3 ||
			 gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY) ?
			gvk.frames[historyIndex].resolvedHistoryView :
			gvk.frames[historyIndex].sceneColourView;
		imageDescriptors[i][3].imageLayout =
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		for(uint32 binding = 0; binding < 3; binding++){
			writes[i][binding].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			writes[i][binding].dstSet = descriptorSets[i];
			writes[i][binding].dstBinding = binding;
			writes[i][binding].descriptorCount = 1;
			writes[i][binding].descriptorType =
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			writes[i][binding].pImageInfo = &imageDescriptors[i][binding];
		}
		bufferDescriptors[i].buffer = gvk.frames[i].motionBuffer;
		bufferDescriptors[i].offset = 0;
		bufferDescriptors[i].range = sizeof(MotionUniformData);
		writes[i][3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[i][3].dstSet = descriptorSets[i];
		writes[i][3].dstBinding = 3;
		writes[i][3].descriptorCount = 1;
		writes[i][3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		writes[i][3].pBufferInfo = &bufferDescriptors[i];
		writes[i][4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[i][4].dstSet = descriptorSets[i];
		writes[i][4].dstBinding = 4;
		writes[i][4].descriptorCount = 1;
		writes[i][4].descriptorType =
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[i][4].pImageInfo = &imageDescriptors[i][3];
		imageDescriptors[i][4]=imageDescriptors[i][3];imageDescriptors[i][4].imageView=getFallbackTextureView();
		writes[i][5]=writes[i][4];writes[i][5].dstBinding=5;writes[i][5].pImageInfo=&imageDescriptors[i][4];
	}
	vkUpdateDescriptorSets(gvk.device, NUM_FRAME_CONTEXTS*6,
	                      &writes[0][0], 0, nil);

	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(PostFxPushConstants);

	VkPipelineLayoutCreateInfo pipelineLayoutInfo = {};
	pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pipelineLayoutInfo.setLayoutCount = 1;
	pipelineLayoutInfo.pSetLayouts = &gvk.postFxDescriptorLayout;
	pipelineLayoutInfo.pushConstantRangeCount = 1;
	pipelineLayoutInfo.pPushConstantRanges = &pushRange;
	if(vkCreatePipelineLayout(gvk.device, &pipelineLayoutInfo, nil,
	                          &gvk.postFxPipelineLayout) != VK_SUCCESS){
		VKERR("failed to create post-FX pipeline layout");
		return 0;
	}

	VkShaderModule vertexModule =
		createPostFxModule(kPostFxVertSpv, sizeof(kPostFxVertSpv));
	VkShaderModule fragmentModule =
		createPostFxModule(kPostFxFragSpv, sizeof(kPostFxFragSpv));
	if(vertexModule == VK_NULL_HANDLE || fragmentModule == VK_NULL_HANDLE){
		if(vertexModule) vkDestroyShaderModule(gvk.device, vertexModule, nil);
		if(fragmentModule) vkDestroyShaderModule(gvk.device, fragmentModule, nil);
		return 0;
	}

	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vertexModule;
	stages[0].pName = "main";
	stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = fragmentModule;
	stages[1].pName = "main";

	VkPipelineVertexInputStateCreateInfo vertexInput = {};
	vertexInput.sType =
		VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
	inputAssembly.sType =
		VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

	VkPipelineViewportStateCreateInfo viewportState = {};
	viewportState.sType =
		VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewportState.viewportCount = 1;
	viewportState.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rasteriser = {};
	rasteriser.sType =
		VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rasteriser.polygonMode = VK_POLYGON_MODE_FILL;
	rasteriser.cullMode = VK_CULL_MODE_NONE;
	rasteriser.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rasteriser.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo multisample = {};
	multisample.sType =
		VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

	VkPipelineDepthStencilStateCreateInfo depthStencil = {};
	depthStencil.sType =
		VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	depthStencil.depthTestEnable = VK_FALSE;
	depthStencil.depthWriteEnable = VK_FALSE;

	VkPipelineColorBlendAttachmentState blendAttachments[2] = {};
	blendAttachments[0].blendEnable = VK_FALSE;
	blendAttachments[0].colorWriteMask =
		VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
		VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	blendAttachments[1] = blendAttachments[0];
	VkPipelineColorBlendStateCreateInfo colourBlend = {};
	colourBlend.sType =
		VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	colourBlend.attachmentCount =
		(gvk.sgsrMode == SGSR2_RESOLVED_TEMPORAL_V3 ||
		 gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY) ? 2 : 1;
	colourBlend.pAttachments = blendAttachments;

	const VkDynamicState dynamicStates[2] = {
		VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
	};
	VkPipelineDynamicStateCreateInfo dynamicState = {};
	dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamicState.dynamicStateCount = 2;
	dynamicState.pDynamicStates = dynamicStates;

	VkGraphicsPipelineCreateInfo pipelineInfo = {};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pipelineInfo.stageCount = 2;
	pipelineInfo.pStages = stages;
	pipelineInfo.pVertexInputState = &vertexInput;
	pipelineInfo.pInputAssemblyState = &inputAssembly;
	pipelineInfo.pViewportState = &viewportState;
	pipelineInfo.pRasterizationState = &rasteriser;
	pipelineInfo.pMultisampleState = &multisample;
	pipelineInfo.pDepthStencilState = &depthStencil;
	pipelineInfo.pColorBlendState = &colourBlend;
	pipelineInfo.pDynamicState = &dynamicState;
	pipelineInfo.layout = gvk.postFxPipelineLayout;
	pipelineInfo.renderPass = gvk.postFxRenderPass;
	pipelineInfo.subpass = 0;

	const VkResult pipelineResult =
		vkCreateGraphicsPipelines(gvk.device, VK_NULL_HANDLE, 1,
		                          &pipelineInfo, nil, &gvk.postFxPipeline);
	// Optional native-size path. Keep the general pipeline as a fallback if
	// the driver cannot create this variant. Both use the same layout and
	// draw constants; the small module cannot reference temporal resources.
	if(pipelineResult == VK_SUCCESS && colourBlend.attachmentCount == 1){
		for(unsigned variant=0;variant<2;++variant){
			const bool integer=variant!=0;
			VkPipeline *target=integer?&gvk.postFxNativePipeline:&gvk.postFxNativeFilteredPipeline;
			VkShaderModule nativeModule = createPostFxModule(
				integer?kPostFxNativeFragSpv:kPostFxNativeFilteredFragSpv,
				integer?sizeof(kPostFxNativeFragSpv):sizeof(kPostFxNativeFilteredFragSpv));
			if(nativeModule != VK_NULL_HANDLE){
				stages[1].module = nativeModule;
				if(vkCreateGraphicsPipelines(gvk.device, VK_NULL_HANDLE, 1,
					&pipelineInfo, nil, target) != VK_SUCCESS){
					*target = VK_NULL_HANDLE;
					VKERR("native post-FX variant %u unavailable",variant);
				}
				vkDestroyShaderModule(gvk.device, nativeModule, nil);
			}
		}
	}
	vkDestroyShaderModule(gvk.device, vertexModule, nil);
	vkDestroyShaderModule(gvk.device, fragmentModule, nil);
	if(pipelineResult != VK_SUCCESS){
		VKERR("failed to create post-FX graphics pipeline");
		return 0;
	}

	VKLOG("sampled multiview FXAA/post-FX resolve enabled%s",
	      gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY ?
	      " (official Qualcomm SGSR2 Quality)" :
	      (gvk.sgsrMode == SGSR2_RESOLVED_TEMPORAL_V3 ?
	       " (stable resolved history)" : ""));
	return 1;
}

static bool32
createMotionResources(void)
{
	// The small temporal UBO and depth sampler are kept in every mode because
	// the shared post shader declares them. The full-resolution RG16F image is
	// still debug-only, and normal gameplay never writes depth back to memory.
	VkSamplerCreateInfo samplerInfo = {};
	samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	samplerInfo.magFilter = VK_FILTER_NEAREST;
	samplerInfo.minFilter = VK_FILTER_NEAREST;
	samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	samplerInfo.minLod = 0.0f;
	samplerInfo.maxLod = 0.0f;
	if(vkCreateSampler(gvk.device, &samplerInfo, nil,
	                   &gvk.motionDepthSampler) != VK_SUCCESS)
		return 0;
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		FrameContext &frame = gvk.frames[i];
		VkBufferCreateInfo bufferInfo = {};
		bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
		bufferInfo.size = sizeof(MotionUniformData);
		bufferInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
		bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		if(vkCreateBuffer(gvk.device, &bufferInfo, nil,
		                  &frame.motionBuffer) != VK_SUCCESS)
			return 0;
		VkMemoryRequirements requirements;
		vkGetBufferMemoryRequirements(gvk.device, frame.motionBuffer,
		                              &requirements);
		uint32 memoryType = 0;
		if(!findMemoryType(requirements.memoryTypeBits,
		                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
		                   &memoryType))
			return 0;
		VkMemoryAllocateInfo allocInfo = {};
		allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
		allocInfo.allocationSize = requirements.size;
		allocInfo.memoryTypeIndex = memoryType;
		if(vkAllocateMemory(gvk.device, &allocInfo, nil,
		                    &frame.motionBufferMemory) != VK_SUCCESS ||
		   vkBindBufferMemory(gvk.device, frame.motionBuffer,
		                      frame.motionBufferMemory, 0) != VK_SUCCESS ||
		   vkMapMemory(gvk.device, frame.motionBufferMemory, 0,
		               sizeof(MotionUniformData), 0,
			               &frame.motionMapped) != VK_SUCCESS)
			return 0;
	}
	VKLOG("temporal motion uniform resources enabled%s",
	      gvk.sgsrMode == SGSR2_MOTION_DEBUG ? " (debug target active)" :
	      (gvk.sgsrMode == SGSR2_TEMPORAL_STABILIZER ?
	       " (temporal stabilizer active)" : ""));
	return 1;
}

static bool32
createSgsr2ConvertResources(void)
{
	if(gvk.sgsrMode != SGSR2_OFFICIAL_QUALITY)
		return 1;

	VkDescriptorSetLayoutBinding bindings[3] = {};
	for(uint32 i = 0; i < 2; i++){
		bindings[i].binding = i;
		bindings[i].descriptorType =
			VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		bindings[i].descriptorCount = 1;
		bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	}
	bindings[2].binding = 2;
	bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	bindings[2].descriptorCount = 1;
	bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	VkDescriptorSetLayoutCreateInfo layoutInfo = {};
	layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	layoutInfo.bindingCount = 3;
	layoutInfo.pBindings = bindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &layoutInfo, nil,
	                               &gvk.sgsrConvertDescriptorLayout) !=
	   VK_SUCCESS)
		return 0;

	VkDescriptorPoolSize sizes[2] = {};
	sizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	sizes[0].descriptorCount = NUM_FRAME_CONTEXTS*2;
	sizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	sizes[1].descriptorCount = NUM_FRAME_CONTEXTS;
	VkDescriptorPoolCreateInfo poolInfo = {};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = NUM_FRAME_CONTEXTS;
	poolInfo.poolSizeCount = 2;
	poolInfo.pPoolSizes = sizes;
	if(vkCreateDescriptorPool(gvk.device, &poolInfo, nil,
	                          &gvk.sgsrConvertDescriptorPool) != VK_SUCCESS)
		return 0;

	VkDescriptorSetLayout layouts[NUM_FRAME_CONTEXTS];
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++)
		layouts[i] = gvk.sgsrConvertDescriptorLayout;
	VkDescriptorSet sets[NUM_FRAME_CONTEXTS] = {};
	VkDescriptorSetAllocateInfo alloc = {};
	alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	alloc.descriptorPool = gvk.sgsrConvertDescriptorPool;
	alloc.descriptorSetCount = NUM_FRAME_CONTEXTS;
	alloc.pSetLayouts = layouts;
	if(vkAllocateDescriptorSets(gvk.device, &alloc, sets) != VK_SUCCESS)
		return 0;

	VkDescriptorImageInfo images[NUM_FRAME_CONTEXTS][2] = {};
	VkDescriptorBufferInfo buffers[NUM_FRAME_CONTEXTS] = {};
	VkWriteDescriptorSet writes[NUM_FRAME_CONTEXTS][3] = {};
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		FrameContext &frame = gvk.frames[i];
		frame.sgsrConvertDescriptor = sets[i];
		images[i][0].sampler = gvk.motionDepthSampler;
		images[i][0].imageView = frame.motionView;
		images[i][0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		images[i][1].sampler = gvk.motionDepthSampler;
		images[i][1].imageView = frame.depthView;
		images[i][1].imageLayout =
			VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		for(uint32 binding = 0; binding < 2; binding++){
			writes[i][binding].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			writes[i][binding].dstSet = sets[i];
			writes[i][binding].dstBinding = binding;
			writes[i][binding].descriptorCount = 1;
			writes[i][binding].descriptorType =
				VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			writes[i][binding].pImageInfo = &images[i][binding];
		}
		buffers[i].buffer = frame.motionBuffer;
		buffers[i].range = sizeof(MotionUniformData);
		writes[i][2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[i][2].dstSet = sets[i];
		writes[i][2].dstBinding = 2;
		writes[i][2].descriptorCount = 1;
		writes[i][2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		writes[i][2].pBufferInfo = &buffers[i];
	}
	vkUpdateDescriptorSets(gvk.device, NUM_FRAME_CONTEXTS*3,
	                      &writes[0][0], 0, nil);

	VkPipelineLayoutCreateInfo pipelineLayoutInfo = {};
	pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pipelineLayoutInfo.setLayoutCount = 1;
	pipelineLayoutInfo.pSetLayouts = &gvk.sgsrConvertDescriptorLayout;
	if(vkCreatePipelineLayout(gvk.device, &pipelineLayoutInfo, nil,
	                          &gvk.sgsrConvertPipelineLayout) != VK_SUCCESS)
		return 0;

	VkShaderModule vertex =
		createPostFxModule(kPostFxVertSpv, sizeof(kPostFxVertSpv));
	VkShaderModule fragment = createPostFxModule(
		kSgsr2ConvertFragSpv, sizeof(kSgsr2ConvertFragSpv));
	if(!vertex || !fragment)
		return 0;
	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0].sType = stages[1].sType =
		VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vertex;
	stages[0].pName = "main";
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = fragment;
	stages[1].pName = "main";
	VkPipelineVertexInputStateCreateInfo vertexInput = {};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	VkPipelineInputAssemblyStateCreateInfo assembly = {};
	assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo viewport = {};
	viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewport.viewportCount = viewport.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo raster = {};
	raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	raster.polygonMode = VK_POLYGON_MODE_FILL;
	raster.cullMode = VK_CULL_MODE_NONE;
	raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	raster.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo multisample = {};
	multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	VkPipelineColorBlendAttachmentState blendAttachment = {};
	blendAttachment.colorWriteMask = 0xF;
	VkPipelineColorBlendStateCreateInfo blend = {};
	blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	blend.attachmentCount = 1;
	blend.pAttachments = &blendAttachment;
	VkDynamicState dynamicStates[2] = {
		VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
	};
	VkPipelineDynamicStateCreateInfo dynamic = {};
	dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamic.dynamicStateCount = 2;
	dynamic.pDynamicStates = dynamicStates;
	VkGraphicsPipelineCreateInfo info = {};
	info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	info.stageCount = 2;
	info.pStages = stages;
	info.pVertexInputState = &vertexInput;
	info.pInputAssemblyState = &assembly;
	info.pViewportState = &viewport;
	info.pRasterizationState = &raster;
	info.pMultisampleState = &multisample;
	info.pColorBlendState = &blend;
	info.pDynamicState = &dynamic;
	info.layout = gvk.sgsrConvertPipelineLayout;
	info.renderPass = gvk.sgsrConvertRenderPass;
	const VkResult result = vkCreateGraphicsPipelines(
		gvk.device, VK_NULL_HANDLE, 1, &info, nil,
		&gvk.sgsrConvertPipeline);
	vkDestroyShaderModule(gvk.device, vertex, nil);
	vkDestroyShaderModule(gvk.device, fragment, nil);
	if(result != VK_SUCCESS)
		return 0;
	VKLOG("official Qualcomm SGSR2 Convert pass enabled");
	return 1;
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

static void
readCompletedFrameTimestamps(FrameContext &frame)
{
	if(frame.timestampQueryPool == VK_NULL_HANDLE || !frame.timestampPending)
		return;

	uint64 timestamps[GpuPassProfile::QueryCount][2] = {};
	const uint32 count=frame.gpuProfile.sampled?2+frame.gpuProfile.markers*GpuPassProfile::QueryStride:2;
	const VkResult result = vkGetQueryPoolResults(
		gvk.device, frame.timestampQueryPool, 0, count,
		sizeof(timestamps), timestamps, sizeof(timestamps[0]),
		VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
	frame.timestampPending = 0;
	// Unwritten spare stereo lanes can return NOT_READY even after the fence.
	// Decode only the primary query lane's availability, without WAIT_BIT.
	if((result != VK_SUCCESS && result != VK_NOT_READY) || frame.gpuEpoch!=gGpuEpoch ||
	   !gvk.frameTimestampEnabled || !timestamps[0][1] || !timestamps[1][1])
		return;

	const uint32 validBits = gvk.frameTimestampValidBits;
	uint64 delta = timestamps[1][0]-timestamps[0][0];
	if(validBits > 0 && validBits < 64){
		const uint64 mask = (1ULL << validBits)-1ULL;
		delta = (timestamps[1][0]-timestamps[0][0]) & mask;
	}
	gvk.frameGpuMilliseconds =
		(float32)((double)delta*
		          (double)gvk.deviceProperties.limits.timestampPeriod/
		          1000000.0);
	gvk.frameTimestampAvailable = 1;
	if(frame.gpuProfile.sampled)
		gGpuPassResult=frame.gpuProfile.Decode(timestamps,validBits,
			gvk.deviceProperties.limits.timestampPeriod,frame.gpuSourceId,frame.gpuSourceStartNs);
}

static bool32
invertMatrix4(float32 out[16], const float32 input[16])
{
	// Gauss-Jordan in row form. The backend stores matrices column-major, so
	// transpose while loading/storing the augmented matrix.
	float32 augmented[4][8] = {};
	for(int32 row = 0; row < 4; row++)
		for(int32 col = 0; col < 4; col++){
			augmented[row][col] = input[col*4 + row];
			augmented[row][4+col] = row == col ? 1.0f : 0.0f;
		}
	for(int32 pivot = 0; pivot < 4; pivot++){
		int32 best = pivot;
		for(int32 row = pivot+1; row < 4; row++)
			if(fabsf(augmented[row][pivot]) >
			   fabsf(augmented[best][pivot]))
				best = row;
		if(!isfinite(augmented[best][pivot]) ||
		   fabsf(augmented[best][pivot]) < 1.0e-8f)
			return 0;
		if(best != pivot)
			for(int32 col = 0; col < 8; col++){
				const float32 value = augmented[pivot][col];
				augmented[pivot][col] = augmented[best][col];
				augmented[best][col] = value;
			}
		const float32 inversePivot = 1.0f/augmented[pivot][pivot];
		for(int32 col = 0; col < 8; col++)
			augmented[pivot][col] *= inversePivot;
		for(int32 row = 0; row < 4; row++){
			if(row == pivot)
				continue;
			const float32 scale = augmented[row][pivot];
			for(int32 col = 0; col < 8; col++)
				augmented[row][col] -= scale*augmented[pivot][col];
		}
	}
	for(int32 row = 0; row < 4; row++)
		for(int32 col = 0; col < 4; col++){
			const float32 value = augmented[row][4+col];
			if(!isfinite(value))
				return 0;
			out[col*4 + row] = value;
		}
	return 1;
}

static void
setIdentityMatrix(float32 matrix[16])
{
	memset(matrix, 0, sizeof(float32)*16);
	matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1.0f;
}

static void
prepareMotionUniform(FrameContext &frame)
{
	if(frame.motionMapped == nil)
		return;
	MotionUniformData data = {};
	// Frontend, loading and cutscene frames do not have a stable immersive
	// world camera. Never feed those frames into gameplay history.
	bool32 historyValid =
		gvk.temporalHistoryValid && gvk.firstPersonActive;
	for(int32 eye = 0; eye < 2; eye++){
		float32 currentWorldClip[16];
		float32 inverseCurrent[16];
		// Qualcomm's reference path explicitly uses ProjectionMatrixNoJitter
		// here. The jitter is consumed separately by the Upscale pass; folding it
		// into this transform as well double-counts sub-pixel motion and softens
		// distant static detail.
		multiplyMatrix(currentWorldClip,
		               gvk.stereoViewProjectionUnjittered[eye],
		               gvk.worldToPlay);
		if(historyValid && invertMatrix4(inverseCurrent, currentWorldClip))
			multiplyMatrix(data.clipToPrevClip[eye],
			               gvk.previousWorldClip[eye], inverseCurrent);
		else{
			setIdentityMatrix(data.clipToPrevClip[eye]);
			historyValid = 0;
		}
		memcpy(gvk.previousWorldClip[eye], currentWorldClip,
		       sizeof(currentWorldClip));
	}
	data.temporalParams[0] = (float32)gvk.sceneWidth;
	data.temporalParams[1] = (float32)gvk.sceneHeight;
	data.temporalParams[2] = historyValid ? 1.0f : 0.0f;
	data.temporalParams[3] = (float32)gvk.sgsrMode;
	data.sgsrParams[0] = gvk.sgsrJitter[0];
	data.sgsrParams[1] = gvk.sgsrJitter[1];
	data.sgsrParams[2] = gvk.sgsrHorizontalTanHalfFov > 0.0f ?
		gvk.sgsrHorizontalTanHalfFov : 1.0f;
	data.sgsrParams[3] = historyValid ? 0.0f : 1.0f;
	// Put droplets on a shared head-relative visor plane. Each eye unprojects
	// through its own camera; never stamp identical NDC coordinates into two
	// asymmetric VR frustums.
	float32 headToPlay[16],playToHead[16];setIdentityMatrix(headToPlay);
	const float x=gvk.headQuat[0],y=gvk.headQuat[1],z=gvk.headQuat[2],w=gvk.headQuat[3];
	headToPlay[0]=1-2*(y*y+z*z);headToPlay[1]=2*(x*y+z*w);headToPlay[2]=2*(x*z-y*w);
	headToPlay[4]=2*(x*y-z*w);headToPlay[5]=1-2*(x*x+z*z);headToPlay[6]=2*(y*z+x*w);
	headToPlay[8]=2*(x*z+y*w);headToPlay[9]=2*(y*z-x*w);headToPlay[10]=1-2*(x*x+y*y);
	memcpy(headToPlay+12,gvk.headPosition,12);
	bool drops=gvk.neoEnabled && gvk.firstPersonActive && gvk.neoDropletRain>0.0f && invertMatrix4(playToHead,headToPlay);
	for(int eye=0;eye<2;eye++){
		float inverse[16];
		if(drops && invertMatrix4(inverse,gvk.stereoViewProjectionUnjittered[eye]))
			multiplyMatrix(data.dropClipToHead[eye],playToHead,inverse);
		else drops=false;
	}
	data.dropParams[0]=gvk.effectsTime;data.dropParams[1]=drops?gvk.neoDropletRain:0.0f;
	VkImageView mask=getFallbackTextureView();
	if(gvk.neoTextures){auto tex=gvk.neoTextures->find("dropmask");if(tex && tex->raster){
		auto native=PLUGINOFFSET(VulkanRaster,tex->raster,nativeRasterOffset);
		if(native->view)mask=native->view;
	}}
	VkDescriptorImageInfo image={gvk.postFxSampler,mask,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	VkWriteDescriptorSet write={};write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet=frame.postFxDescriptor;write.dstBinding=5;write.descriptorCount=1;
	write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
	vkUpdateDescriptorSets(gvk.device,1,&write,0,nil);
	memcpy(frame.motionMapped, &data, sizeof(data));
	if(gvk.sgsrMode != SGSR_OFF) gvk.temporalHistoryValid = gvk.firstPersonActive;
}

// ---------------------------------------------------------------------------
// Application SpaceWarp (XR_FB_space_warp) motion + depth pass
// ---------------------------------------------------------------------------
struct SpaceWarpUniformData {
	float32 clipToPrevClip[2][16];
	float32 clipToPrevPlayClip[2][16];
	int32 dims[4];
	int32 flags[4];
	float32 params[4];
};
struct SpaceWarpFramebufferEntry {
	VkImageView motionView;
	VkImageView depthView;
	VkFramebuffer framebuffer;
};
static constexpr uint32 kMaxSpaceWarpFramebuffers = 16;
static VkImageView gSpaceWarpPendingMotionView = VK_NULL_HANDLE;
static VkImageView gSpaceWarpPendingDepthView = VK_NULL_HANDLE;
static uint32 gSpaceWarpPendingWidth = 0;
static uint32 gSpaceWarpPendingHeight = 0;
static VkFormat gSpaceWarpPendingDepthFormat = VK_FORMAT_UNDEFINED;
static float32 gSpaceWarpPendingPlayRadius = 0.95f;
static bool32 gSpaceWarpFrameActive = 0;
static bool32 gSpaceWarpHistoryValid = 0;
static float32 gSpaceWarpPrevWorldClip[2][16] = {};
static float32 gSpaceWarpPrevPlayClip[2][16] = {};

static VkRenderPass gSpaceWarpRenderPass = VK_NULL_HANDLE;
static VkFormat gSpaceWarpRenderPassDepthFormat = VK_FORMAT_UNDEFINED;
static VkDescriptorSetLayout gSpaceWarpDescriptorLayout = VK_NULL_HANDLE;
static VkDescriptorPool gSpaceWarpDescriptorPool = VK_NULL_HANDLE;
static VkPipelineLayout gSpaceWarpPipelineLayout = VK_NULL_HANDLE;
static VkPipeline gSpaceWarpPipeline = VK_NULL_HANDLE;
static VkBuffer gSpaceWarpUniformBuffers[NUM_FRAME_CONTEXTS] = {};
static VkDeviceMemory gSpaceWarpUniformMemories[NUM_FRAME_CONTEXTS] = {};
static void *gSpaceWarpUniformMapped[NUM_FRAME_CONTEXTS] = {};
static VkDescriptorSet gSpaceWarpDescriptors[NUM_FRAME_CONTEXTS] = {};
static SpaceWarpFramebufferEntry gSpaceWarpFramebuffers[kMaxSpaceWarpFramebuffers] = {};
static uint32 gSpaceWarpFramebufferCount = 0;

void
setSpaceWarpTargets(VkImageView motionView, VkImageView depthView,
                    uint32 width, uint32 height, VkFormat depthFormat,
                    float32 playSpaceRadius)
{
	gSpaceWarpPendingMotionView = motionView;
	gSpaceWarpPendingDepthView = depthView;
	gSpaceWarpPendingWidth = width;
	gSpaceWarpPendingHeight = height;
	gSpaceWarpPendingDepthFormat = depthFormat;
	gSpaceWarpPendingPlayRadius = playSpaceRadius;
}

static void
destroySpaceWarpResources(void)
{
	if(gvk.device != VK_NULL_HANDLE){
		for(uint32 i = 0; i < gSpaceWarpFramebufferCount; i++){
			if(gSpaceWarpFramebuffers[i].framebuffer)
				vkDestroyFramebuffer(gvk.device, gSpaceWarpFramebuffers[i].framebuffer, nil);
		}
		if(gSpaceWarpPipeline) vkDestroyPipeline(gvk.device, gSpaceWarpPipeline, nil);
		if(gSpaceWarpPipelineLayout) vkDestroyPipelineLayout(gvk.device, gSpaceWarpPipelineLayout, nil);
		if(gSpaceWarpDescriptorPool) vkDestroyDescriptorPool(gvk.device, gSpaceWarpDescriptorPool, nil);
		if(gSpaceWarpDescriptorLayout) vkDestroyDescriptorSetLayout(gvk.device, gSpaceWarpDescriptorLayout, nil);
		if(gSpaceWarpRenderPass) vkDestroyRenderPass(gvk.device, gSpaceWarpRenderPass, nil);
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
			if(gSpaceWarpUniformMapped[i] && gSpaceWarpUniformMemories[i])
				vkUnmapMemory(gvk.device, gSpaceWarpUniformMemories[i]);
			if(gSpaceWarpUniformBuffers[i])
				vkDestroyBuffer(gvk.device, gSpaceWarpUniformBuffers[i], nil);
			if(gSpaceWarpUniformMemories[i])
				vkFreeMemory(gvk.device, gSpaceWarpUniformMemories[i], nil);
		}
	}
	memset(gSpaceWarpFramebuffers, 0, sizeof(gSpaceWarpFramebuffers));
	gSpaceWarpFramebufferCount = 0;
	gSpaceWarpPipeline = VK_NULL_HANDLE;
	gSpaceWarpPipelineLayout = VK_NULL_HANDLE;
	gSpaceWarpDescriptorPool = VK_NULL_HANDLE;
	gSpaceWarpDescriptorLayout = VK_NULL_HANDLE;
	gSpaceWarpRenderPass = VK_NULL_HANDLE;
	gSpaceWarpRenderPassDepthFormat = VK_FORMAT_UNDEFINED;
	memset(gSpaceWarpUniformBuffers, 0, sizeof(gSpaceWarpUniformBuffers));
	memset(gSpaceWarpUniformMemories, 0, sizeof(gSpaceWarpUniformMemories));
	memset(gSpaceWarpUniformMapped, 0, sizeof(gSpaceWarpUniformMapped));
	memset(gSpaceWarpDescriptors, 0, sizeof(gSpaceWarpDescriptors));
	gSpaceWarpPendingMotionView = VK_NULL_HANDLE;
	gSpaceWarpPendingDepthView = VK_NULL_HANDLE;
	gSpaceWarpPendingWidth = 0;
	gSpaceWarpPendingHeight = 0;
	gSpaceWarpPendingDepthFormat = VK_FORMAT_UNDEFINED;
	gSpaceWarpFrameActive = 0;
	gSpaceWarpHistoryValid = 0;
}

static bool32
ensureSpaceWarpResources(VkFormat depthFormat)
{
	if(gSpaceWarpPipeline != VK_NULL_HANDLE &&
	   gSpaceWarpRenderPassDepthFormat == depthFormat)
		return 1;
	if(gSpaceWarpRenderPass != VK_NULL_HANDLE){
		vkDeviceWaitIdle(gvk.device);
		destroySpaceWarpResources();
	}
	if(gvk.device == VK_NULL_HANDLE || gvk.motionDepthSampler == VK_NULL_HANDLE)
		return 0;

	VkAttachmentDescription attachments[2] = {};
	attachments[0].format = VK_FORMAT_R16G16B16A16_SFLOAT;
	attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	attachments[1].format = depthFormat;
	attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VkAttachmentReference colourRef = {};
	colourRef.attachment = 0;
	colourRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	VkAttachmentReference depthRef = {};
	depthRef.attachment = 1;
	depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VkSubpassDescription subpass = {};
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colourRef;
	subpass.pDepthStencilAttachment = &depthRef;

	const uint32 viewMask = gvk.viewCount > 1 ? ((1u << gvk.viewCount) - 1u) : 0u;
	VkRenderPassMultiviewCreateInfo mvInfo = {};
	mvInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
	mvInfo.subpassCount = 1;
	mvInfo.pViewMasks = &viewMask;
	mvInfo.correlationMaskCount = 1;
	mvInfo.pCorrelationMasks = &viewMask;

	VkRenderPassCreateInfo rpInfo = {};
	rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rpInfo.pNext = gvk.viewCount > 1 ? &mvInfo : nil;
	rpInfo.attachmentCount = 2;
	rpInfo.pAttachments = attachments;
	rpInfo.subpassCount = 1;
	rpInfo.pSubpasses = &subpass;
	if(vkCreateRenderPass(gvk.device, &rpInfo, nil, &gSpaceWarpRenderPass) != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}
	gSpaceWarpRenderPassDepthFormat = depthFormat;

	VkDescriptorSetLayoutBinding bindings[2] = {};
	bindings[0].binding = 0;
	bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	bindings[0].descriptorCount = 1;
	bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	bindings[1].binding = 1;
	bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	bindings[1].descriptorCount = 1;
	bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	VkDescriptorSetLayoutCreateInfo dslInfo = {};
	dslInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	dslInfo.bindingCount = 2;
	dslInfo.pBindings = bindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &dslInfo, nil,
	                               &gSpaceWarpDescriptorLayout) != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}

	VkDescriptorPoolSize poolSizes[2] = {};
	poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	poolSizes[0].descriptorCount = NUM_FRAME_CONTEXTS;
	poolSizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	poolSizes[1].descriptorCount = NUM_FRAME_CONTEXTS;
	VkDescriptorPoolCreateInfo poolInfo = {};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = NUM_FRAME_CONTEXTS;
	poolInfo.poolSizeCount = 2;
	poolInfo.pPoolSizes = poolSizes;
	if(vkCreateDescriptorPool(gvk.device, &poolInfo, nil,
	                          &gSpaceWarpDescriptorPool) != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}

	VkDescriptorSetLayout layouts[NUM_FRAME_CONTEXTS];
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++)
		layouts[i] = gSpaceWarpDescriptorLayout;
	VkDescriptorSetAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = gSpaceWarpDescriptorPool;
	allocInfo.descriptorSetCount = NUM_FRAME_CONTEXTS;
	allocInfo.pSetLayouts = layouts;
	if(vkAllocateDescriptorSets(gvk.device, &allocInfo, gSpaceWarpDescriptors) != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}

	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		VkBufferCreateInfo bufInfo = {};
		bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
		bufInfo.size = sizeof(SpaceWarpUniformData);
		bufInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
		bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		if(vkCreateBuffer(gvk.device, &bufInfo, nil, &gSpaceWarpUniformBuffers[i]) != VK_SUCCESS){
			destroySpaceWarpResources();
			return 0;
		}
		VkMemoryRequirements req;
		vkGetBufferMemoryRequirements(gvk.device, gSpaceWarpUniformBuffers[i], &req);
		uint32 memType = 0;
		if(!findMemoryType(req.memoryTypeBits,
		                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
		                   VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &memType)){
			destroySpaceWarpResources();
			return 0;
		}
		VkMemoryAllocateInfo memInfo = {};
		memInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
		memInfo.allocationSize = req.size;
		memInfo.memoryTypeIndex = memType;
		if(vkAllocateMemory(gvk.device, &memInfo, nil, &gSpaceWarpUniformMemories[i]) != VK_SUCCESS ||
		   vkBindBufferMemory(gvk.device, gSpaceWarpUniformBuffers[i],
		                      gSpaceWarpUniformMemories[i], 0) != VK_SUCCESS ||
		   vkMapMemory(gvk.device, gSpaceWarpUniformMemories[i], 0,
		               sizeof(SpaceWarpUniformData), 0, &gSpaceWarpUniformMapped[i]) != VK_SUCCESS){
			destroySpaceWarpResources();
			return 0;
		}

		VkDescriptorImageInfo depthInfo = {};
		depthInfo.sampler = gvk.motionDepthSampler;
		depthInfo.imageView = gvk.frames[i].depthView;
		depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		VkDescriptorBufferInfo uboInfo = {};
		uboInfo.buffer = gSpaceWarpUniformBuffers[i];
		uboInfo.range = sizeof(SpaceWarpUniformData);
		VkWriteDescriptorSet writes[2] = {};
		writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[0].dstSet = gSpaceWarpDescriptors[i];
		writes[0].dstBinding = 0;
		writes[0].descriptorCount = 1;
		writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[0].pImageInfo = &depthInfo;
		writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[1].dstSet = gSpaceWarpDescriptors[i];
		writes[1].dstBinding = 1;
		writes[1].descriptorCount = 1;
		writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		writes[1].pBufferInfo = &uboInfo;
		vkUpdateDescriptorSets(gvk.device, 2, writes, 0, nil);
	}

	VkPipelineLayoutCreateInfo plInfo = {};
	plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	plInfo.setLayoutCount = 1;
	plInfo.pSetLayouts = &gSpaceWarpDescriptorLayout;
	if(vkCreatePipelineLayout(gvk.device, &plInfo, nil, &gSpaceWarpPipelineLayout) != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}

	VkShaderModule vert = createPostFxModule(kPostFxVertSpv, sizeof(kPostFxVertSpv));
	const bool32 useMsaa = gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	VkShaderModule frag = createPostFxModule(
		useMsaa ? kSpaceWarpMsaaFragSpv : kSpaceWarpFragSpv,
		useMsaa ? sizeof(kSpaceWarpMsaaFragSpv) : sizeof(kSpaceWarpFragSpv));
	if(vert == VK_NULL_HANDLE || frag == VK_NULL_HANDLE){
		if(vert) vkDestroyShaderModule(gvk.device, vert, nil);
		if(frag) vkDestroyShaderModule(gvk.device, frag, nil);
		destroySpaceWarpResources();
		return 0;
	}
	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vert;
	stages[0].pName = "main";
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = frag;
	stages[1].pName = "main";

	VkPipelineVertexInputStateCreateInfo vi = {};
	vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	VkPipelineInputAssemblyStateCreateInfo ia = {};
	ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo vp = {};
	vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	vp.viewportCount = 1;
	vp.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo rs = {};
	rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rs.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo ms = {};
	ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	VkPipelineDepthStencilStateCreateInfo ds = {};
	ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	ds.depthTestEnable = VK_TRUE;
	ds.depthWriteEnable = VK_TRUE;
	ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
	VkPipelineColorBlendAttachmentState cbAtt = {};
	cbAtt.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
	                       VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	VkPipelineColorBlendStateCreateInfo cb = {};
	cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	cb.attachmentCount = 1;
	cb.pAttachments = &cbAtt;
	const VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dyn = {};
	dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dyn.dynamicStateCount = 2;
	dyn.pDynamicStates = dynStates;

	VkGraphicsPipelineCreateInfo gpInfo = {};
	gpInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	gpInfo.stageCount = 2;
	gpInfo.pStages = stages;
	gpInfo.pVertexInputState = &vi;
	gpInfo.pInputAssemblyState = &ia;
	gpInfo.pViewportState = &vp;
	gpInfo.pRasterizationState = &rs;
	gpInfo.pMultisampleState = &ms;
	gpInfo.pDepthStencilState = &ds;
	gpInfo.pColorBlendState = &cb;
	gpInfo.pDynamicState = &dyn;
	gpInfo.layout = gSpaceWarpPipelineLayout;
	gpInfo.renderPass = gSpaceWarpRenderPass;
	const VkResult res = vkCreateGraphicsPipelines(
		gvk.device, VK_NULL_HANDLE, 1, &gpInfo, nil, &gSpaceWarpPipeline);
	vkDestroyShaderModule(gvk.device, vert, nil);
	vkDestroyShaderModule(gvk.device, frag, nil);
	if(res != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}
	VKLOG("SpaceWarp motion+depth Vulkan pipeline ready (depthFormat=%d msaa=%d)",
	      (int)depthFormat, useMsaa ? 1 : 0);
	return 1;
}

static VkFramebuffer
getSpaceWarpFramebuffer(VkImageView motionView, VkImageView depthView,
                        uint32 width, uint32 height)
{
	for(uint32 i = 0; i < gSpaceWarpFramebufferCount; i++)
		if(gSpaceWarpFramebuffers[i].motionView == motionView &&
		   gSpaceWarpFramebuffers[i].depthView == depthView)
			return gSpaceWarpFramebuffers[i].framebuffer;
	if(gSpaceWarpFramebufferCount >= kMaxSpaceWarpFramebuffers ||
	   gSpaceWarpRenderPass == VK_NULL_HANDLE)
		return VK_NULL_HANDLE;
	VkImageView atts[2] = { motionView, depthView };
	VkFramebufferCreateInfo fbInfo = {};
	fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	fbInfo.renderPass = gSpaceWarpRenderPass;
	fbInfo.attachmentCount = 2;
	fbInfo.pAttachments = atts;
	fbInfo.width = width;
	fbInfo.height = height;
	fbInfo.layers = 1;
	VkFramebuffer fb = VK_NULL_HANDLE;
	if(vkCreateFramebuffer(gvk.device, &fbInfo, nil, &fb) != VK_SUCCESS)
		return VK_NULL_HANDLE;
	SpaceWarpFramebufferEntry &entry = gSpaceWarpFramebuffers[gSpaceWarpFramebufferCount++];
	entry.motionView = motionView;
	entry.depthView = depthView;
	entry.framebuffer = fb;
	return fb;
}

static void
recordSpaceWarpPass(FrameContext &frame)
{
	if(!gSpaceWarpFrameActive || gSpaceWarpPipeline == VK_NULL_HANDLE ||
	   gSpaceWarpUniformMapped[gvk.activeFrame] == nil){
		gSpaceWarpHistoryValid = 0;
		return;
	}
	VkFramebuffer fb = getSpaceWarpFramebuffer(
		gSpaceWarpPendingMotionView, gSpaceWarpPendingDepthView,
		gSpaceWarpPendingWidth, gSpaceWarpPendingHeight);
	if(fb == VK_NULL_HANDLE){
		gSpaceWarpHistoryValid = 0;
		return;
	}

	SpaceWarpUniformData swData = {};
	bool32 histValid = gSpaceWarpHistoryValid && gvk.firstPersonActive;
	for(int32 eye = 0; eye < 2; eye++){
		float32 currWorldClip[16];
		float32 invCurr[16];
		float32 invCurrPlay[16];
		multiplyMatrix(currWorldClip,
		               gvk.stereoViewProjectionUnjittered[eye],
		               gvk.worldToPlay);
		if(histValid && invertMatrix4(invCurr, currWorldClip) &&
		   invertMatrix4(invCurrPlay, gvk.stereoViewProjectionUnjittered[eye])){
			multiplyMatrix(swData.clipToPrevClip[eye],
			               gSpaceWarpPrevWorldClip[eye], invCurr);
			multiplyMatrix(swData.clipToPrevPlayClip[eye],
			               gSpaceWarpPrevPlayClip[eye], invCurrPlay);
		}else{
			setIdentityMatrix(swData.clipToPrevClip[eye]);
			setIdentityMatrix(swData.clipToPrevPlayClip[eye]);
			histValid = 0;
		}
		memcpy(gSpaceWarpPrevWorldClip[eye], currWorldClip, sizeof(currWorldClip));
		memcpy(gSpaceWarpPrevPlayClip[eye], gvk.stereoViewProjectionUnjittered[eye],
		       sizeof(gSpaceWarpPrevPlayClip[eye]));
	}
	swData.dims[0] = (int32)gvk.sceneWidth;
	swData.dims[1] = (int32)gvk.sceneHeight;
	swData.dims[2] = (int32)gSpaceWarpPendingWidth;
	swData.dims[3] = (int32)gSpaceWarpPendingHeight;
	swData.flags[0] = histValid ? 1 : 0;
	swData.flags[1] = 0;
	swData.flags[2] = 0;
	swData.flags[3] = 0;
	swData.params[0] = gSpaceWarpPendingPlayRadius;
	swData.params[1] = 0.05f;
	swData.params[2] = 0.0f;
	swData.params[3] = 0.0f;
	memcpy(gSpaceWarpUniformMapped[gvk.activeFrame], &swData, sizeof(swData));
	gSpaceWarpHistoryValid = gvk.firstPersonActive;

	VkImageMemoryBarrier depthBarrier = {};
	depthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	depthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	depthBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	depthBarrier.oldLayout = (gScopeCapture && gvk.sgsrMode == SGSR_OFF) ?
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL :
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.image = frame.depthImage;
	depthBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
	depthBarrier.subresourceRange.levelCount = 1;
	depthBarrier.subresourceRange.layerCount = gvk.viewCount;
	vkCmdPipelineBarrier(gvk.frameCommands,
	                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
	                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
	                     0, 0, nil, 0, nil, 1, &depthBarrier);

	VkRenderPassBeginInfo rpBegin = {};
	rpBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	rpBegin.renderPass = gSpaceWarpRenderPass;
	rpBegin.framebuffer = fb;
	rpBegin.renderArea.extent = { gSpaceWarpPendingWidth, gSpaceWarpPendingHeight };
	vkCmdBeginRenderPass(gvk.frameCommands, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
	VkViewport vp = {};
	vp.width = (float32)gSpaceWarpPendingWidth;
	vp.height = (float32)gSpaceWarpPendingHeight;
	vp.maxDepth = 1.0f;
	VkRect2D sc = {};
	sc.extent = { gSpaceWarpPendingWidth, gSpaceWarpPendingHeight };
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &vp);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &sc);
	vkCmdBindPipeline(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS, gSpaceWarpPipeline);
	vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        gSpaceWarpPipelineLayout, 0, 1,
	                        &gSpaceWarpDescriptors[gvk.activeFrame], 0, nil);
	vkCmdDraw(gvk.frameCommands, 3, 1, 0, 0);
	vkCmdEndRenderPass(gvk.frameCommands);
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Wrist panel targets
//
// Small private colour targets that pieces of the interface render into once
// per frame, before the frame's own multiview pass opens: the minimap on one
// arm, the money/health/armour/wanted readout on the other.
//
// They reuse gvk.renderPass rather than creating a plain single-view one.
// Every cached pipeline was created against that pass and the vertex shaders
// declare ViewIndex, so a second pass would mean a second set of pipelines and
// a driver that has to be trusted with ViewIndex outside multiview. The cost
// of reusing it is the second layer of a very small surface. Layer 0 is
// blitted into the sampled raster once the pass closes.
// ---------------------------------------------------------------------------
static const struct {
	int32 width, height;
} gWristPanelSize[MirrorTargetStart] = {
	{ 256, 256 },	// the map is square
	{ 512, 192 },	// the status readout is a wide strip of small text
	{ 256, 128 },	// the clock is four digits and a colon
	{ 256, 128 },	// the ammo counter is reserve, a dash and a clip
	{ 512, 512 },	// physical scope
	{ 640, 480 }	// LovePad 2001 rear camera viewfinder
};

void getVehicleMirrorResolution(int32 mirror, int32 resolution, int32 &width, int32 &height)
{
	const int32 scale = 1 << std::max(0, std::min(resolution, int32(VEHICLE_MIRROR_RESOLUTION_COUNT-1)));
	width = (mirror == 1 ? 160 : 128)*scale;
	height = 64*scale;
}

static void panelDimensions(int32 index, int32 &width, int32 &height)
{
	if(index >= MirrorTargetStart){
		const int32 slot = index-MirrorTargetStart;
		getVehicleMirrorResolution(slot%VEHICLE_MIRROR_COUNT, slot/VEHICLE_MIRROR_COUNT, width, height);
		return;
	}
	width = gWristPanelSize[index].width;
	height = gWristPanelSize[index].height;
}

static struct WristPanelTarget {
	VkImage colour;
	VkDeviceMemory colourMemory;
	VkImageView colourView;
	VkImage depth;
	VkDeviceMemory depthMemory;
	VkImageView depthView;
	// Third attachment of the scene pass: the resolve target under MSAA, the
	// motion vectors under SGSR. Only the first is ever read back.
	VkImage extra;
	VkDeviceMemory extraMemory;
	VkImageView extraView;
	VkFramebuffer framebuffer;
	// The pass the framebuffer was built for. Render scale, MSAA and SGSR
	// changes all rebuild it, and the targets have to follow.
	VkRenderPass pass;
	Raster *raster;
	bool32 rasterFilled;
	bool32 sourceLayoutValid;
	bool32 failed;
} gWristPanels[PanelTargetCount];

static bool32
createWristPanelImage(const WristPanelTarget &panel, int32 width, int32 height,
                      VkFormat format, VkSampleCountFlagBits samples,
                      VkImageUsageFlags usage, VkImageAspectFlags aspect,
                      VkImage *imageOut, VkDeviceMemory *memoryOut,
                      VkImageView *viewOut)
{
	(void)panel;
	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = format;
	imageInfo.extent.width = (uint32)width;
	imageInfo.extent.height = (uint32)height;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.viewCount;
	imageInfo.samples = samples;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = usage;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, imageOut) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, *imageOut, &requirements);
	uint32 typeIndex = 0;
	if(!findMemoryType(requirements.memoryTypeBits,
	                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex))
		return 0;
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = requirements.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, memoryOut) != VK_SUCCESS)
		return 0;
	if(vkBindImageMemory(gvk.device, *imageOut, *memoryOut, 0) != VK_SUCCESS)
		return 0;

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = *imageOut;
	viewInfo.viewType = gvk.viewCount > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY :
	                                        VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = format;
	viewInfo.subresourceRange.aspectMask = aspect;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.viewCount;
	return vkCreateImageView(gvk.device, &viewInfo, nil, viewOut) == VK_SUCCESS;
}

static void
destroyWristPanelTarget(WristPanelTarget &panel)
{
	if(gvk.device == VK_NULL_HANDLE)
		return;
	if(panel.framebuffer)
		vkDestroyFramebuffer(gvk.device, panel.framebuffer, nil);
	if(panel.colourView)
		vkDestroyImageView(gvk.device, panel.colourView, nil);
	if(panel.colour)
		vkDestroyImage(gvk.device, panel.colour, nil);
	if(panel.colourMemory)
		vkFreeMemory(gvk.device, panel.colourMemory, nil);
	if(panel.depthView)
		vkDestroyImageView(gvk.device, panel.depthView, nil);
	if(panel.depth)
		vkDestroyImage(gvk.device, panel.depth, nil);
	if(panel.depthMemory)
		vkFreeMemory(gvk.device, panel.depthMemory, nil);
	if(panel.extraView)
		vkDestroyImageView(gvk.device, panel.extraView, nil);
	if(panel.extra)
		vkDestroyImage(gvk.device, panel.extra, nil);
	if(panel.extraMemory)
		vkFreeMemory(gvk.device, panel.extraMemory, nil);
	// The raster is not tied to the render pass and outlives a rebuild.
	Raster *raster = panel.raster;
	const bool32 failed = panel.failed;
	memset(&panel, 0, sizeof(panel));
	panel.raster = raster;
	panel.failed = failed;
}

static bool32
ensureOffscreenTarget(WristPanelTarget &panel, int32 width, int32 height,
                      bool32 createRaster, int32 labelIndex)
{
	if(panel.pass == gvk.renderPass && panel.framebuffer != VK_NULL_HANDLE)
		return 1;
	if(panel.failed || gvk.renderPass == VK_NULL_HANDLE || width <= 0 || height <= 0)
		return 0;
	destroyWristPanelTarget(panel);

	const bool32 multisampled = gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	const bool32 hasThird = multisampled || gvk.sgsrMode != SGSR_OFF;
	VkImageUsageFlags colourUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	if(!multisampled)
		colourUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	bool32 ok = createWristPanelImage(panel, width, height, gvk.colourFormat,
		gvk.sceneSamples, colourUsage, VK_IMAGE_ASPECT_COLOR_BIT,
		&panel.colour, &panel.colourMemory, &panel.colourView);
	VkImageUsageFlags depthUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	if(gvk.sgsrMode != SGSR_OFF)
		depthUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;
	ok = ok && createWristPanelImage(panel, width, height, gvk.depthFormat,
		gvk.sceneSamples, depthUsage, VK_IMAGE_ASPECT_DEPTH_BIT,
		&panel.depth, &panel.depthMemory, &panel.depthView);
	if(ok && hasThird){
		VkImageUsageFlags extraUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
		if(multisampled)
			extraUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		else
			extraUsage |= VK_IMAGE_USAGE_SAMPLED_BIT;
		ok = createWristPanelImage(panel, width, height,
			multisampled ? gvk.colourFormat : gvk.motionFormat,
			VK_SAMPLE_COUNT_1_BIT, extraUsage, VK_IMAGE_ASPECT_COLOR_BIT,
			&panel.extra, &panel.extraMemory, &panel.extraView);
	}
	if(ok){
		const uint32 baseCount = hasThird ? 3u : 2u;
		VkImageView attachments[4] = {
			panel.colourView, panel.depthView, panel.extraView, VK_NULL_HANDLE
		};
		uint32 attachmentCount = baseCount;
		if(gvk.fragmentDensityMapEnabled){
			attachments[baseCount] = gFullDensityFdmView;
			attachmentCount = baseCount + 1u;
		}
		VkFramebufferCreateInfo info = {};
		info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		info.renderPass = gvk.renderPass;
		info.attachmentCount = attachmentCount;
		info.pAttachments = attachments;
		info.width = (uint32)width;
		info.height = (uint32)height;
		info.layers = 1;	// multiview takes the layers from the view mask
		ok = vkCreateFramebuffer(gvk.device, &info, nil,
			&panel.framebuffer) == VK_SUCCESS;
	}
	if(ok && createRaster && panel.raster == nil){
		panel.raster = Raster::create(width, height, 32,
			Raster::C8888 | Raster::TEXTURE);
		ok = panel.raster != nil;
	}
	if(!ok){
		VKERR("offscreen target %d could not be created", labelIndex);
		panel.failed = 1;
		destroyWristPanelTarget(panel);
		return 0;
	}
	panel.pass = gvk.renderPass;
	return 1;
}

static bool32
ensureWristPanelTarget(int32 index)
{
	int32 width, height;
	panelDimensions(index, width, height);
	return ensureOffscreenTarget(gWristPanels[index], width, height, 1, index);
}

// Moves the finished panel out of the pass target and into the raster the game
// binds as a texture. A blit rather than a copy: the scene format is whatever
// OpenXR handed out, and blit is the operation that converts between formats
// instead of reinterpreting the bits.
static void
copyWristPanelToRaster(WristPanelTarget &panel, VkImage source,
                       int32 width, int32 height)
{
	VulkanRaster *native = PLUGINOFFSET(VulkanRaster, panel.raster,
	                                    nativeRasterOffset);
	if(native->image == VK_NULL_HANDLE)
		return;

	VkImageMemoryBarrier barriers[2] = {};
	barriers[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	barriers[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	barriers[0].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	barriers[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barriers[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barriers[0].image = source;
	barriers[0].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	barriers[0].subresourceRange.levelCount = 1;
	barriers[0].subresourceRange.layerCount = gvk.viewCount;
	barriers[1] = barriers[0];
	barriers[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
	barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	barriers[1].oldLayout = panel.rasterFilled ?
		VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
	barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	barriers[1].image = native->image;
	barriers[1].subresourceRange.layerCount = 1;
	vkCmdPipelineBarrier(gvk.frameCommands,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nil, 0, nil, 2, barriers);

	VkImageBlit blit = {};
	blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	blit.srcSubresource.layerCount = 1;
	blit.srcOffsets[1].x = width;
	blit.srcOffsets[1].y = height;
	blit.srcOffsets[1].z = 1;
	blit.dstSubresource = blit.srcSubresource;
	blit.dstOffsets[1] = blit.srcOffsets[1];
	vkCmdBlitImage(gvk.frameCommands, source,
		VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, native->image,
		VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);

	barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	barriers[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	barriers[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	barriers[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	barriers[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	barriers[1].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	vkCmdPipelineBarrier(gvk.frameCommands, VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		0, 0, nil, 0, nil, 2, barriers);
	native->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	panel.rasterFilled = 1;
}

static void
replayScopeDraws(const std::vector<ScopeDraw> &draws, const float32 *projection = nil,
                 bool32 mirror = 0, bool32 isPdaCamera = 0)
{
	const VkCommandBuffer cmd = gvk.frameCommands;
	const VkPipelineLayout layout = getPipelineLayout();
	VkPipeline lastPipeline = VK_NULL_HANDLE;
	VkDescriptorSet lastTexture = VK_NULL_HANDLE;
	VkDescriptorSet lastNeo[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
	VkBuffer lastVbo = VK_NULL_HANDLE;
	VkDeviceSize lastVboOffset = 0;
	VkBuffer lastIbo = VK_NULL_HANDLE;
	VkDeviceSize lastIboOffset = 0;
	bool32 lastBoneBound = 0;
	uint32 lastBoneOffset = 0;
	float32 cullPlanes[6][4];
	if(projection){
		if(mirror) VehicleMirrorProjection::extractPlanes(projection, cullPlanes);
		else PhysicalScopeMath::extractPlanes(projection, cullPlanes);
	}
	for(const ScopeDraw &draw : draws){
		if(isPdaCamera && draw.excludePda) continue;
		if(projection && draw.bounds[3] >= 0.0f &&
		   !(mirror ? VehicleMirrorProjection::sphereVisiblePlanes(cullPlanes, draw.bounds) :
		     PhysicalScopeMath::sphereVisiblePlanes(cullPlanes, draw.bounds))) continue;
		if(draw.pipeline != lastPipeline){
			vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.pipeline);
			lastPipeline = draw.pipeline;
		}
		if(draw.texture != lastTexture){
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
				1, 1, &draw.texture, 0, nil);
			lastTexture = draw.texture;
		}
		if(draw.neoTextures[0] && (draw.neoTextures[0] != lastNeo[0] || draw.neoTextures[1] != lastNeo[1])){
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 4, 2, draw.neoTextures, 0, nil);
			lastNeo[0] = draw.neoTextures[0];
			lastNeo[1] = draw.neoTextures[1];
		}
		if(draw.skinned && (!lastBoneBound || draw.boneOffset != lastBoneOffset)){
			VkDescriptorSet bones = getBoneDescriptor();
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
				2, 1, &bones, 1, &draw.boneOffset);
			lastBoneBound = 1;
			lastBoneOffset = draw.boneOffset;
		}
		vkCmdPushConstants(cmd, layout,
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
			0, sizeof(draw.push), &draw.push);
		if(draw.vertices != lastVbo || draw.vertexOffset != lastVboOffset){
			vkCmdBindVertexBuffers(cmd, 0, 1, &draw.vertices, &draw.vertexOffset);
			lastVbo = draw.vertices;
			lastVboOffset = draw.vertexOffset;
		}
		countGpuProfileDraw();
		if(draw.indices){
			if(draw.indices != lastIbo || draw.indexOffset != lastIboOffset){
				vkCmdBindIndexBuffer(cmd, draw.indices, draw.indexOffset, VK_INDEX_TYPE_UINT16);
				lastIbo = draw.indices;
				lastIboOffset = draw.indexOffset;
			}
			vkCmdDrawIndexed(cmd, draw.count, 1, draw.first, 0, 0);
		}else
			vkCmdDraw(cmd, draw.count, 1, draw.first, 0);
	}
}

Raster *getPhysicalScopeRaster(void)
{
	return gScopeCapture && gScopeFrameValid ?
		gWristPanels[WRIST_PANEL_COUNT].raster : nil;
}

static struct PdaCaptureState {
	WristPanelTarget target;
	int32 width = 0, height = 0;
	VkImage readbackImage = VK_NULL_HANDLE;
	VkDeviceMemory readbackMemory = VK_NULL_HANDLE;
	VkBuffer stagingBuffer = VK_NULL_HANDLE;
	VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
	void *stagingMapped = nullptr;
	VkDeviceSize stagingSize = 0;
	bool32 readbackLayoutValid = 0;
	bool32 pending = 0;
	bool32 inFlight = 0;
	uint32 frameIndex = 0;
	uint64 submitSerial = 0;
	int32 reqWidth = 0, reqHeight = 0;
} gPdaCapture;

static void
destroyPdaCaptureResources(void)
{
	if(gvk.device == VK_NULL_HANDLE)
		return;
	destroyWristPanelTarget(gPdaCapture.target);
	if(gPdaCapture.readbackImage)
		vkDestroyImage(gvk.device, gPdaCapture.readbackImage, nil);
	if(gPdaCapture.readbackMemory)
		vkFreeMemory(gvk.device, gPdaCapture.readbackMemory, nil);
	if(gPdaCapture.stagingMapped)
		vkUnmapMemory(gvk.device, gPdaCapture.stagingMemory);
	if(gPdaCapture.stagingBuffer)
		vkDestroyBuffer(gvk.device, gPdaCapture.stagingBuffer, nil);
	if(gPdaCapture.stagingMemory)
		vkFreeMemory(gvk.device, gPdaCapture.stagingMemory, nil);
	gPdaCapture = {};
}

static bool32
ensurePdaCaptureTarget(int32 width, int32 height)
{
	if(width <= 0 || height <= 0 || gvk.renderPass == VK_NULL_HANDLE)
		return 0;
	if(gPdaCapture.width == width && gPdaCapture.height == height &&
	   gPdaCapture.target.pass == gvk.renderPass &&
	   gPdaCapture.target.framebuffer != VK_NULL_HANDLE &&
	   gPdaCapture.readbackImage != VK_NULL_HANDLE &&
	   gPdaCapture.stagingBuffer != VK_NULL_HANDLE)
		return 1;

	const bool32 pending = gPdaCapture.pending;
	const int32 reqW = gPdaCapture.reqWidth;
	const int32 reqH = gPdaCapture.reqHeight;
	destroyPdaCaptureResources();
	gPdaCapture.pending = pending;
	gPdaCapture.reqWidth = reqW;
	gPdaCapture.reqHeight = reqH;

	if(!ensureOffscreenTarget(gPdaCapture.target, width, height, 0, -1))
		return 0;

	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
	imageInfo.extent.width = (uint32)width;
	imageInfo.extent.height = (uint32)height;
	imageInfo.extent.depth = 1;
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = 1;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &gPdaCapture.readbackImage) != VK_SUCCESS){
		destroyPdaCaptureResources();
		return 0;
	}
	VkMemoryRequirements req;
	vkGetImageMemoryRequirements(gvk.device, gPdaCapture.readbackImage, &req);
	uint32 memType = 0;
	if(!findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &memType)){
		destroyPdaCaptureResources();
		return 0;
	}
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = req.size;
	allocInfo.memoryTypeIndex = memType;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &gPdaCapture.readbackMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, gPdaCapture.readbackImage, gPdaCapture.readbackMemory, 0) != VK_SUCCESS){
		destroyPdaCaptureResources();
		return 0;
	}

	const VkDeviceSize byteSize = (VkDeviceSize)width * (VkDeviceSize)height * 4u;
	if(!createBuffer(byteSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &gPdaCapture.stagingBuffer, &gPdaCapture.stagingMemory, nil) ||
	   vkMapMemory(gvk.device, gPdaCapture.stagingMemory, 0, byteSize, 0, &gPdaCapture.stagingMapped) != VK_SUCCESS){
		destroyPdaCaptureResources();
		return 0;
	}
	gPdaCapture.stagingSize = byteSize;
	gPdaCapture.width = width;
	gPdaCapture.height = height;
	return 1;
}

static VkImage
renderOffscreenPass(WristPanelTarget &panel, int32 width, int32 height,
                    int32 panelIndex, VkDescriptorSet scopeScene,
                    const float32 *scopeProjection, bool32 mirror,
                    bool32 includePdaFirstPerson = 0)
{
	const bool32 multisampled = gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	VkImage source = multisampled ? panel.extra : panel.colour;
	if(!panel.sourceLayoutValid){
		VkImageMemoryBarrier barrier = {};
		barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		barrier.image = source;
		barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		barrier.subresourceRange.levelCount = 1;
		barrier.subresourceRange.layerCount = gvk.viewCount;
		vkCmdPipelineBarrier(gvk.frameCommands,
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			0, 0, nil, 0, nil, 1, &barrier);
		panel.sourceLayoutValid = 1;
	}

	VkClearValue clears[3];
	memset(clears, 0, sizeof(clears));
	if(scopeScene){
		for(int i = 0; i < 3; i++)
			clears[0].color.float32[i] = (!DebugVisualization::Show(DebugVisualization::Sky) || DebugVisualization::IsOverdraw()) ? 0.0f : gvk.clearColour[i];
		clears[0].color.float32[3] = 1.0f;
	}
	clears[1].depthStencil.depth = 1.0f;
	VkRenderPassBeginInfo passInfo = {};
	passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	passInfo.renderPass = gvk.renderPass;
	passInfo.framebuffer = panel.framebuffer;
	passInfo.renderArea.extent.width = (uint32)width;
	passInfo.renderArea.extent.height = (uint32)height;
	passInfo.clearValueCount =
		(multisampled || gvk.sgsrMode != SGSR_OFF) ? 3 : 2;
	passInfo.pClearValues = clears;
	vkCmdBeginRenderPass(gvk.frameCommands, &passInfo,
	                     VK_SUBPASS_CONTENTS_INLINE);
	invalidateCommandBindCache();

	VkDescriptorSet sceneSet = scopeScene ? scopeScene : getSceneDescriptor();
	vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        getPipelineLayout(), 0, 1, &sceneSet, 0, nil);
	VkViewport viewport = {};
	viewport.width = (float32)width;
	viewport.height = (float32)height;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent.width = (uint32)width;
	scissor.extent.height = (uint32)height;
	flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &viewport);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &scissor);

	gvk.wristPanelOffscreen = 1;
	if(scopeScene){
		rebindEnvironmentDescriptor(gvk.frameCommands);
		replayScopeDraws(gScopeWorldDraws, scopeProjection, mirror, includePdaFirstPerson);
		if(mirror || includePdaFirstPerson) replayScopeDraws(gMirrorHandDraws, scopeProjection, mirror, includePdaFirstPerson);
		if(includePdaFirstPerson) replayScopeDraws(gPdaWeaponDraws, scopeProjection, 0, 1);
	}else if(panelIndex >= 0)
		gvk.wristPanelRenderer[panelIndex]();
	gvk.wristPanelOffscreen = 0;
	flushStaticInstances();
	vkCmdEndRenderPass(gvk.frameCommands);
	return source;
}

static void
renderWristPanelTarget(int32 index, VkDescriptorSet scopeScene = VK_NULL_HANDLE,
                      const float32 *scopeProjection = nil, bool32 mirror = 0,
                      bool32 includePdaFirstPerson = 0)
{
	WristPanelTarget &panel = gWristPanels[index];
	if(!ensureWristPanelTarget(index))
		return;

	int32 width, height;
	panelDimensions(index, width, height);
	VkImage source = renderOffscreenPass(panel, width, height, index, scopeScene, scopeProjection, mirror, includePdaFirstPerson);
	copyWristPanelToRaster(panel, source, width, height);
}

void setPdaCameraWanted(bool32 wanted)
{
	gPdaCameraWanted = wanted;
	if(!wanted)
		gPdaCameraCullPoseValid = gPdaCameraCullProjValid = gPdaCameraCullProjDirty = 0;
}
bool32 isPdaCameraCaptureActive(void) { return gPdaCameraCapture; }

void setPdaCameraFrame(const float32 position[3], const float32 right[3],
    const float32 up[3], const float32 forward[3], float32 verticalFov, float32 aspect)
{
	if((!gPdaCameraWanted && !gPdaCameraCapture) || !position || !right || !up || !forward) return;
	memcpy(gPdaCameraPosition, position, sizeof(gPdaCameraPosition));
	memcpy(gPdaCameraRight, right, sizeof(gPdaCameraRight));
	memcpy(gPdaCameraUp, up, sizeof(gPdaCameraUp));
	memcpy(gPdaCameraForward, forward, sizeof(gPdaCameraForward));
	gPdaCameraFov = verticalFov;
	gPdaCameraAspect = aspect;
	gPdaCameraCullPoseValid = 1;
	gPdaCameraCullProjDirty = 1;
	if(!gPdaCameraCapture) return;
	float32 test[16];
	gPdaCameraFrameValid = PhysicalScopeMath::projection(test, gvk.worldToPlay,
		position, right, up, forward, verticalFov, aspect);
}

Raster *getPdaCameraRaster(void)
{
	if(!gPdaCameraCapture || !gPdaCameraFrameValid) return nil;
	return gWristPanels[PdaCameraTargetIndex].rasterFilled ?
		gWristPanels[PdaCameraTargetIndex].raster : nil;
}

void getSceneResolution(int32 *widthOut, int32 *heightOut)
{
	if(widthOut) *widthOut = (int32)gvk.sceneWidth;
	if(heightOut) *heightOut = (int32)gvk.sceneHeight;
}

bool32 requestPdaCameraCapture(int32 width, int32 height)
{
	if(!gvk.initialised || gPdaCapture.pending || gPdaCapture.inFlight) return 0;
	if(width < 64 || height < 64 || width > 4096 || height > 4096) return 0;
	gPdaCapture.reqWidth = width;
	gPdaCapture.reqHeight = height;
	gPdaCapture.pending = 1;
	return 1;
}

bool32 pollPdaCameraCapture(uint8 **rgbaOut, int32 *widthOut, int32 *heightOut)
{
	if(!rgbaOut || !widthOut || !heightOut) return 0;
	if(!gvk.initialised || !gPdaCapture.inFlight) return 0;
	if(gFrameSubmitSerial < gPdaCapture.submitSerial) return 0;
	const FrameContext &frame = gvk.frames[gPdaCapture.frameIndex];
	if(frame.submissionPending && vkGetFenceStatus(gvk.device, frame.fence) != VK_SUCCESS)
		return 0;
	if(!gPdaCapture.stagingMapped || gPdaCapture.width <= 0 || gPdaCapture.height <= 0){
		gPdaCapture.inFlight = 0;
		return 0;
	}
	const size_t pixelCount = (size_t)gPdaCapture.width * (size_t)gPdaCapture.height;
	uint8 *copy = new uint8[pixelCount * 4u];
	const uint8 *src = static_cast<const uint8 *>(gPdaCapture.stagingMapped);
	memcpy(copy, src, pixelCount * 4u);
	for(size_t i = 3; i < pixelCount * 4u; i += 4u)
		copy[i] = 255;
	*rgbaOut = copy;
	*widthOut = gPdaCapture.width;
	*heightOut = gPdaCapture.height;
	gPdaCapture.inFlight = 0;
	return 1;
}

void releasePdaCameraCapture(uint8 *rgba)
{
	delete[] rgba;
}

static void
buildPdaCameraScene(SceneData &scene, float32 aspect, int32 width, int32 height)
{
	scene = *getSceneData();
	PhysicalScopeMath::projection(scene.viewProj[0], gvk.worldToPlay,
		gPdaCameraPosition, gPdaCameraRight, gPdaCameraUp, gPdaCameraForward,
		gPdaCameraFov, aspect);
	memcpy(scene.viewProj[1], scene.viewProj[0], sizeof(scene.viewProj[0]));
	memcpy(scene.previousViewProj, scene.viewProj, sizeof(scene.viewProj));
	scene.reflectionParams[0] = scene.reflectionParams[1] = 0.0f;
	scene.waterParams1[3] = 0.0f;
	scene.lightCount[2] = (float32)width;
	scene.lightCount[3] = (float32)height;
	for(int i = 0; i < 3; i++)
		scene.neoRimView[i] = gvk.worldToPlay[i]*gPdaCameraForward[0]+
			gvk.worldToPlay[4+i]*gPdaCameraForward[1]+gvk.worldToPlay[8+i]*gPdaCameraForward[2];
	for(int i = 0; i < 3; i++)
		scene.im2dParams[i+1] = gvk.worldToPlay[i]*gPdaCameraPosition[0]+
			gvk.worldToPlay[4+i]*gPdaCameraPosition[1]+
			gvk.worldToPlay[8+i]*gPdaCameraPosition[2]+gvk.worldToPlay[12+i];
}

static void
renderPdaCamera(void)
{
	if(!gPdaCameraCapture || !gPdaCameraFrameValid) return;

	// 1. Live viewfinder texture (640x480)
	{
		int32 vw = 0, vh = 0;
		panelDimensions(PdaCameraTargetIndex, vw, vh);
		SceneData scene;
		buildPdaCameraScene(scene, gPdaCameraAspect, vw, vh);
		renderWristPanelTarget(PdaCameraTargetIndex,
			uploadPhysicalScopeScene(scene, 1 + VEHICLE_MIRROR_COUNT),
			scene.viewProj[0], 0, 1);
	}

	// 2. Single-shot high-resolution capture to staging buffer
	if(gPdaCapture.pending && !gPdaCapture.inFlight){
		gPdaCapture.pending = 0;
		const int32 cw = gPdaCapture.reqWidth;
		const int32 ch = gPdaCapture.reqHeight;
		if(ensurePdaCaptureTarget(cw, ch)){
			SceneData capScene;
			buildPdaCameraScene(capScene, (float32)cw / (float32)ch, cw, ch);
			VkImage source = renderOffscreenPass(gPdaCapture.target, cw, ch, -1,
				uploadPhysicalScopeScene(capScene, 2 + VEHICLE_MIRROR_COUNT),
				capScene.viewProj[0], 0, 1);

			VkImageMemoryBarrier pre[2] = {};
			pre[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			pre[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			pre[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			pre[0].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
			pre[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			pre[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			pre[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			pre[0].image = source;
			pre[0].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			pre[0].subresourceRange.levelCount = 1;
			pre[0].subresourceRange.layerCount = gvk.viewCount;

			pre[1] = pre[0];
			pre[1].srcAccessMask = 0;
			pre[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			pre[1].oldLayout = gPdaCapture.readbackLayoutValid ?
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
			pre[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			pre[1].image = gPdaCapture.readbackImage;
			pre[1].subresourceRange.layerCount = 1;
			vkCmdPipelineBarrier(gvk.frameCommands,
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nil, 0, nil, 2, pre);

			VkImageBlit blit = {};
			blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			blit.srcSubresource.layerCount = 1;
			blit.srcOffsets[1].x = cw;
			blit.srcOffsets[1].y = ch;
			blit.srcOffsets[1].z = 1;
			blit.dstSubresource = blit.srcSubresource;
			blit.dstOffsets[1] = blit.srcOffsets[1];
			vkCmdBlitImage(gvk.frameCommands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
				gPdaCapture.readbackImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
				1, &blit, VK_FILTER_NEAREST);

			VkImageMemoryBarrier mid[2] = {};
			mid[0] = pre[0];
			mid[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			mid[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
			mid[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			mid[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

			mid[1] = pre[1];
			mid[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			mid[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
			mid[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
			mid[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
			vkCmdPipelineBarrier(gvk.frameCommands, VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
				0, 0, nil, 0, nil, 2, mid);

			VkBufferImageCopy copy = {};
			copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			copy.imageSubresource.layerCount = 1;
			copy.imageExtent.width = (uint32)cw;
			copy.imageExtent.height = (uint32)ch;
			copy.imageExtent.depth = 1;
			vkCmdCopyImageToBuffer(gvk.frameCommands, gPdaCapture.readbackImage,
				VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, gPdaCapture.stagingBuffer, 1, &copy);

			VkBufferMemoryBarrier hostBarrier = {};
			hostBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
			hostBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			hostBarrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			hostBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			hostBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			hostBarrier.buffer = gPdaCapture.stagingBuffer;
			hostBarrier.offset = 0;
			hostBarrier.size = gPdaCapture.stagingSize;
			vkCmdPipelineBarrier(gvk.frameCommands, VK_PIPELINE_STAGE_TRANSFER_BIT,
				VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nil, 1, &hostBarrier, 0, nil);

			gPdaCapture.readbackLayoutValid = 1;
			gPdaCapture.frameIndex = gvk.activeFrame;
			gPdaCapture.submitSerial = gFrameSubmitSerial + 1;
			gPdaCapture.inFlight = 1;
		}
	}
}

bool32 setVehicleMirrorFrame(int32 mirror, const float32 centre[3],
    const float32 right[3], const float32 up[3], const float32 normal[3],
    float32 halfWidth, float32 halfHeight, const float32 head[3],
    float32 drawDistance, int32 resolution, uint32 updateInterval)
{
	if(mirror < 0 || mirror >= VEHICLE_MIRROR_COUNT || !gvk.frameCommands ||
	   resolution < 0 || resolution >= VEHICLE_MIRROR_RESOLUTION_COUNT) return 0;
	auto &view = gMirrorViews[mirror];
	view.valid = VehicleMirrorProjection::build(view.projection, view.virtualEye,
		view.direction, gvk.worldToPlay, centre, right, up, normal, halfWidth, halfHeight, head, drawDistance);
	if(!view.valid) return 0;
	VehicleMirrorProjection::extractPlanes(view.projection, view.cullPlanes);
	view.target = MirrorTargetStart + resolution*VEHICLE_MIRROR_COUNT + mirror;
	auto &history = gMirrorHistory[mirror];
	const auto &panel = gWristPanels[view.target];
	history.ready = history.ready && history.target == view.target &&
		gMirrorFrame-history.seen <= 1 && panel.rasterFilled && panel.pass == gvk.renderPass;
	history.target = view.target;
	history.seen = gMirrorFrame;
	view.refresh = !history.ready || gMirrorFrame-history.updated >= updateInterval;
	gMirrorCollect |= view.refresh;
	gMirrorHands |= view.refresh;
	return 1;
}

Raster *
getVehicleMirrorRaster(int32 mirror)
{
	if(mirror < 0 || mirror >= VEHICLE_MIRROR_COUNT || !gMirrorViews[mirror].valid) return nil;
	return gMirrorHistory[mirror].ready ? gWristPanels[gMirrorViews[mirror].target].raster : nil;
}

static void
renderVehicleMirrors(void)
{
	for(int32 mirror = 0; mirror < VEHICLE_MIRROR_COUNT; mirror++){
		const auto &view = gMirrorViews[mirror];
		if(!view.valid || !view.refresh) continue;
		const int32 target = view.target;
		SceneData scene = *getSceneData();
		for(auto &eye : scene.viewProj) memcpy(eye, view.projection, sizeof(eye));
		memcpy(scene.previousViewProj, scene.viewProj, sizeof(scene.viewProj));
		scene.reflectionParams[0] = scene.reflectionParams[1] = 0.0f;
		scene.waterParams1[3] = 0.0f;
		int32 width, height;
		panelDimensions(target, width, height);
		scene.lightCount[2] = (float32)width;
		scene.lightCount[3] = (float32)height;
		for(int i = 0; i < 3; i++){
			scene.neoRimView[i] = view.direction[i];
			scene.im2dParams[i+1] = view.virtualEye[i];
		}
		renderWristPanelTarget(target, uploadPhysicalScopeScene(scene, 1+mirror), view.projection, 1);
		gMirrorHistory[mirror].ready = gWristPanels[target].rasterFilled && gWristPanels[target].pass == gvk.renderPass;
		gMirrorHistory[mirror].updated = gMirrorFrame;
	}
}

// The world has finished, but the final post pass has not run. Render the
// magnified scene, then load the original colour/depth to composite the lens
// at its real world position in both eyes. No previous-frame optic latency.
static void
renderPhysicalScope(void)
{
	if(!gScopeCapture || !gScopeFrameValid || gScopeLensDraws.empty()) return;
	SceneData scene = *getSceneData();
	if(!PhysicalScopeMath::projection(scene.viewProj[0], gvk.worldToPlay,
	       gScopePosition, gScopeRight, gScopeUp, gScopeForward,
	       gScopeFov, gScopeAspect)) return;
	memcpy(scene.viewProj[1], scene.viewProj[0], sizeof(scene.viewProj[0]));
	memcpy(scene.previousViewProj, scene.viewProj, sizeof(scene.viewProj));
	// Screen-space reflections belong to the eye cameras, not this optic.
	scene.reflectionParams[0] = scene.reflectionParams[1] = 0.0f;
	scene.waterParams1[3] = 0.0f;
	scene.lightCount[2] = scene.lightCount[3] = 512.0f;
	for(int i=0;i<3;i++) scene.neoRimView[i]=gvk.worldToPlay[i]*gScopeForward[0]+
		gvk.worldToPlay[4+i]*gScopeForward[1]+gvk.worldToPlay[8+i]*gScopeForward[2];
	for(int i = 0; i < 3; i++)
		scene.im2dParams[i+1] = gvk.worldToPlay[i]*gScopePosition[0]+
			gvk.worldToPlay[4+i]*gScopePosition[1]+
			gvk.worldToPlay[8+i]*gScopePosition[2]+gvk.worldToPlay[12+i];
	renderWristPanelTarget(WRIST_PANEL_COUNT, uploadPhysicalScopeScene(scene), scene.viewProj[0]);

	// Order the original scene's stored colour/depth/motion writes before
	// attachment loads. The lens texture has its own transfer->sample barrier.
	VkMemoryBarrier memory = {};
	memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	memory.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	memory.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
		VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
		VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	vkCmdPipelineBarrier(gvk.frameCommands, stages, stages, 0, 1, &memory,
		0, nil, 0, nil);
	VkRenderPassBeginInfo pass = {};
	pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	pass.renderPass = gScopeLoadPass;
	pass.framebuffer = gvk.frames[gvk.activeFrame].sceneFramebuffer;
	pass.renderArea.extent = { gvk.sceneWidth, gvk.sceneHeight };
	vkCmdBeginRenderPass(gvk.frameCommands, &pass, VK_SUBPASS_CONTENTS_INLINE);
	invalidateCommandBindCache();
	VkViewport viewport = {};
	viewport.width = (float32)gvk.sceneWidth;
	viewport.height = (float32)gvk.sceneHeight;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent = pass.renderArea.extent;
	flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &viewport);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &scissor);
	VkDescriptorSet mainScene = getSceneDescriptor();
	vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
		getPipelineLayout(), 0, 1, &mainScene, 0, nil);
	rebindEnvironmentDescriptor(gvk.frameCommands);
	replayScopeDraws(gScopeLensDraws);
	flushStaticInstances();
	vkCmdEndRenderPass(gvk.frameCommands);
}

// Called from beginFrame with the command buffer recording and no render pass
// open yet. Everything the callbacks draw lands in their own texture.
static void
renderWristPanels(void)
{
	bool32 any = 0;
	for(int32 index = 0; index < WRIST_PANEL_COUNT; index++)
		if(gvk.wristPanelWanted[index] && gvk.wristPanelRenderer[index])
			any = 1;
	if(!any){
		for(int32 index = 0; index < WRIST_PANEL_COUNT; index++)
			gvk.wristPanelWanted[index] = 0;
		return;
	}

	// The draw paths refuse to record outside a frame, and a pipeline miss has
	// to defer rather than compile -- this driver does not return from a
	// compile while a pass is open. Both are keyed off inFrame, and from here
	// on both are true.
	gvk.inFrame = 1;
	gFxaaIntegerStencilActive=0;
	for(int32 index = 0; index < WRIST_PANEL_COUNT; index++){
		const bool32 wanted = gvk.wristPanelWanted[index];
		// One-shot: the game arms this every frame the panel is on screen, so
		// a menu or loading frame stops feeding it without extra bookkeeping.
		gvk.wristPanelWanted[index] = 0;
		if(wanted && gvk.wristPanelRenderer[index])
			renderWristPanelTarget(index);
	}
}

void
setWristPanelRenderer(int32 panel, void (*renderer)(void))
{
	if(panel >= 0 && panel < WRIST_PANEL_COUNT)
		gvk.wristPanelRenderer[panel] = renderer;
}

void
setWristPanelWanted(int32 panel, bool32 wanted)
{
	if(panel >= 0 && panel < WRIST_PANEL_COUNT)
		gvk.wristPanelWanted[panel] = wanted;
}

Raster*
getWristPanelRaster(int32 panel)
{
	if(panel < 0 || panel >= WRIST_PANEL_COUNT)
		return nil;
	return gWristPanels[panel].rasterFilled ? gWristPanels[panel].raster : nil;
}

bool32
beginFrame(VkImage colourImage, VkImageView colourView, VkImageView foveationView)
{
	gFxaaIntegerStencilActive=0;
	resetFrameBeginStats();
	resetAtomicSubmissionStats();
	if(!gvk.initialised || gvk.inFrame)
		return 0;
	gGpuRecordingActive=0;
	const bool measure = gvk.frameTimestampEnabled != 0;
	const double beginStarted = measure ? frameBeginNowMs() : 0.0;
	double sectionStarted = beginStarted;
	// DoFade supplies this frame's opacity. Menus/early returns must not
	// inherit an opaque loading mask from a previous frame.
	gvk.postFxConstants.screenFade[3] = 0.0f;
	(void)colourImage;

	// Anything a previous frame had to defer is built here, before a render
	// pass is open. Compiling inside one does not return on this driver.
	compilePendingPipelines(measure ? &gFrameBeginStats : nil);
	if(measure) gFrameBeginStats.pipelineMs = (float32)(frameBeginNowMs()-sectionStarted);

	const uint32 frameIndex = gvk.nextFrame;
	FrameContext &frame = gvk.frames[frameIndex];
	if(frame.submissionPending){
		// Wait only when this particular slot comes around again. The other
		// slot remains on the GPU while the CPU records the new frame.
		if(measure) sectionStarted = frameBeginNowMs();
		if(vkWaitForFences(gvk.device, 1, &frame.fence, VK_TRUE,
		                   UINT64_MAX) != VK_SUCCESS)
			return 0;
		if(measure) gFrameBeginStats.fenceWaitMs = (float32)(frameBeginNowMs()-sectionStarted);
		frame.submissionPending = 0;
		// Both timestamp readback and deferred resource destruction are now
		// non-blocking and safe for this retired slot.
		if(measure) sectionStarted = frameBeginNowMs();
		readCompletedFrameTimestamps(frame);
		if(measure){
			gFrameBeginStats.timestampMs = (float32)(frameBeginNowMs()-sectionStarted);
			gFrameBeginStats.retiredBuffers = (uint32)retiredBuffers[frameIndex].size();
			gFrameBeginStats.retiredImages = (uint32)retiredImages[frameIndex].size();
			gFrameBeginStats.retiredDescriptors = (uint32)retiredDescriptorSets[frameIndex].size();
			gFrameBeginStats.uploadCommands = (uint32)frameUploadCommands[frameIndex].size();
			sectionStarted = frameBeginNowMs();
		}
		flushRetired(frameIndex);
		if(measure) gFrameBeginStats.retirementMs = (float32)(frameBeginNowMs()-sectionStarted);
		if(frame.hizValid && frame.hizMapped != nil && shouldRecordGpuWorldOcclusion() && gvk.firstPersonActive)
			ingestGpuWorldOcclusion(frame.hizMapped, gvk.viewCount,
			                        frame.hizViewProj, frame.hizWorldToPlay,
			                        frame.hizHeadPos, frame.hizHeadQuat);
	}
	frame.hizValid = 0;
	frame.hizRecorded = 0;
	if(!shouldRecordGpuWorldOcclusion() || !gvk.firstPersonActive)
		clearGpuWorldOcclusion();
	gvk.activeFrame = frameIndex;
	frame.reflectionCoverageComplete = 1;
	gvk.frameCommands = frame.commandBuffer;
	setStateFrame(frameIndex);

	// OpenXR rotates through a fixed swapchain image set. Cache one post-pass
	// framebuffer for each (frame slot, colour view) pair. The private
	// scene/depth framebuffer belongs permanently to the frame slot.
	frame.framebuffer = VK_NULL_HANDLE;
	for(uint32 i = 0; i < frame.numFramebuffers; i++)
		if(frame.framebufferColourViews[i] == colourView){
			frame.framebuffer = frame.framebuffers[i];
			break;
		}
	if(frame.framebuffer == VK_NULL_HANDLE){
		if(frame.numFramebuffers >= MAX_FRAMEBUFFERS_PER_CONTEXT){
			VKERR("OpenXR framebuffer cache exhausted");
			return 0;
		}
		const uint32 postBaseCount =
			(gvk.sgsrMode == SGSR2_RESOLVED_TEMPORAL_V3 ||
			 gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY) ? 2u : 1u;
		VkImageView attachments[3] = {
			colourView, frame.resolvedHistoryView, VK_NULL_HANDLE
		};
		uint32 postAttachmentCount = postBaseCount;
		if(gvk.fragmentDensityMapEnabled){
			if(foveationView == VK_NULL_HANDLE)
				return 0;
			attachments[postBaseCount] = foveationView;
			postAttachmentCount = postBaseCount + 1u;
		}
		VkFramebufferCreateInfo framebufferInfo = {};
		framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
		framebufferInfo.renderPass = gvk.postFxRenderPass;
		framebufferInfo.attachmentCount = postAttachmentCount;
		framebufferInfo.pAttachments = attachments;
		framebufferInfo.width = gvk.width;
		framebufferInfo.height = gvk.height;
		// Multiview derives the layer count from the view mask, so the
		// framebuffer itself is declared single-layer.
		framebufferInfo.layers = 1;
		VkFramebuffer framebuffer = VK_NULL_HANDLE;
		if(vkCreateFramebuffer(gvk.device, &framebufferInfo, nil,
		                       &framebuffer) != VK_SUCCESS)
			return 0;
		const uint32 cacheSlot = frame.numFramebuffers++;
		frame.framebufferColourViews[cacheSlot] = colourView;
		frame.framebuffers[cacheSlot] = framebuffer;
		frame.framebuffer = framebuffer;
		if(measure) gFrameBeginStats.framebufferCreated = 1;
		VKLOG("cached OpenXR framebuffer frame=%u image=%u",
		      frameIndex, cacheSlot);
	}
	if(gvk.fragmentDensityMapEnabled){
		frame.sceneFramebuffer = VK_NULL_HANDLE;
		for(uint32 i = 0; i < frame.numSceneFramebuffers; i++)
			if(frame.sceneFdmViews[i] == foveationView){
				frame.sceneFramebuffer = frame.sceneFramebuffers[i];
				break;
			}
		if(frame.sceneFramebuffer == VK_NULL_HANDLE){
			if(frame.numSceneFramebuffers >= MAX_FRAMEBUFFERS_PER_CONTEXT){
				VKERR("OpenXR FDM scene framebuffer cache exhausted");
				return 0;
			}
			VkFramebuffer sceneFb = VK_NULL_HANDLE;
			if(!createSceneFramebufferWithFdm(frame, foveationView, &sceneFb))
				return 0;
			const uint32 cacheSlot = frame.numSceneFramebuffers++;
			frame.sceneFdmViews[cacheSlot] = foveationView;
			frame.sceneFramebuffers[cacheSlot] = sceneFb;
			frame.sceneFramebuffer = sceneFb;
		}
	}

	vkResetCommandBuffer(gvk.frameCommands, 0);

	VkCommandBufferBeginInfo beginInfo = {};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	vkBeginCommandBuffer(gvk.frameCommands, &beginInfo);
	VkImageMemoryBarrier sceneWriteBarrier = {};
	sceneWriteBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	sceneWriteBarrier.srcAccessMask = frame.sceneColourInitialised ?
		VK_ACCESS_SHADER_READ_BIT : 0;
	sceneWriteBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	sceneWriteBarrier.oldLayout = frame.sceneColourInitialised ?
		VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
	sceneWriteBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	sceneWriteBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	sceneWriteBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	sceneWriteBarrier.image = frame.sceneColourImage;
	sceneWriteBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	sceneWriteBarrier.subresourceRange.levelCount = 1;
	sceneWriteBarrier.subresourceRange.layerCount = gvk.viewCount;
	vkCmdPipelineBarrier(gvk.frameCommands,
		frame.sceneColourInitialised ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT :
		VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		0, 0, nil, 0, nil, 1, &sceneWriteBarrier);
	frame.sceneColourInitialised = 1;
	if(gvk.sgsrMode == SGSR2_RESOLVED_TEMPORAL_V3 ||
	   gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY){
		VkImageMemoryBarrier historyWriteBarrier = {};
		historyWriteBarrier.sType =
			VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		historyWriteBarrier.srcAccessMask =
			frame.resolvedHistoryInitialised ? VK_ACCESS_SHADER_READ_BIT : 0;
		historyWriteBarrier.dstAccessMask =
			VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		historyWriteBarrier.oldLayout =
			frame.resolvedHistoryInitialised ?
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL :
			VK_IMAGE_LAYOUT_UNDEFINED;
		historyWriteBarrier.newLayout =
			VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		historyWriteBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		historyWriteBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		historyWriteBarrier.image = frame.resolvedHistoryImage;
		historyWriteBarrier.subresourceRange.aspectMask =
			VK_IMAGE_ASPECT_COLOR_BIT;
		historyWriteBarrier.subresourceRange.levelCount = 1;
		historyWriteBarrier.subresourceRange.layerCount = gvk.viewCount;
		vkCmdPipelineBarrier(gvk.frameCommands,
			frame.resolvedHistoryInitialised ?
			VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT :
			VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			0, 0, nil, 0, nil, 1, &historyWriteBarrier);
		frame.resolvedHistoryInitialised = 1;
	}
	frame.gpuTimingActive=gvk.frameTimestampEnabled && frame.timestampQueryPool!=VK_NULL_HANDLE;
	frame.gpuEpoch=gGpuEpoch;frame.gpuSourceId=gGpuSourceId;frame.gpuSourceStartNs=gGpuSourceStartNs;
	frame.gpuProfile.Reset(frame.gpuTimingActive && GpuPassProfile::ShouldSample(frame.gpuSourceId));
	resetStaticReuseSample(0,0); // Feasibility audit disabled for acceptance benchmarks.
	if(frame.gpuTimingActive){
		vkCmdResetQueryPool(gvk.frameCommands,
		                    frame.timestampQueryPool, 0, frame.gpuProfile.sampled?GpuPassProfile::QueryCount:2);
		vkCmdWriteTimestamp(gvk.frameCommands,
		                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
		                    frame.timestampQueryPool, 0);
	}
	gGpuRecordingActive=frame.gpuTimingActive;

	// Safe to rewind the immediate-mode allocator here: the fence wait above
	// already guarantees the previous frame finished reading it.
	discardDebugWires();
	resetDynamic();
	gvk.motionFrameSerial++;
	SceneData *scene = getSceneData();
	for(int32 eye = 0; eye < 2; eye++){
		memcpy(scene->previousViewProj[eye],
		       gvk.temporalHistoryValid ?
		       gvk.previousStereoViewProjectionUnjittered[eye] :
		       gvk.stereoViewProjectionUnjittered[eye], sizeof(float32)*16);
		memcpy(gvk.previousStereoViewProjection[eye],
		       gvk.stereoViewProjection[eye], sizeof(float32)*16);
		memcpy(gvk.previousStereoViewProjectionUnjittered[eye],
		       gvk.stereoViewProjectionUnjittered[eye], sizeof(float32)*16);
	}
	// Fog is linear between the two planes the game supplies. Without it
	// the world simply stops at the far clip, which reads as half-drawn
	// buildings hanging in clear air from anything with altitude.
	{
		const float32 range = gvk.fogEnd-gvk.fogStart;
		const bool32 usable = range > 0.001f;
		scene->fogParams[0] = gvk.fogStart;
		scene->fogParams[1] = gvk.fogEnd;
		scene->fogParams[2] = usable ? 1.0f/range : 0.0f;
		scene->fogParams[3] = usable ? 1.0f : 0.0f;
		scene->fogColour[0] = gstate.fogColor.red/255.0f;
		scene->fogColour[1] = gstate.fogColor.green/255.0f;
		scene->fogColour[2] = gstate.fogColor.blue/255.0f;
		scene->fogColour[3] = 1.0f;
	}
	// The vehicle env reflection reads the same sky the pass clears to.
	scene->skyColour[0] = gvk.clearColour[0];
	scene->skyColour[1] = gvk.clearColour[1];
	scene->skyColour[2] = gvk.clearColour[2];
	scene->skyColour[3] = 1.0f;
	// Where the interface drew two frames ago -- the same frame whose image
	// the reflections sample -- so a help box never lands on a car body.
	readAndResetCoverage(scene->im2dCoverage);
	scene->lightCount[2] = (float32)gvk.sceneWidth;
	scene->lightCount[3] = (float32)gvk.sceneHeight;
	scene->reflectionParams[0] = gvk.carReflectionIntensity;
	const FrameContext &reflectionPrevious = gvk.frames[
		(frameIndex + NUM_FRAME_CONTEXTS - 1)%NUM_FRAME_CONTEXTS];
	const bool32 reflectionHistoryValid = sceneReflectionsActive() &&
		reflectionPrevious.reflectionHistoryValid;
	scene->reflectionParams[1] = reflectionHistoryValid ? gvk.carReflectionSsr : 0.0f;
	scene->reflectionParams[2] = gvk.carReflectionSsrDistance;
	scene->reflectionParams[3] = gvk.effectsTime;
	memcpy(scene->neoRimStart,gvk.neoValues+1,16);
	memcpy(scene->neoRimEnd,gvk.neoValues+5,16);
	scene->neoParams[0]=gvk.neoValues[0];
	scene->neoParams[1]=gvk.neoValues[9];scene->neoParams[2]=gvk.neoValues[10];scene->neoParams[3]=gvk.neoValues[11];
	scene->neoVehicle[0]=gvk.neoValues[12];scene->neoVehicle[1]=gvk.neoValues[13];
	scene->neoVehicle[2]=0.7f;scene->neoVehicle[3]=1.0f;
	memcpy(scene->neoDiffuse,gvk.neoValues+14,16);memcpy(scene->neoSpec,gvk.neoValues+18,16);
	scene->neoControl[0]=gvk.neoEnabled?1.0f:0.0f;
	NeoRim::CameraForward(gvk.headQuat,scene->neoRimView);
	memcpy(scene->waterParams1, gvk.waterParams,
	       sizeof(scene->waterParams1));
	memcpy(scene->waterParams2, gvk.waterParams+4,
	       sizeof(scene->waterParams2));
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	scene->vizParams[0] = gvk.debugVizActive ? 1.0f : 0.0f;
	scene->vizParams[1] = 0.0f;
	scene->vizParams[2] = 0.0f;
	scene->vizParams[3] = 0.0f;
#endif
	if(!reflectionHistoryValid)
		scene->waterParams1[3] = 0.0f;
	scene->debugVisualization[0] = (float)DebugVisualization::Get().shading;
	scene->debugVisualization[1] = (float)DebugVisualization::Get().range;
	scene->debugVisualization[2] = scene->debugVisualization[3] = 0.0f;
	// Under the previous frame's camera fold for now; the first beginUpdate of
	// this frame re-derives them under the real one.
	refreshScenePointLights();
	refreshSceneReprojection();
	uploadSceneData();

	// The wrist panels render into their own targets here, while the frame is
	// recording but no pass is open yet. It cannot be done later: the frame
	// opens exactly one pass and runs every game draw inside it.
	if(measure) sectionStarted = frameBeginNowMs();
	++gMirrorFrame;
	beginVehicleMirrors();
	gMirrorHandDraws.clear();
	gPdaWeaponDraws.clear();
	gScopeCapture = gScopeWanted && ensureWristPanelTarget(WRIST_PANEL_COUNT);
	gScopeFrameValid = 0;
	gPdaCameraCapture = gPdaCameraWanted && ensureWristPanelTarget(PdaCameraTargetIndex);
	gPdaCameraFrameValid = 0;
	if(!gPdaCameraCapture)
		gPdaCameraCullPoseValid = gPdaCameraCullProjValid = gPdaCameraCullProjDirty = 0;
	else
		gPdaCameraCullProjDirty = 1;
	gScopeDrawRole = 0;
	gScopeWorldDraws.clear();
	gScopeLensDraws.clear();
	beginGpuProfilePass(GpuPassProfile::Wrist);
	renderWristPanels();
	endGpuProfilePass(GpuPassProfile::Wrist);
	if(measure) gFrameBeginStats.wristMs = (float32)(frameBeginNowMs()-sectionStarted);

	// Open the multiview pass for the whole frame. Every draw the game issues
	// has to land inside a render pass; without this they are recorded outside
	// one and the driver faults on the first vkCmdDraw.
	// The clear colour doubles as the sky. Vice City paints its sky as
	// full-screen 2D gradient quads, which on the headset land on the floating
	// panel as a grey glass pane mid-view; the Quest build skips those quads
	// and clears the whole view to the timecycle colour instead.
	VkClearValue clears[3];
	memset(clears, 0, sizeof(clears));
	clears[0].color.float32[0] = !DebugVisualization::Show(DebugVisualization::Sky) || DebugVisualization::IsOverdraw() ? 0.0f : gvk.clearColour[0];
	clears[0].color.float32[1] = !DebugVisualization::Show(DebugVisualization::Sky) || DebugVisualization::IsOverdraw() ? 0.0f : gvk.clearColour[1];
	clears[0].color.float32[2] = !DebugVisualization::Show(DebugVisualization::Sky) || DebugVisualization::IsOverdraw() ? 0.0f : gvk.clearColour[2];
	clears[0].color.float32[3] = 1.0f;
	clears[1].depthStencil.depth = 1.0f;
	clears[2].color.float32[0] = 0.0f;
	clears[2].color.float32[1] = 0.0f;

	gSpaceWarpFrameActive =
		gSpaceWarpPendingMotionView != VK_NULL_HANDLE &&
		gSpaceWarpPendingDepthView != VK_NULL_HANDLE &&
		gSpaceWarpPendingWidth > 0 && gSpaceWarpPendingHeight > 0 &&
		gSpaceWarpPendingDepthFormat != VK_FORMAT_UNDEFINED &&
		(gScopeCapture || gvk.sgsrMode != SGSR_OFF || gvk.hizDepthStorePass != VK_NULL_HANDLE) &&
		ensureSpaceWarpResources(gSpaceWarpPendingDepthFormat);
	const bool32 wantHiz =
		gvk.sgsrMode == SGSR_OFF && gvk.hizPipeline != VK_NULL_HANDLE &&
		gvk.hizDepthStorePass != VK_NULL_HANDLE &&
		shouldRecordGpuWorldOcclusion() && gvk.firstPersonActive;

	VkRenderPassBeginInfo passInfo = {};
	passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	passInfo.renderPass = gvk.renderPass;
	passInfo.framebuffer = frame.sceneFramebuffer;
	if(gScopeCapture) passInfo.renderPass = gScopeStorePass;
	else if(gvk.sgsrMode == SGSR_OFF && gvk.hizDepthStorePass != VK_NULL_HANDLE &&
	        (wantHiz || gSpaceWarpFrameActive)){
		passInfo.renderPass = gvk.hizDepthStorePass;
		frame.hizRecorded = wantHiz ? 1 : 0;
	}
	passInfo.renderArea.extent.width = gvk.sceneWidth;
	passInfo.renderArea.extent.height = gvk.sceneHeight;
	passInfo.clearValueCount =
		(gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT ||
		 gvk.sgsrMode != SGSR_OFF) ? 3 : 2;
	passInfo.pClearValues = clears;
	// Outside both ends of the render pass: in-pass timestamps can measure
	// only one tile (or almost nothing) on the Quest tiler.
	beginGpuProfilePass(GpuPassProfile::Scene);
	vkCmdBeginRenderPass(gvk.frameCommands, &passInfo, VK_SUBPASS_CONTENTS_INLINE);
	invalidateCommandBindCache();

	// Set 0 is the same scene buffer for every world and immediate-mode draw
	// in this frame. All librw scene pipelines share getPipelineLayout(), so
	// bind it once instead of repeating the command for every atomic/primitive.
	VkDescriptorSet sceneSet = getSceneDescriptor();
	vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        getPipelineLayout(), 0, 1, &sceneSet, 0, nil);
	// Set 3: the vehicle env streak texture plus the previous frame's scene
	// colour, which the reflection block reprojects so a car shows the
	// street that actually stands around it. With two frame contexts the
	// other slot's image holds the frame the GPU finished last; the queue
	// serialises against its writes, and after its post pass the image sits
	// in SHADER_READ until that slot begins again.
	{
		const uint32 previousIndex =
			(frameIndex + NUM_FRAME_CONTEXTS - 1)%NUM_FRAME_CONTEXTS;
		const FrameContext &previous = gvk.frames[previousIndex];
		// The reduced copy when there is one, and the frame itself when
		// there is not -- either the player asked for full resolution
		// or the colour format cannot be blitted.
		VkImageView reflectionSource = VK_NULL_HANDLE;
		if(reflectionHistoryValid && previous.sceneReflectionInitialised)
			reflectionSource = previous.sceneReflectionView;
		else if(reflectionHistoryValid && previous.sceneColourInitialised)
			reflectionSource = previous.sceneColourView;
		bindEnvironmentDescriptor(gvk.frameCommands, reflectionSource);
	}

	VkViewport viewport = {};
	viewport.width = (float32)gvk.sceneWidth;
	viewport.height = (float32)gvk.sceneHeight;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent.width = gvk.sceneWidth;
	scissor.extent.height = gvk.sceneHeight;
	flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &viewport);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &scissor);

	gvk.inFrame = 1;
	gFxaaIntegerStencilActive=0;
	if(measure){
		gFrameBeginStats.totalMs = (float32)(frameBeginNowMs()-beginStarted);
		gFrameBeginStats.setupMs = gFrameBeginStats.totalMs-gFrameBeginStats.pipelineMs-
			gFrameBeginStats.fenceWaitMs-gFrameBeginStats.timestampMs-
			gFrameBeginStats.retirementMs-gFrameBeginStats.wristMs;
		if(gFrameBeginStats.setupMs < 0) gFrameBeginStats.setupMs = 0;
		gFrameBeginStats.valid = 1;
	}
	return 1;
}

void
endFrame(void)
{
	if(!gvk.inFrame)
		return;
	FrameContext &frame = gvk.frames[gvk.activeFrame];
	reportImStats();
	// The fold this frame's world draws went out under; the next frame's
	// reflection reprojection moves its probes back into this space.
	memcpy(gvk.worldToPlaySubmitted, gvk.worldToPlay,
	       sizeof(gvk.worldToPlaySubmitted));
	// And the matrices its image was projected with -- see the field comment
	// for why scene.previousViewProj cannot serve here.
	memcpy(gvk.reflectionPrevViewProj, gvk.stereoViewProjectionUnjittered,
	       sizeof(gvk.reflectionPrevViewProj));
	gvk.reflectionPrevValid = sceneReflectionsActive();

	// Make the stored world image visible to the sampled post pass. This is a
	// full-image dependency rather than BY_REGION because FXAA reads adjacent
	// pixels.
	flushStaticInstances();
	flushDebugWires();
	invalidateCommandBindCache();
	vkCmdEndRenderPass(gvk.frameCommands);
	endGpuProfilePass(GpuPassProfile::Scene);
	if(frame.hizRecorded && gvk.hizPipeline != VK_NULL_HANDLE &&
	   frame.hizDescriptor != VK_NULL_HANDLE){
		VkImageMemoryBarrier hizDepthBarrier = {};
		hizDepthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		hizDepthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		hizDepthBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		hizDepthBarrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		hizDepthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		hizDepthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		hizDepthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		hizDepthBarrier.image = frame.depthImage;
		hizDepthBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
		hizDepthBarrier.subresourceRange.levelCount = 1;
		hizDepthBarrier.subresourceRange.layerCount = gvk.viewCount;
		vkCmdPipelineBarrier(gvk.frameCommands,
		                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
		                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
		                     VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		                     0, 0, nil, 0, nil, 1, &hizDepthBarrier);
		vkCmdBindPipeline(gvk.frameCommands, VK_PIPELINE_BIND_POINT_COMPUTE,
		                  gvk.hizPipeline);
		vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_COMPUTE,
		                        gvk.hizPipelineLayout, 0, 1,
		                        &frame.hizDescriptor, 0, nil);
		struct HizPushConstants {
			int32 dims[4];
			float32 extra[4];
		};
		const HizPushConstants hizPush = {
			{ (int32)gvk.sceneWidth, (int32)gvk.sceneHeight,
			  (int32)gvk.sceneSamples, (int32)gvk.viewCount },
			// On foot: ignore < 0.25m (hands/weapons). In vehicle/train: ignore < 2.5m
			// (doors, glass, cabin pillars, hood) so moving vehicle/train windows never occlude roads.
			{ gPlayerInVehicle ? 0.9800f : 0.80f, 0.0f, 0.0f, 0.0f }
		};
		vkCmdPushConstants(gvk.frameCommands, gvk.hizPipelineLayout,
		                   VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(hizPush), &hizPush);
		vkCmdDispatch(gvk.frameCommands, 16, 16, gvk.viewCount);
		VkBufferMemoryBarrier hizHostBarrier = {};
		hizHostBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
		hizHostBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
		hizHostBarrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		hizHostBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		hizHostBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		hizHostBarrier.buffer = frame.hizBuffer;
		hizHostBarrier.offset = 0;
		hizHostBarrier.size = VK_WHOLE_SIZE;
		vkCmdPipelineBarrier(gvk.frameCommands,
		                     VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		                     VK_PIPELINE_STAGE_HOST_BIT,
		                     0, 0, nil, 1, &hizHostBarrier, 0, nil);
		memcpy(frame.hizViewProj, getSceneData()->viewProj, sizeof(frame.hizViewProj));
		memcpy(frame.hizWorldToPlay, gvk.worldToPlaySubmitted, sizeof(frame.hizWorldToPlay));
		memcpy(frame.hizHeadPos, gvk.headPosition, sizeof(frame.hizHeadPos));
		memcpy(frame.hizHeadQuat, gvk.headQuat, sizeof(frame.hizHeadQuat));
		frame.hizValid = 1;
	}
	beginGpuProfilePass(GpuPassProfile::Postprocess);
	beginGpuProfilePass(GpuPassProfile::Scope);
	renderPhysicalScope();
	renderVehicleMirrors();
	renderPdaCamera();
	endGpuProfilePass(GpuPassProfile::Scope);
	recordSpaceWarpPass(frame);
	gSpaceWarpPendingMotionView = VK_NULL_HANDLE;
	gSpaceWarpPendingDepthView = VK_NULL_HANDLE;
	gSpaceWarpFrameActive = 0;
	prepareMotionUniform(frame);
	if(gvk.sgsrMode != SGSR_OFF){
		VkImageMemoryBarrier depthBarrier = {};
		depthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		depthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		depthBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		depthBarrier.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		depthBarrier.image = frame.depthImage;
		depthBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
		depthBarrier.subresourceRange.levelCount = 1;
		depthBarrier.subresourceRange.layerCount = gvk.viewCount;
		vkCmdPipelineBarrier(gvk.frameCommands,
		                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
		                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		                     0, 0, nil, 0, nil, 1, &depthBarrier);

		VkImageMemoryBarrier motionBarrier = {};
		motionBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		motionBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		motionBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		motionBarrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		motionBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		motionBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		motionBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		motionBarrier.image = frame.motionImage;
		motionBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		motionBarrier.subresourceRange.levelCount = 1;
		motionBarrier.subresourceRange.layerCount = gvk.viewCount;
		vkCmdPipelineBarrier(gvk.frameCommands,
		                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
		                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
		                     0, 0, nil, 0, nil, 1, &motionBarrier);

		if(gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY){
			VkRenderPassBeginInfo convertPass = {};
			convertPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
			convertPass.renderPass = gvk.sgsrConvertRenderPass;
			convertPass.framebuffer = frame.sgsrConvertFramebuffer;
			convertPass.renderArea.extent.width = gvk.sceneWidth;
			convertPass.renderArea.extent.height = gvk.sceneHeight;
			vkCmdBeginRenderPass(gvk.frameCommands, &convertPass,
			                     VK_SUBPASS_CONTENTS_INLINE);
			VkViewport convertViewport = {};
			convertViewport.width = (float32)gvk.sceneWidth;
			convertViewport.height = (float32)gvk.sceneHeight;
			convertViewport.maxDepth = 1.0f;
			VkRect2D convertScissor = {};
			convertScissor.extent.width = gvk.sceneWidth;
			convertScissor.extent.height = gvk.sceneHeight;
			flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &convertViewport);
			vkCmdSetScissor(gvk.frameCommands, 0, 1, &convertScissor);
			vkCmdBindPipeline(gvk.frameCommands,
			                  VK_PIPELINE_BIND_POINT_GRAPHICS,
			                  gvk.sgsrConvertPipeline);
			vkCmdBindDescriptorSets(gvk.frameCommands,
			                        VK_PIPELINE_BIND_POINT_GRAPHICS,
			                        gvk.sgsrConvertPipelineLayout, 0, 1,
			                        &frame.sgsrConvertDescriptor, 0, nil);
			countGpuProfileDraw(3,3,0);
			vkCmdDraw(gvk.frameCommands, 3, 1, 0, 0);
			flushStaticInstances();
	vkCmdEndRenderPass(gvk.frameCommands);
		}
	}
	// Take the reduced copy for the reflection first: it reads the scene
	// image as a transfer source, which is a different layout from the
	// one the post pass wants it in.
	const bool32 reduced = reduceSceneForReflection(frame);
	frame.reflectionHistoryValid = sceneReflectionsActive() &&
		frame.reflectionCoverageComplete;
	VkImageMemoryBarrier sceneBarrier = {};
	sceneBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	sceneBarrier.srcAccessMask = reduced ? VK_ACCESS_TRANSFER_READ_BIT :
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	sceneBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	sceneBarrier.oldLayout = reduced ?
		VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL :
		VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	sceneBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	sceneBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	sceneBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	sceneBarrier.image = frame.sceneColourImage;
	sceneBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	sceneBarrier.subresourceRange.levelCount = 1;
	sceneBarrier.subresourceRange.layerCount = gvk.viewCount;
	vkCmdPipelineBarrier(gvk.frameCommands,
	                     reduced ? VK_PIPELINE_STAGE_TRANSFER_BIT :
	                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
	                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
	                     0, 0, nil, 0, nil, 1, &sceneBarrier);

	VkRenderPassBeginInfo postPass = {};
	postPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	postPass.renderPass = gvk.postFxRenderPass;
	postPass.framebuffer = frame.framebuffer;
	postPass.renderArea.extent.width = gvk.width;
	postPass.renderArea.extent.height = gvk.height;
	vkCmdBeginRenderPass(gvk.frameCommands, &postPass,
	                     VK_SUBPASS_CONTENTS_INLINE);

	// Resolve the sampled scene into the OpenXR swapchain. This always runs:
	// mode 0 is a byte-for-byte colour pass-through, while mode 1 applies the
	// Vice City colour filter. FXAA is selected with a push-constant flag, so
	// toggling it never rebuilds a graphics pipeline.
	VkViewport viewport = {};
	viewport.width = (float32)gvk.width;
	viewport.height = (float32)gvk.height;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent.width = gvk.width;
	scissor.extent.height = gvk.height;
	flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &viewport);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &scissor);
	const auto variant=selectNativePostFxVariant(gFxaaIntegerStencilEnabled!=0,
		gvk.postFxNativePipeline!=VK_NULL_HANDLE,gvk.postFxNativeFilteredPipeline!=VK_NULL_HANDLE);
	const VkPipeline nativePipeline=variant==NativePostFxVariant::Integer?gvk.postFxNativePipeline:
		variant==NativePostFxVariant::Filtered?gvk.postFxNativeFilteredPipeline:VK_NULL_HANDLE;
    auto diagnosticPostFx=gvk.postFxConstants;
    if(DebugVisualization::MeshDebug()){
        diagnosticPostFx.mode[0]=0;
        diagnosticPostFx.blurColour[3]=0.0f;
    }
	const bool nativePostFx = useNativePostFx(gvk.width, gvk.height,
		gvk.sceneWidth, gvk.sceneHeight, diagnosticPostFx.mode,
		diagnosticPostFx.upscale, gvk.sgsrMode,
		nativePipeline != VK_NULL_HANDLE,
		diagnosticPostFx.blurColour);
	gFxaaIntegerStencilActive=nativePostFx && variant==NativePostFxVariant::Integer;
	vkCmdBindPipeline(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
		nativePostFx ? nativePipeline : gvk.postFxPipeline);
	vkCmdBindDescriptorSets(gvk.frameCommands,
	                        VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        gvk.postFxPipelineLayout, 0, 1,
	                        &frame.postFxDescriptor, 0, nil);
	vkCmdPushConstants(gvk.frameCommands, gvk.postFxPipelineLayout,
	                   VK_SHADER_STAGE_FRAGMENT_BIT, 0,
	                   sizeof(diagnosticPostFx), &diagnosticPostFx);
	countGpuProfileDraw(3,3,0);
	vkCmdDraw(gvk.frameCommands, 3, 1, 0, 0);
	flushStaticInstances();
	vkCmdEndRenderPass(gvk.frameCommands);
	endGpuProfilePass(GpuPassProfile::Postprocess);
	if(frame.gpuTimingActive)
		vkCmdWriteTimestamp(gvk.frameCommands,
		                    VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
		                    frame.timestampQueryPool, 1);
	vkEndCommandBuffer(gvk.frameCommands);

	VkSubmitInfo submit = {};
	submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
	// Copies precede the render work on the same queue. A load/restart can
	// produce thousands of upload command buffers: handing all of them to one
	// vkQueueSubmit exhausts host-side submission storage on desktop drivers.
	// Bound each batch without adding GPU waits; the fence on the final batch
	// still covers every preceding upload and owns their staging lifetimes.
	closeActiveUploadCommand(gvk.activeFrame);
	std::vector<VkCommandBuffer> &uploads =
		frameUploadCommands[gvk.activeFrame];
	uploads.push_back(gvk.frameCommands);
	VkResult submitted = vkResetFences(gvk.device, 1, &frame.fence);
	static const size_t maxSubmitCommands = 64;
	for(size_t first = 0; submitted == VK_SUCCESS && first < uploads.size();){
		const size_t count = uploads.size()-first < maxSubmitCommands ?
			uploads.size()-first : maxSubmitCommands;
		submit.commandBufferCount = (uint32)count;
		submit.pCommandBuffers = uploads.data()+first;
		const bool last = first+count == uploads.size();
		submitted = vkQueueSubmit(gvk.queue, 1, &submit,
			last ? frame.fence : VK_NULL_HANDLE);
		first += count;
	}
	// Keep only the upload buffers in the retirement list. The persistent main
	// frame command buffer belongs to FrameContext and is reset on slot reuse.
	uploads.pop_back();
	if(submitted == VK_SUCCESS){
		++gFrameSubmitSerial;
		frame.submissionPending = 1;
		frame.timestampPending = frame.gpuTimingActive;
		gvk.lastSubmittedFrame = gvk.activeFrame;
		gvk.hasSubmittedFrame = 1;
		gvk.nextFrame = (gvk.activeFrame + 1) % NUM_FRAME_CONTEXTS;
	}else{
		VKERR("frame submit failed: %d (%zu upload command buffers)",
		      (int)submitted, uploads.size());
		// The fence was reset but no work owns it. Draining the queue makes
		// every previously submitted slot and every retirement queue safe.
		vkQueueWaitIdle(gvk.queue);
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
			gvk.frames[i].submissionPending = 0;
			gvk.frames[i].timestampPending = 0;
			flushRetired(i);
		}
		gPdaCapture.inFlight = 0;
		gvk.hasSubmittedFrame = 0;
		clearStaticArrayGeometry();
		clearStaticArrayPages();
	}
	gvk.inFrame = 0;
	gGpuRecordingActive=0;
}

void
setGpuFrameTimingEnabled(bool32 enabled)
{
	const bool32 value = enabled ? 1 : 0;
	if(gvk.frameTimestampEnabled == value)
		return;
	gvk.frameTimestampEnabled = value;
	gvk.frameTimestampAvailable = 0;
	++gGpuEpoch;gGpuSourceId=gGpuSourceStartNs=0;gGpuPassResult=GpuPassProfile::Result();
}

bool32
getGpuFrameTimeMs(float32 *milliseconds)
{
	if(milliseconds != nil)
		*milliseconds = gvk.frameGpuMilliseconds;
	return gvk.frames[0].timestampQueryPool != VK_NULL_HANDLE &&
	       gvk.frameTimestampAvailable;
}

void
multiplyMatrix(float32 out[16], const float32 a[16], const float32 b[16])
{
	for(int32 col = 0; col < 4; col++)
		for(int32 row = 0; row < 4; row++)
			out[col*4 + row] =
				a[0*4 + row]*b[col*4 + 0] +
				a[1*4 + row]*b[col*4 + 1] +
				a[2*4 + row]*b[col*4 + 2] +
				a[3*4 + row]*b[col*4 + 3];
}

void
setStereoViewProjection(const float32 left[16], const float32 right[16])
{
	memcpy(gvk.stereoViewProjection[0], left, sizeof(float32)*16);
	memcpy(gvk.stereoViewProjection[1], right, sizeof(float32)*16);
	memcpy(gvk.stereoViewProjectionUnjittered[0], left, sizeof(float32)*16);
	memcpy(gvk.stereoViewProjectionUnjittered[1], right, sizeof(float32)*16);
	gvk.stereoCullPlanesValid = 1;
	for(int32 eye = 0; eye < 2; eye++){
		const float32 *matrix = gvk.stereoViewProjection[eye];
		static const int32 rows[5][2] = {
			{ 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { 3, 0 }
		};
		for(int32 planeIndex = 0; planeIndex < 5; planeIndex++){
			float32 *plane = gvk.stereoCullPlanes[eye][planeIndex];
			if(rows[planeIndex][0] == 3){
				plane[0] = matrix[3];
				plane[1] = matrix[7];
				plane[2] = matrix[11];
				plane[3] = matrix[15];
			}else{
				const int32 row = rows[planeIndex][0];
				const float32 sign = (float32)rows[planeIndex][1];
				plane[0] = matrix[3]  + sign*matrix[row];
				plane[1] = matrix[7]  + sign*matrix[4+row];
				plane[2] = matrix[11] + sign*matrix[8+row];
				plane[3] = matrix[15] + sign*matrix[12+row];
			}
			const float32 length = sqrtf(plane[0]*plane[0] +
				plane[1]*plane[1] + plane[2]*plane[2]);
			if(!isfinite(length) || length <= 0.000001f){
				gvk.stereoCullPlanesValid = 0;
				continue;
			}
			for(int32 component = 0; component < 4; component++)
				plane[component] /= length;
		}
	}
	gvk.sgsrJitter[0] = gvk.sgsrJitter[1] = 0.0f;
	if(gvk.sgsrMode == SGSR2_JITTERED_TAA_2X &&
	   gvk.firstPersonActive && gvk.temporalHistoryValid){
		// Two opposite quarter-pixel samples. Adding jitter*clip.w to clip.xy
		// works for the already-composed asymmetric per-eye view-projection.
		// Cull planes above intentionally remain unjittered.
		const float32 phaseX =
			(gvk.motionFrameSerial & 1u) ? 0.25f : -0.25f;
		const float32 phaseY = phaseX;
		const float32 jitterNdcX = 2.0f*phaseX/(float32)gvk.sceneWidth;
		// projectionFromFov already flips clip Y and our viewport height is
		// positive, so NDC and framebuffer UV have the same Y direction.
		const float32 jitterNdcY = 2.0f*phaseY/(float32)gvk.sceneHeight;
		for(int32 eye = 0; eye < 2; eye++)
			for(int32 col = 0; col < 4; col++){
				gvk.stereoViewProjection[eye][col*4+0] +=
					jitterNdcX*gvk.stereoViewProjection[eye][col*4+3];
				gvk.stereoViewProjection[eye][col*4+1] +=
					jitterNdcY*gvk.stereoViewProjection[eye][col*4+3];
			}
	}
	if(gvk.sgsrMode == SGSR2_OFFICIAL_QUALITY &&
	   gvk.firstPersonActive){
		// Match the stable PC temporal path: a short eight-sample Halton cycle.
		// The Convert shader removes this exact offset before reconstructing
		// camera motion from depth, so jitter contributes new edge samples but
		// cannot move the resolved world or leak into either eye's history lookup.
		auto halton = [](uint32 index, uint32 base) -> float32 {
			float32 value = 0.0f;
			float32 fraction = 1.0f/(float32)base;
			while(index > 0){
				value += (float32)(index%base)*fraction;
				index /= base;
				fraction /= (float32)base;
			}
			return value;
		};
		const uint32 sample = (uint32)(gvk.motionFrameSerial%8u)+1u;
		gvk.sgsrJitter[0] = halton(sample, 2u)-0.5f;
		gvk.sgsrJitter[1] = halton(sample, 3u)-0.5f;
		const float32 jitterNdcX =
			2.0f*gvk.sgsrJitter[0]/(float32)gvk.sceneWidth;
		const float32 jitterNdcY =
			2.0f*gvk.sgsrJitter[1]/(float32)gvk.sceneHeight;
		for(int32 eye = 0; eye < 2; eye++)
			for(int32 col = 0; col < 4; col++){
				gvk.stereoViewProjection[eye][col*4+0] +=
					jitterNdcX*gvk.stereoViewProjection[eye][col*4+3];
				gvk.stereoViewProjection[eye][col*4+1] +=
					jitterNdcY*gvk.stereoViewProjection[eye][col*4+3];
			}
	}

	SceneData *scene = getSceneData();
	memcpy(scene->viewProj[0], gvk.stereoViewProjection[0], sizeof(float32)*16);
	memcpy(scene->viewProj[1], gvk.stereoViewProjection[1], sizeof(float32)*16);
}

void
setSgsrHorizontalFovDegrees(float32 degrees)
{
	if(!isfinite(degrees) || degrees < 1.0f || degrees > 179.0f){
		gvk.sgsrHorizontalTanHalfFov = 1.0f;
		return;
	}
	gvk.sgsrHorizontalTanHalfFov =
		tanf(degrees*0.5f*3.14159265358979323846f/180.0f);
}

// Plants play space on the game camera, so world geometry reaches clip space
// through the same viewpoint the flat game would use.
//
// Two conventions meet here. OpenXR reports the head in play space: metres,
// Y up, looking down -Z, right handed. RenderWare has the world Z up with a
// mirrored X -- the same flip the D3D backends bake into their view matrix
// (see beginUpdate in d3d12device.cpp) and the same one the desktop VR layer
// applies in ToGameVector. So the play space basis, written in world space, is
//
//     x -> -right    y -> up    z -> -at    origin -> pos
//
// and world geometry is transformed by the inverse of that before the per-eye
// matrices are applied. The head pose then rides on top of the game camera
// instead of replacing it.
//
// Skipping this step draws the world in RenderWare's frame through an OpenXR
// camera, which is a 90 degree rotation about X: the ground stands up vertical.
//
// The result goes into a global rather than the scene uniform block on purpose.
// Vice City runs more than one camera per frame, and every draw recorded into a
// frame reads that block at whatever it holds when the frame is submitted, so a
// second camera would silently retransform geometry already recorded under the
// first. Folding it into each draw's model matrix captures it at record time.
static void
getFirstPersonPlayBasis(float32 px[3], float32 py[3], float32 pz[3])
{
	if(gvk.fpUseFullBasis){
		memcpy(px, gvk.fpPlayX, sizeof(gvk.fpPlayX));
		memcpy(py, gvk.fpPlayY, sizeof(gvk.fpPlayY));
		memcpy(pz, gvk.fpPlayZ, sizeof(gvk.fpPlayZ));
		return;
	}
	const float32 a = gvk.fpAnchorYaw;
	px[0] =  sinf(a); px[1] = -cosf(a); px[2] = 0.0f;
	py[0] =  0.0f;    py[1] =  0.0f;    py[2] = 1.0f;
	pz[0] = -cosf(a); pz[1] = -sinf(a); pz[2] = 0.0f;
}

static void
updateWorldToPlay(Camera *cam)
{
	gPdaCameraCullProjDirty = 1;
	// First person: the anchor is the player's head in the world, not the
	// follow camera. The basis is a fixed yaw latched at activation, so the
	// game world stays still while the player physically turns; the head
	// pose in the per-eye view matrices does all the looking.
	if(gvk.firstPersonActive){
		// Play axes expressed in world space. Normally these are reconstructed
		// from yaw and world-up; cockpit mode can instead provide the full
		// vehicle basis so pitch/roll remain coherent in both eyes.
		float32 px[3], py[3], pz[3];
		getFirstPersonPlayBasis(px, py, pz);
		memcpy(gvk.cameraWorldPos, gvk.fpHeadWorld,
		       sizeof(gvk.cameraWorldPos));
		float32 *m = gvk.worldToPlay;
		m[0]  = px[0]; m[4] = px[1]; m[8]  = px[2];
		m[1]  = py[0]; m[5] = py[1]; m[9]  = py[2];
		m[2]  = pz[0]; m[6] = pz[1]; m[10] = pz[2];
		m[3]  = 0.0f;  m[7] = 0.0f;  m[11] = 0.0f;
		// The anchor lands on the LATCHED head position; the per-eye poses
		// carry the live one. Their difference is exactly the physical head
		// movement, so leaning towards the dashboard or ducking behind cover
		// moves the viewpoint in the world. Anchoring on the live position
		// cancelled that out and made the build feel 3DOF.
		const float32 *w = gvk.fpHeadWorld;
		const float32 *l = gvk.fpLatchedHeadPos;
		m[12] = -(px[0]*w[0] + px[1]*w[1] + px[2]*w[2]) + l[0];
		m[13] = -(py[0]*w[0] + py[1]*w[1] + py[2]*w[2]) + l[1];
		m[14] = -(pz[0]*w[0] + pz[1]*w[1] + pz[2]*w[2]) + l[2];
		m[15] = 1.0f;
		return;
	}

	// The frontend runs before a camera frame exists. Identity leaves world
	// space equal to play space there, which keeps anything drawn in 3D around
	// the head rather than flinging it away by an uninitialised transform.
	if(cam == nil || cam->getFrame() == nil){
		memset(gvk.worldToPlay, 0, sizeof(gvk.worldToPlay));
		gvk.worldToPlay[0] = gvk.worldToPlay[5] =
		gvk.worldToPlay[10] = gvk.worldToPlay[15] = 1.0f;
		memset(gvk.cameraWorldPos, 0, sizeof(gvk.cameraWorldPos));
		return;
	}

	Matrix *ltm = cam->getFrame()->getLTM();

	const V3d bx = neg(ltm->right);
	const V3d by = ltm->up;
	const V3d bz = neg(ltm->at);
	const V3d origin = ltm->pos;
	gvk.cameraWorldPos[0] = origin.x;
	gvk.cameraWorldPos[1] = origin.y;
	gvk.cameraWorldPos[2] = origin.z;

	// Orthonormal basis, so the inverse is the transpose with the translation
	// rotated back through it.
	//
	// The camera point lands on the player's HEAD, not on the play space
	// origin. The origin is wherever the Guardian was set up: anchoring there
	// puts the viewpoint at floor height and makes every turn of the head
	// sweep an arc whose radius is the player's distance from the middle of
	// their room. Pinning the head instead means turning in place pivots
	// around the player, at the cost of positional head movement -- an
	// acceptable trade until the full VR layer is ported.
	float32 *m = gvk.worldToPlay;
	m[0]  = bx.x; m[4] = bx.y; m[8]  = bx.z;
	m[1]  = by.x; m[5] = by.y; m[9]  = by.z;
	m[2]  = bz.x; m[6] = bz.y; m[10] = bz.z;
	m[3]  = 0.0f; m[7] = 0.0f; m[11] = 0.0f;
	m[12] = -dot(bx, origin) + gvk.headPosition[0];
	m[13] = -dot(by, origin) + gvk.headPosition[1];
	m[14] = -dot(bz, origin) + gvk.headPosition[2];
	m[15] = 1.0f;
}

void
setPointLights(const PointLight *lights, uint32 count, float32 glowStrength)
{
	if(lights == nil)
		count = 0;
	if(count > MAX_POINT_LIGHTS)
		count = MAX_POINT_LIGHTS;
	if(count > 0)
		memcpy(gvk.pointLights, lights, count*sizeof(PointLight));
	gvk.pointLightCount = count;
	gvk.pointLightGlowStrength = glowStrength > 0.0f ? glowStrength : 0.0f;
}

void setNeoDroplets(float32 rain) { gvk.neoDropletRain=rain>0.0f?(rain<1.0f?rain:1.0f):0.0f; }

void
setNeoEffects(TexDictionary *textures, const float32 values[22], bool32 enabled)
{
	gvk.neoTextures=textures;
	memcpy(gvk.neoValues,values,sizeof(gvk.neoValues));
	const bool32 active=enabled && textures && gvk.deviceProperties.limits.maxBoundDescriptorSets>=6;
	if(active!=gvk.neoEnabled)VKLOG("Original Xbox Neo effects %s",active?"active":"disabled");
	gvk.neoEnabled=active;
}

void
setCarReflectionsEnabled(bool32 enabled)
{
	gvk.carReflections = enabled;
}

void
setModernWaterEnabled(bool32 enabled)
{
	gvk.modernWater = enabled;
	if(enabled && !gvk.inFrame)
		ensureWaterNormalTexture();
}

void
setIm3DWater(bool32 water)
{
	gvk.im3dWaterDraw = water;
}

#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
void
setDebugVizActive(bool32 active)
{
	gvk.debugVizActive = active;
}

void
setDebugTint(uint32 index)
{
	gvk.debugTint = index;
}
#endif

void
setWaterParams(float32 waves, float32 speed, float32 distortion,
               float32 reflection, float32 sheen, float32 glint,
               float32 sparks)
{
	gvk.waterParams[0] = waves > 0.0f ? waves : 0.0f;
	gvk.waterParams[1] = speed > 0.0f ? speed : 0.0f;
	gvk.waterParams[2] = distortion > 0.0f ? distortion : 0.0f;
	gvk.waterParams[3] = reflection > 0.0f ? reflection : 0.0f;
	gvk.waterParams[4] = sheen > 0.0f ? sheen : 0.0f;
	gvk.waterParams[5] = glint > 0.0f ? glint : 0.0f;
	gvk.waterParams[6] = sparks > 0.0f ? sparks : 0.0f;
}

void
setEffectsTime(float32 seconds)
{
	gvk.effectsTime = seconds;
}

void
setWaterSun(const float32 directionWorld[3], float32 red, float32 green,
            float32 blue)
{
	if(directionWorld != nil)
		memcpy(gvk.waterSunDirWorld, directionWorld,
		       sizeof(gvk.waterSunDirWorld));
	gvk.waterSunColour[0] = red;
	gvk.waterSunColour[1] = green;
	gvk.waterSunColour[2] = blue;
}

void
setCarReflectionParams(float32 intensity, float32 ssrStrength,
                       float32 ssrDistance)
{
	gvk.carReflectionIntensity = intensity > 0.0f ? intensity : 0.0f;
	gvk.carReflectionSsr = ssrStrength > 0.0f ? ssrStrength : 0.0f;
	gvk.carReflectionSsrDistance = ssrDistance > 1.0f ? ssrDistance : 1.0f;
}

void
setPlayerVehicle(const float32 position[3], float32 radius, bool32 active)
{
	if(active && position != nil)
		memcpy(gvk.playerVehiclePos, position,
		       sizeof(gvk.playerVehiclePos));
	gvk.playerVehicleRadius = radius > 2.0f ? radius : 2.0f;
	gvk.playerVehicleActive = active && position != nil;
}

// Play-space copy of the frame's dynamic lights. The shaders compare these
// against play-space geometry, and geometry reaches play space through
// whatever worldToPlay holds when its draw is recorded -- so this is redone
// after every camera update, not just once a frame, or the light pools would
// trail the head by a frame.
void
refreshScenePointLights(void)
{
	SceneData *scene = getSceneData();
	scene->lightCount[0] = (float32)gvk.pointLightCount;
	scene->lightCount[1] = gvk.pointLightGlowStrength;
	if(gvk.pointLightCount == 0 && !gvk.modernWater)
		return;
	const float32 *m = gvk.worldToPlay;
	const uint32 count = gvk.pointLightCount;
	for(uint32 i = 0; i < count; i++){
		const PointLight &light = gvk.pointLights[i];
		const float32 x = light.position[0];
		const float32 y = light.position[1];
		const float32 z = light.position[2];
		scene->lightPosRad[i][0] = m[0]*x + m[4]*y + m[8]*z + m[12];
		scene->lightPosRad[i][1] = m[1]*x + m[5]*y + m[9]*z + m[13];
		scene->lightPosRad[i][2] = m[2]*x + m[6]*y + m[10]*z + m[14];
		scene->lightPosRad[i][3] = light.radius;
		scene->lightColour[i][0] = light.colour[0];
		scene->lightColour[i][1] = light.colour[1];
		scene->lightColour[i][2] = light.colour[2];
		scene->lightColour[i][3] = 0.0f;
		const float32 dx = light.direction[0];
		const float32 dy = light.direction[1];
		const float32 dz = light.direction[2];
		scene->lightDir[i][0] = m[0]*dx + m[4]*dy + m[8]*dz;
		scene->lightDir[i][1] = m[1]*dx + m[5]*dy + m[9]*dz;
		scene->lightDir[i][2] = m[2]*dx + m[6]*dy + m[10]*dz;
		scene->lightDir[i][3] = light.spot ? 1.0f : 0.0f;
	}
	scene->lightCount[0] = (float32)count;
	scene->lightCount[1] = gvk.pointLightGlowStrength;

	// The water glint's sun rides the same fold as everything else.
	const float32 sx = gvk.waterSunDirWorld[0];
	const float32 sy = gvk.waterSunDirWorld[1];
	const float32 sz = gvk.waterSunDirWorld[2];
	scene->waterSun[0] = m[0]*sx + m[4]*sy + m[8]*sz;
	scene->waterSun[1] = m[1]*sx + m[5]*sy + m[9]*sz;
	scene->waterSun[2] = m[2]*sx + m[6]*sy + m[10]*sz;
	uint32 sunPacked =
		(uint32)(gvk.waterSunColour[0] < 0.0f ? 0.0f :
		         gvk.waterSunColour[0] > 1.0f ? 255.0f :
		         gvk.waterSunColour[0]*255.0f) |
		(uint32)(gvk.waterSunColour[1] < 0.0f ? 0.0f :
		         gvk.waterSunColour[1] > 1.0f ? 255.0f :
		         gvk.waterSunColour[1]*255.0f) << 8 |
		(uint32)(gvk.waterSunColour[2] < 0.0f ? 0.0f :
		         gvk.waterSunColour[2] > 1.0f ? 255.0f :
		         gvk.waterSunColour[2]*255.0f) << 16 | 0xFF000000u;
	memcpy(&scene->waterSun[3], &sunPacked, sizeof(sunPacked));
}

// A reflection probe lives in THIS frame's play space, but the image it is
// looked up in was rendered in LAST frame's -- and the fold between them
// moves with every camera step. Left uncomposed, the reflection swims by one
// frame of camera motion and snaps back, a wobble the headset makes very
// visible. So build the whole round trip once on the CPU: current play ->
// world -> submitted frame's play -> its clip.
void
refreshSceneReprojection(void)
{
	if(!sceneReflectionsActive() && !gvk.modernWater)
		return;
	SceneData *scene = getSceneData();

	// The fold is rigid (orthonormal basis, possibly mirrored), so the
	// inverse is the transpose with the translation rotated back through it.
	const float32 *m = gvk.worldToPlay;
	float32 playToWorld[16];
	playToWorld[0] = m[0]; playToWorld[4] = m[1]; playToWorld[8]  = m[2];
	playToWorld[1] = m[4]; playToWorld[5] = m[5]; playToWorld[9]  = m[6];
	playToWorld[2] = m[8]; playToWorld[6] = m[9]; playToWorld[10] = m[10];
	playToWorld[3] = 0.0f; playToWorld[7] = 0.0f; playToWorld[11] = 0.0f;
	playToWorld[12] = -(m[0]*m[12] + m[1]*m[13] + m[2]*m[14]);
	playToWorld[13] = -(m[4]*m[12] + m[5]*m[13] + m[6]*m[14]);
	playToWorld[14] = -(m[8]*m[12] + m[9]*m[13] + m[10]*m[14]);
	playToWorld[15] = 1.0f;
	// The water ripple field reads it to anchor waves in the world.
	memcpy(scene->playToWorld, playToWorld, sizeof(playToWorld));

	// Before the first frame is submitted there is no captured fold; using
	// the current one degrades to a plain previous-view projection.
	const float32 *submitted = gvk.worldToPlaySubmitted[15] != 0.0f ?
		gvk.worldToPlaySubmitted : gvk.worldToPlay;
	float32 foldDelta[16];
	multiplyMatrix(foldDelta, submitted, playToWorld);

	for(int32 eye = 0; eye < 2; eye++){
		float32 composed[16];
		multiplyMatrix(composed,
		               gvk.reflectionPrevValid ?
		               gvk.reflectionPrevViewProj[eye] :
		               gvk.stereoViewProjectionUnjittered[eye],
		               foldDelta);
		memcpy(scene->reflectionReproject[eye], composed,
		       sizeof(composed));
	}
}

void
setIm2DTransform(const float32 transform[16], float32 planeDistance,
                 const float32 eye[3])
{
	SceneData *scene = getSceneData();
	memcpy(scene->im2dTransform, transform, sizeof(float32)*16);
	memcpy(gvk.im2dTransformActive, transform, sizeof(gvk.im2dTransformActive));
	scene->im2dParams[0] = planeDistance;
	scene->im2dParams[1] = eye[0];
	scene->im2dParams[2] = eye[1];
	scene->im2dParams[3] = eye[2];
}

static bool32 gFirstPersonPositionLocked;
static bool32 gFirstPersonHeightLocked;

void
setFirstPersonHeightLocked(bool32 locked)
{
	if(locked || gFirstPersonHeightLocked) gvk.fpLatchedHeadPos[1]=gvk.headPosition[1];
	gFirstPersonHeightLocked=locked;
}

void
setFirstPersonPositionLocked(bool32 locked)
{
	// Capture the final downed/train sample when releasing the lock too, so
	// movement during the lock cannot reappear as a roomscale jump on recovery.
	if(locked || gFirstPersonPositionLocked)
		memcpy(gvk.fpLatchedHeadPos, gvk.headPosition, sizeof(gvk.fpLatchedHeadPos));
	gFirstPersonPositionLocked = locked;
}

void
setHeadPose(const float32 position[3], float32 yaw, const float32 quat[4])
{
	memcpy(gvk.headPosition, position, sizeof(gvk.headPosition));
	gvk.headYaw = yaw;
	memcpy(gvk.headQuat, quat, sizeof(gvk.headQuat));
	if(gFirstPersonHeightLocked) gvk.fpLatchedHeadPos[1]=gvk.headPosition[1];

	if(!gvk.firstPersonActive || gFirstPersonPositionLocked){
		// Outside first person the latch simply follows the head, so first
		// person always starts from a current neutral pose no matter how the
		// anchor updates and the pose updates interleave.
		memcpy(gvk.fpLatchedHeadPos, gvk.headPosition,
		       sizeof(gvk.fpLatchedHeadPos));
		return;
	}
	// A system recenter (long Meta press), a Guardian rebuild or tracking
	// loss moves the reference space under the game; the neutral pose would
	// then stay wrong for the rest of the session. Room-scale movement never
	// covers three metres between two frames, so re-anchor on such a jump
	// instead of dragging the world along with it.
	const float32 dx = gvk.headPosition[0] - gvk.fpLatchedHeadPos[0];
	const float32 dy = gvk.headPosition[1] - gvk.fpLatchedHeadPos[1];
	const float32 dz = gvk.headPosition[2] - gvk.fpLatchedHeadPos[2];
	if(dx*dx + dy*dy + dz*dz > 9.0f)
		memcpy(gvk.fpLatchedHeadPos, gvk.headPosition,
		       sizeof(gvk.fpLatchedHeadPos));
}

bool32
getFirstPersonNeutralPose(float32 position[3], float32 *yaw)
{
	if(!gvk.firstPersonActive || position == nil || yaw == nil)
		return 0;
	memcpy(position, gvk.fpLatchedHeadPos, sizeof(gvk.fpLatchedHeadPos));
	*yaw = gvk.fpLatchedHeadYaw;
	return 1;
}

bool32
getFirstPersonViewFrame(float32 rwRight[3], float32 rwUp[3],
                        float32 rwAt[3], float32 position[3])
{
	if(!gvk.firstPersonActive)
		return 0;

	// Head axes in play space from the quaternion.
	const float32 x = gvk.headQuat[0], y = gvk.headQuat[1];
	const float32 z = gvk.headQuat[2], w = gvk.headQuat[3];
	const float32 hr[3] = { 1-2*(y*y+z*z), 2*(x*y+z*w),   2*(x*z-y*w) };
	const float32 hu[3] = { 2*(x*y-z*w),   1-2*(x*x+z*z), 2*(y*z+x*w) };
	const float32 hf[3] = { -2*(x*z+y*w),  -2*(y*z-x*w),  -(1-2*(x*x+y*y)) };

	// Play axes in world space, the same basis updateWorldToPlay builds.
	float32 px[3], py[3], pz[3];
	getFirstPersonPlayBasis(px, py, pz);

	// world = px*play.x + py*play.y + pz*play.z for each head axis.
	for(int i = 0; i < 3; i++){
		// RenderWare camera convention: the right column points LEFT.
		rwRight[i] = -(px[i]*hr[0] + py[i]*hr[1] + pz[i]*hr[2]);
		rwUp[i]    =   px[i]*hu[0] + py[i]*hu[1] + pz[i]*hu[2];
		rwAt[i]    =   px[i]*hf[0] + py[i]*hf[1] + pz[i]*hf[2];
	}
	// Where the eye actually is: the game anchor displaced by the physical
	// offset from the latched head. Callers aim, trace and place tracked
	// geometry from here, so it has to agree with the rendered viewpoint.
	const float32 relative[3] = {
		gvk.headPosition[0] - gvk.fpLatchedHeadPos[0],
		gvk.headPosition[1] - gvk.fpLatchedHeadPos[1],
		gvk.headPosition[2] - gvk.fpLatchedHeadPos[2] };
	for(int i = 0; i < 3; i++)
		position[i] = gvk.fpHeadWorld[i] +
			px[i]*relative[0] + py[i]*relative[1] + pz[i]*relative[2];
	return 1;
}

void
setFirstPersonEyePoses(const float32 positions[2][3],
                       const float32 orientations[2][4])
{
	if(positions == nil || orientations == nil){
		gvk.eyePosesValid = 0;
		return;
	}
	memcpy(gvk.eyePosition, positions, sizeof(gvk.eyePosition));
	memcpy(gvk.eyeQuat, orientations, sizeof(gvk.eyeQuat));
	gvk.eyePosesValid = 1;
}

void
clearFirstPersonEyePoses(void)
{
	gvk.eyePosesValid = 0;
}

bool32
getFirstPersonEyeViewFrame(uint32 eye, float32 rwRight[3],
                           float32 rwUp[3], float32 rwAt[3],
                           float32 position[3])
{
	if(!gvk.firstPersonActive || !gvk.eyePosesValid || eye >= 2 ||
	   rwRight == nil || rwUp == nil || rwAt == nil || position == nil)
		return 0;
	float32 worldRight[3];
	if(!playPoseToFirstPersonWorld(gvk.eyePosition[eye], gvk.eyeQuat[eye],
	     worldRight, rwUp, rwAt, position))
		return 0;
	// RenderWare camera convention points the matrix Right column leftward.
	for(int32 axis = 0; axis < 3; axis++)
		rwRight[axis] = -worldRight[axis];
	return 1;
}

bool32
playPoseToFirstPersonWorld(const float32 playPosition[3],
                           const float32 playQuaternion[4],
                           float32 worldRight[3], float32 worldUp[3],
                           float32 worldForward[3], float32 worldPosition[3])
{
	if(!gvk.firstPersonActive)
		return 0;

	const float32 x = playQuaternion[0], y = playQuaternion[1];
	const float32 z = playQuaternion[2], w = playQuaternion[3];
	const float32 pr[3] = {
		1-2*(y*y+z*z), 2*(x*y+z*w), 2*(x*z-y*w) };
	const float32 pu[3] = {
		2*(x*y-z*w), 1-2*(x*x+z*z), 2*(y*z+x*w) };
	const float32 pf[3] = {
		-2*(x*z+y*w), -2*(y*z-x*w), -(1-2*(x*x+y*y)) };

	float32 px[3], py[3], pz[3];
	getFirstPersonPlayBasis(px, py, pz);
	// Relative to the LATCHED head, the origin updateWorldToPlay maps the
	// game anchor onto. Measuring from the live head instead would drag eyes,
	// hands and weapons along with every lean, leaving them where the
	// rendered world no longer is.
	const float32 relative[3] = {
		playPosition[0] - gvk.fpLatchedHeadPos[0],
		playPosition[1] - gvk.fpLatchedHeadPos[1],
		playPosition[2] - gvk.fpLatchedHeadPos[2] };

	for(int i = 0; i < 3; i++){
		worldRight[i] =
			px[i]*pr[0] + py[i]*pr[1] + pz[i]*pr[2];
		worldUp[i] =
			px[i]*pu[0] + py[i]*pu[1] + pz[i]*pu[2];
		worldForward[i] =
			px[i]*pf[0] + py[i]*pf[1] + pz[i]*pf[2];
		worldPosition[i] = gvk.fpHeadWorld[i] +
			px[i]*relative[0] + py[i]*relative[1] + pz[i]*relative[2];
	}
	return 1;
}

bool32
firstPersonWorldVectorToPlay(const float32 worldVector[3],
                             float32 playVector[3])
{
	if(!gvk.firstPersonActive || !worldVector || !playVector)
		return 0;
	float32 px[3], py[3], pz[3];
	getFirstPersonPlayBasis(px, py, pz);
	playVector[0] = worldVector[0]*px[0]+worldVector[1]*px[1]+worldVector[2]*px[2];
	playVector[1] = worldVector[0]*py[0]+worldVector[1]*py[1]+worldVector[2]*py[2];
	playVector[2] = worldVector[0]*pz[0]+worldVector[1]*pz[1]+worldVector[2]*pz[2];
	return 1;
}

bool32
consumeFirstPersonRoomscale(const float32 worldDelta[3])
{
	float32 play[3];
	if(!firstPersonWorldVectorToPlay(worldDelta,play)) return 0;
	for(int i=0;i<3;++i) gvk.fpLatchedHeadPos[i]+=play[i];
	return 1;
}

bool32
firstPersonWorldPositionToPlay(const float32 worldPosition[3],
                               float32 playPosition[3])
{
	if(!gvk.firstPersonActive || !worldPosition || !playPosition)
		return 0;
	float32 px[3], py[3], pz[3];
	getFirstPersonPlayBasis(px, py, pz);
	// Undo playPoseToFirstPersonWorld: it measures from the LATCHED head in
	// play space and lands on the anchor in the world, so the return trip
	// starts at the anchor and ends back on that same latched origin.
	const float32 relative[3] = {
		worldPosition[0] - gvk.fpHeadWorld[0],
		worldPosition[1] - gvk.fpHeadWorld[1],
		worldPosition[2] - gvk.fpHeadWorld[2] };
	playPosition[0] = gvk.fpLatchedHeadPos[0] +
		relative[0]*px[0]+relative[1]*px[1]+relative[2]*px[2];
	playPosition[1] = gvk.fpLatchedHeadPos[1] +
		relative[0]*py[0]+relative[1]*py[1]+relative[2]*py[2];
	playPosition[2] = gvk.fpLatchedHeadPos[2] +
		relative[0]*pz[0]+relative[1]*pz[1]+relative[2]*pz[2];
	return 1;
}

static bool32
sphereIntersectsClipSidePlanes(const float32 planes[5][4],
                               const float32 centre[3], float32 radius)
{
	for(int32 i = 0; i < 5; i++){
		const float32 *plane = planes[i];
		const float32 signedValue =
			plane[0]*centre[0] + plane[1]*centre[1] +
			plane[2]*centre[2] + plane[3];
		if(!isfinite(signedValue))
			return 1;
		if(signedValue < -radius)
			return 0;
	}
	return 1;
}

bool32
isFirstPersonWorldSphereVisibleInStereo(const float32 worldCentre[3],
                                        float32 radius,
                                        float32 angularMarginTangent)
{
	if(!gvk.firstPersonActive || !gvk.stereoCullPlanesValid ||
	   worldCentre == nil)
		return 1;
	if(!isfinite(worldCentre[0]) || !isfinite(worldCentre[1]) ||
	   !isfinite(worldCentre[2]) || !isfinite(radius) ||
	   !isfinite(angularMarginTangent))
		return 1;

	// worldToPlay is the exact rigid transform applied to every world draw in
	// beginUpdate. Testing in that same play space avoids reconstructing eye
	// poses or approximating their asymmetric FOV on the game side.
	const float32 *m = gvk.worldToPlay;
	float32 playCentre[3];
	for(int32 row = 0; row < 3; row++)
		playCentre[row] =
			m[row]*worldCentre[0] + m[4+row]*worldCentre[1] +
			m[8+row]*worldCentre[2] + m[12+row];
	if(!isfinite(playCentre[0]) || !isfinite(playCentre[1]) ||
	   !isfinite(playCentre[2]))
		return 1;

	const float32 dx = worldCentre[0] - gvk.fpHeadWorld[0];
	const float32 dy = worldCentre[1] - gvk.fpHeadWorld[1];
	const float32 dz = worldCentre[2] - gvk.fpHeadWorld[2];
	const float32 distance = sqrtf(dx*dx + dy*dy + dz*dz);
	if(!isfinite(distance))
		return 1;
	const float32 clampedMarginTangent =
		fmaxf(0.0f, fminf(angularMarginTangent, 0.17632698f));
	const float32 safeRadius = fmaxf(0.0f, radius) + 0.25f +
		distance*clampedMarginTangent;

	return sphereIntersectsClipSidePlanes(
		gvk.stereoCullPlanes[0], playCentre, safeRadius) ||
		sphereIntersectsClipSidePlanes(
			gvk.stereoCullPlanes[1], playCentre, safeRadius);
}

bool32
isFirstPersonWorldBoxVisibleInStereo(const float32 worldCorners[8][3],
                                     float32 angularMarginTangent)
{
	if(!gvk.firstPersonActive || !gvk.stereoCullPlanesValid ||
	   worldCorners == nil || !isfinite(angularMarginTangent))
		return 1;
	const float32 clampedMarginTangent =
		fmaxf(0.0f, fminf(angularMarginTangent, 0.17632698f));
	float32 playCorners[8][3];
	float32 farthestDistSq = 0.0f;
	const float32 *m = gvk.worldToPlay;
	for(int32 corner = 0; corner < 8; corner++){
		const float32 *world = worldCorners[corner];
		if(!isfinite(world[0]) || !isfinite(world[1]) ||
		   !isfinite(world[2]))
			return 1;
		for(int32 row = 0; row < 3; row++)
			playCorners[corner][row] =
				m[row]*world[0] + m[4+row]*world[1] +
				m[8+row]*world[2] + m[12+row];
		const float32 dx = world[0]-gvk.fpHeadWorld[0];
		const float32 dy = world[1]-gvk.fpHeadWorld[1];
		const float32 dz = world[2]-gvk.fpHeadWorld[2];
		const float32 distSq = dx*dx+dy*dy+dz*dz;
		if(!isfinite(distSq))
			return 1;
		farthestDistSq = fmaxf(farthestDistSq, distSq);
	}
	const float32 farthestDistance = sqrtf(farthestDistSq);
	if(!isfinite(farthestDistance))
		return 1;
	const float32 safeMargin = 0.25f+
		farthestDistance*clampedMarginTangent;
	for(int32 eye = 0; eye < 2; eye++){
		bool32 eyeVisible = 1;
		for(int32 planeIndex = 0; planeIndex < 5; planeIndex++){
			const float32 *plane =
				gvk.stereoCullPlanes[eye][planeIndex];
			bool32 allOutside = 1;
			for(int32 corner = 0; corner < 8; corner++){
				const float32 signedValue =
					plane[0]*playCorners[corner][0] +
					plane[1]*playCorners[corner][1] +
					plane[2]*playCorners[corner][2] + plane[3];
				if(!isfinite(signedValue))
					return 1;
				if(signedValue >= -safeMargin){
					allOutside = 0;
					break;
				}
			}
			if(allOutside){
				eyeVisible = 0;
				break;
			}
		}
		if(eyeVisible)
			return 1;
	}
	return 0;
}

void
setFirstPersonAnchor(const float32 headWorld[3], float32 headingYaw,
                     bool32 followHeading, bool32 active, bool32 preserveTracking)
{
	if(gvk.firstPersonActive != active)
	{
		gvk.temporalHistoryValid = 0;
		resetAtomicMotionHistory();
	}
	if(active && (!gvk.firstPersonActive ||
	              gvk.fpFollowHeading != followHeading ||
	              (gvk.fpUseFullBasis && !preserveTracking))){
		// (Re)latch so the player's current physical facing looks along the
		// heading: view yaw = anchorYaw + headYaw. Re-latching on a mode
		// change makes entering a vehicle start looking down its nose.
		gvk.fpLatchedHeadYaw = gvk.headYaw;
		gvk.fpAnchorYaw = headingYaw - gvk.headYaw;
		// The position latches with the yaw: standing where you stand
		// becomes the neutral pose the world is built around.
		memcpy(gvk.fpLatchedHeadPos, gvk.headPosition,
		       sizeof(gvk.fpLatchedHeadPos));
	}
	gvk.firstPersonActive = active;
	gvk.fpFollowHeading = followHeading;
	gvk.fpUseFullBasis = 0;
	if(active){
		memcpy(gvk.fpHeadWorld, headWorld, sizeof(gvk.fpHeadWorld));
		// Cockpit: the anchor turns with whatever is being ridden, keeping
		// the physical-facing offset taken at entry.
		if(followHeading)
			gvk.fpAnchorYaw = headingYaw - gvk.fpLatchedHeadYaw;
	}
}

void
setFirstPersonAnchorBasis(const float32 headWorld[3],
                          const float32 right[3],
                          const float32 up[3],
                          const float32 forward[3],
                          float32 headingYaw, bool32 active, bool32 preserveTracking)
{
	if(gvk.firstPersonActive != active)
	{
		gvk.temporalHistoryValid = 0;
		resetAtomicMotionHistory();
	}
	if(active && (!gvk.firstPersonActive ||
	              !gvk.fpFollowHeading ||
	              (!gvk.fpUseFullBasis && !preserveTracking))){
		gvk.fpLatchedHeadYaw = gvk.headYaw;
		memcpy(gvk.fpLatchedHeadPos, gvk.headPosition,
		       sizeof(gvk.fpLatchedHeadPos));
	}
	gvk.firstPersonActive = active;
	gvk.fpFollowHeading = active;
	gvk.fpUseFullBasis = active;
	if(!active)
		return;

	memcpy(gvk.fpHeadWorld, headWorld, sizeof(gvk.fpHeadWorld));
	gvk.fpAnchorYaw = headingYaw-gvk.fpLatchedHeadYaw;

	// Rotate the vehicle frame by the inverse of the physical yaw that was
	// present when cockpit mode activated. This is the full-basis equivalent
	// of fpAnchorYaw = headingYaw - fpLatchedHeadYaw.
	const float32 c = cosf(gvk.fpLatchedHeadYaw);
	const float32 s = sinf(gvk.fpLatchedHeadYaw);
	for(int32 i = 0; i < 3; i++){
		gvk.fpPlayX[i] = right[i]*c-forward[i]*s;
		gvk.fpPlayY[i] = up[i];
		gvk.fpPlayZ[i] = -(forward[i]*c+right[i]*s);
	}
}

bool32
getFirstPersonViewYaw(float32 *yawOut)
{
	if(!gvk.firstPersonActive)
		return 0;
	*yawOut = gvk.fpAnchorYaw + gvk.headYaw;
	return 1;
}

bool32
getFirstPersonLocalHeadYaw(float32 *yawOut)
{
	if(!gvk.firstPersonActive || yawOut == nil)
		return 0;
	float32 yaw = gvk.headYaw-gvk.fpLatchedHeadYaw;
	const float32 pi = 3.14159265358979323846f;
	const float32 twoPi = 2.0f*pi;
	while(yaw >= pi) yaw -= twoPi;
	while(yaw < -pi) yaw += twoPi;
	*yawOut = yaw;
	return 1;
}

void
setFogParams(float32 start, float32 end)
{
	gvk.fogStart = start;
	gvk.fogEnd = end;
}

void
setClearColour(uint8 red, uint8 green, uint8 blue)
{
	gvk.clearColour[0] = red / 255.0f;
	gvk.clearColour[1] = green / 255.0f;
	gvk.clearColour[2] = blue / 255.0f;
}

void
setScreenFade(uint8 red, uint8 green, uint8 blue, uint8 alpha)
{
	gvk.postFxConstants.screenFade[0] = red / 255.0f;
	gvk.postFxConstants.screenFade[1] = green / 255.0f;
	gvk.postFxConstants.screenFade[2] = blue / 255.0f;
	gvk.postFxConstants.screenFade[3] = alpha / 255.0f;
}

void
setPostFx(uint32 mode, uint32 red, uint32 green, uint32 blue, uint32 alpha,
          float32 intensity)
{
	if(red > 255) red = 255;
	if(green > 255) green = 255;
	if(blue > 255) blue = 255;
	if(alpha > 255) alpha = 255;
	if(intensity < 0.0f) intensity = 0.0f;

	gvk.postFxConstants.blurColour[0] = red / 255.0f;
	gvk.postFxConstants.blurColour[1] = green / 255.0f;
	gvk.postFxConstants.blurColour[2] = blue / 255.0f;
	gvk.postFxConstants.blurColour[3] = (alpha * intensity) / 255.0f;
	// 0 = pass-through, 1 = GTA III colour treatment, 2 = an opaque
	// transition mask used while the cutscene world/camera is being rebuilt.
	gvk.postFxConstants.mode[0] = mode <= 2 ? mode : 0u;
	gvk.postFxConstants.mode[2] = gvk.sceneWidth;
	gvk.postFxConstants.mode[3] = gvk.sceneHeight;
	gvk.postFxConstants.upscale[0] = gvk.width;
	gvk.postFxConstants.upscale[1] = gvk.height;
	gvk.postFxConstants.upscale[2] = gvk.sgsrMode;
	gvk.postFxConstants.upscale[3] =
		(uint32)(gvk.renderScaleEffectivePercent+0.5f);
}

void
setPostFx(uint32 mode, uint32 red, uint32 green, uint32 blue,
          float32 intensity)
{
	setPostFx(mode, red, green, blue, 255u, intensity);
}

void
setFxaaEnabled(bool32 enabled)
{
	gvk.postFxConstants.mode[1] = enabled ? 1u : 0u;
}

// Live benchmark control: leaves all other alpha policies unchanged.
static bool32 gOpaqueWorldAlphaFastPathEnabled = 1;

void
setOpaqueWorldAlphaFastPathEnabled(bool32 enabled)
{
	gOpaqueWorldAlphaFastPathEnabled = enabled != 0;
}

bool32
getOpaqueWorldAlphaFastPathEnabled(void)
{
	return gOpaqueWorldAlphaFastPathEnabled;
}

static bool32 gPs2AlphaTestEnabled = 1;

void
setPs2AlphaTestEnabled(bool32 enabled)
{
	gPs2AlphaTestEnabled = enabled;
}

bool32
getPs2AlphaTestEnabled(void)
{
	return gPs2AlphaTestEnabled;
}

static bool32 gRenderDiagnostics;
static uint32 gMaskedMipBias;

void
setMaskedMipBias(uint32 halfLevels)
{
	gMaskedMipBias = halfLevels > 3 ? 3 : halfLevels;
}

uint32
getMaskedMipBias(void)
{
	return gMaskedMipBias;
}

void
setRenderDiagnostics(bool32 enabled)
{
	gRenderDiagnostics = enabled;
}

bool32
renderDiagnosticsEnabled(void)
{
	return gRenderDiagnostics;
}

void
setSpatialAaMode(uint32 mode)
{
	const uint32 accepted = mode ? 1u : 0u;
	if(gvk.postFxConstants.mode[1] != accepted)
		VKLOG("spatial AA mode %u -> %u", gvk.postFxConstants.mode[1],
		      accepted);
	gvk.postFxConstants.mode[1] = accepted;
}

bool32
getSgsrStatus(uint32 *mode, uint32 *sceneWidth, uint32 *sceneHeight,
              uint32 *outputWidth, uint32 *outputHeight)
{
	if(!gvk.initialised)
		return 0;
	if(mode) *mode = gvk.sgsrMode;
	if(sceneWidth) *sceneWidth = gvk.sceneWidth;
	if(sceneHeight) *sceneHeight = gvk.sceneHeight;
	if(outputWidth) *outputWidth = gvk.width;
	if(outputHeight) *outputHeight = gvk.height;
	return 1;
}

uint32
getSceneSampleCount(void)
{
	return gvk.sceneSamples == VK_SAMPLE_COUNT_4_BIT ? 4u :
	       gvk.sceneSamples == VK_SAMPLE_COUNT_2_BIT ? 2u : 1u;
}

bool32
isInitialized(void) { return gvk.initialised; }

const char *
getAdapterName(void)
{
	return gvk.initialised ? gvk.deviceProperties.deviceName : "";
}

bool32
waitForGpu(void)
{
	if(!gvk.initialised)
		return 0;
	return vkDeviceWaitIdle(gvk.device) == VK_SUCCESS;
}

// ---------------------------------------------------------------------------
// Device interface
// ---------------------------------------------------------------------------

static void
beginUpdate(Camera *cam)
{
	// The per-eye projection comes from OpenXR, but where the viewer stands in
	// Vice City comes from the game camera, exactly as it does on the desktop
	// build -- there the VR layer writes the eye pose into the RwCamera's frame
	// and librw derives the view matrix from it. Multiview needs both eyes at
	// once, so the composition happens here instead.
	updateWorldToPlay(cam);
	// The dynamic lights follow the fold. Mid-recording the rewrite is safe --
	// the scene buffer is host visible and the GPU reads it at submit, so the
	// last camera of the frame wins, exactly as it does for the fold itself.
	// Outside a frame the GPU may be reading the mapped block right now, and
	// there is nothing to light anyway.
	if(gvk.inFrame && worldEffectsActive()){
		refreshScenePointLights();
		refreshSceneReprojection();
		uploadSceneData();
	}
}

static void
endUpdate(Camera *cam)
{
	(void)cam;
}

static void
clearCamera(Camera *cam, RGBA *col, uint32 mode)
{
	(void)cam;
	(void)col;
	(void)mode;
	// The render pass clears both attachments on load, so an explicit clear is
	// only needed for mid-pass clears, which Vice City does not issue.
}

static void
showRaster(Raster *raster, uint32 flags)
{
	// Presentation belongs to OpenXR: the composited image is handed back
	// through xrReleaseSwapchainImage, not presented by the renderer.
	(void)raster;
	(void)flags;
}

static bool32
rasterRenderFast(Raster *raster, int32 x, int32 y)
{
	(void)raster;
	(void)x;
	(void)y;
	return 0;
}

static void
setRenderState(int32 state, void *value)
{
	// TEXTURERASTER carries a pointer, not a packed value, so it is handled
	// before the truncation below.
	if(state == TEXTURERASTER){
		gstate.texture = (Raster*)value;
		return;
	}

	const uint32 v = (uint32)(uintptr)value;
	switch(state){
	case VERTEXALPHA:      gstate.vertexAlphaEnabled = v; break;
	case SRCBLEND:         gstate.srcBlend = v; break;
	case DESTBLEND:        gstate.dstBlend = v; break;
	case ZTESTENABLE:      gstate.zTestEnabled = v; break;
	case ZWRITEENABLE:     gstate.zWriteEnabled = v; break;
	case CULLMODE:         gstate.cullMode = v; break;
	case ALPHATESTFUNC:    gstate.alphaTestFunction = v; break;
	case ALPHATESTREF:     gstate.alphaTestRef = v; break;
	case GSALPHATEST:      gstate.gsAlphaTest = v; break;
	case GSALPHATESTREF:   gstate.gsAlphaTestRef = v; break;
	case FOGENABLE:        gstate.fogEnabled = v; break;
	case FOGCOLOR: {
		RGBA c;
		memcpy(&c, &value, sizeof(c));
		gstate.fogColor = c;
		break;
	}
	case TEXTUREADDRESS:   gstate.textureAddressU = gstate.textureAddressV = v; break;
	case TEXTUREADDRESSU:  gstate.textureAddressU = v; break;
	case TEXTUREADDRESSV:  gstate.textureAddressV = v; break;
	case TEXTUREFILTER:    gstate.textureFilter = v; break;
	default: break;
	}
}

static void *
getRenderState(int32 state)
{
	if(state == TEXTURERASTER)
		return gstate.texture;

	uint32 v = 0;
	switch(state){
	case VERTEXALPHA:      v = gstate.vertexAlphaEnabled; break;
	case SRCBLEND:         v = gstate.srcBlend; break;
	case DESTBLEND:        v = gstate.dstBlend; break;
	case ZTESTENABLE:      v = gstate.zTestEnabled; break;
	case ZWRITEENABLE:     v = gstate.zWriteEnabled; break;
	case CULLMODE:         v = gstate.cullMode; break;
	case ALPHATESTFUNC:    v = gstate.alphaTestFunction; break;
	case ALPHATESTREF:     v = gstate.alphaTestRef; break;
	case GSALPHATEST:      v = gstate.gsAlphaTest; break;
	case GSALPHATESTREF:   v = gstate.gsAlphaTestRef; break;
	case FOGENABLE:        v = gstate.fogEnabled; break;
	case FOGCOLOR:
		memcpy(&v, &gstate.fogColor, sizeof(v));
		break;
	case TEXTUREADDRESS:
		v = gstate.textureAddressU == gstate.textureAddressV ?
		    gstate.textureAddressU : 0;
		break;
	case TEXTUREADDRESSU:  v = gstate.textureAddressU; break;
	case TEXTUREADDRESSV:  v = gstate.textureAddressV; break;
	case TEXTUREFILTER:    v = gstate.textureFilter; break;
	default: break;
	}
	return (void*)(uintptr)v;
}

static void
resetRenderState(void)
{
	memset(&gstate, 0, sizeof(gstate));
	gstate.zTestEnabled = 1;
	gstate.zWriteEnabled = 1;
	gstate.srcBlend = BLENDSRCALPHA;
	gstate.dstBlend = BLENDINVSRCALPHA;
	gstate.cullMode = CULLBACK;
	gstate.alphaTestFunction = ALPHAGREATEREQUAL;
	gstate.alphaTestRef = 128;
	gstate.gsAlphaTest = 0;
	gstate.gsAlphaTestRef = 128;
	gstate.textureFilter = Texture::LINEAR;
	gstate.textureAddressU = Texture::WRAP;
	gstate.textureAddressV = Texture::WRAP;
}

static int
deviceSystem(DeviceReq req, void *arg, int32 n)
{
	switch(req){
	case DEVICEOPEN: {
		gLastDeviceOpenRenderTargetFailure = 0;
		EngineOpenParams *params = (EngineOpenParams*)arg;
		if(params == nil || params->device == VK_NULL_HANDLE){
			VKERR("DEVICEOPEN without an OpenXR-created Vulkan device");
			return 0;
		}
		gvk.instance = params->instance;
		gvk.physicalDevice = params->physicalDevice;
		gvk.device = params->device;
		gvk.fragmentStoresAndAtomicsEnabled =
			params->fragmentStoresAndAtomicsEnabled;
		gvk.queue = params->queue;
		gvk.queueFamilyIndex = params->queueFamilyIndex;
		gvk.width = params->width;
		gvk.height = params->height;
		gvk.renderScaleEffectivePercent =
			params->renderScaleEffectivePercent >= 50.0f &&
			params->renderScaleEffectivePercent <= 400.0f ?
			params->renderScaleEffectivePercent : 100.0f;
		gvk.sceneWidth = params->sceneWidth ? params->sceneWidth : gvk.width;
		gvk.sceneHeight = params->sceneHeight ? params->sceneHeight : gvk.height;
		gvk.sceneWidth = gvk.sceneWidth > gvk.width ? gvk.width : gvk.sceneWidth;
		gvk.sceneHeight = gvk.sceneHeight > gvk.height ? gvk.height : gvk.sceneHeight;
		gvk.sgsrMode = params->sgsrMode < SGSR_MODE_COUNT ?
			params->sgsrMode : SGSR_OFF;
		// Valid even before the first gameplay SetPostFx call. Startup/logo
		// frames can reach the resolve path before timecycle colour is updated.
		gvk.postFxConstants.mode[2] = gvk.sceneWidth;
		gvk.postFxConstants.mode[3] = gvk.sceneHeight;
		gvk.postFxConstants.upscale[0] = gvk.width;
		gvk.postFxConstants.upscale[1] = gvk.height;
		gvk.postFxConstants.upscale[2] = gvk.sgsrMode;
		gvk.postFxConstants.upscale[3] =
			(uint32)(gvk.renderScaleEffectivePercent+0.5f);
		gvk.viewCount = params->viewCount ? params->viewCount : 1;
		gvk.colourFormat = params->colourFormat;
		gvk.fragmentDensityMapEnabled =
			(params->fragmentDensityMapEnabled != 0 &&
			 gvk.sceneWidth == gvk.width &&
			 gvk.sceneHeight == gvk.height &&
			 gvk.sgsrMode == SGSR_OFF) ? 1 : 0;

		vkGetPhysicalDeviceProperties(gvk.physicalDevice, &gvk.deviceProperties);
		vkGetPhysicalDeviceMemoryProperties(gvk.physicalDevice, &gvk.memoryProperties);
		vkGetPhysicalDeviceFeatures(gvk.physicalDevice, &gvk.deviceFeatures);
		if(params->hasEnabledFeatures){
			gvk.deviceFeatures = params->enabledFeatures;
			if(params->maxSamplerAnisotropy >= 1)
				gvk.deviceProperties.limits.maxSamplerAnisotropy =
					std::min(gvk.deviceProperties.limits.maxSamplerAnisotropy, params->maxSamplerAnisotropy);
		}
		gvk.supportsBC = gvk.deviceFeatures.textureCompressionBC ? 1 : 0;
		const VkSampleCountFlags framebufferSamples =
			gvk.deviceProperties.limits.framebufferColorSampleCounts &
			gvk.deviceProperties.limits.framebufferDepthSampleCounts;
		gvk.sceneSamples = VK_SAMPLE_COUNT_1_BIT;
		if(gvk.sgsrMode == SGSR_OFF){
			if(params->sceneSampleCount >= 4 &&
			   (framebufferSamples & VK_SAMPLE_COUNT_4_BIT))
				gvk.sceneSamples = VK_SAMPLE_COUNT_4_BIT;
			else if(params->sceneSampleCount >= 2 &&
			        (framebufferSamples & VK_SAMPLE_COUNT_2_BIT))
				gvk.sceneSamples = VK_SAMPLE_COUNT_2_BIT;
		}
		// Camera motion is reconstructed directly from depth at full precision.
		// Dynamic object roots occupy a small NDC range, so x8 encoded RG8 SNORM
		// halves attachment memory and bandwidth. Fall back on unusual hardware.
		gvk.motionFormat = VK_FORMAT_R8G8_SNORM;
		VkFormatProperties motionProperties = {};
		vkGetPhysicalDeviceFormatProperties(gvk.physicalDevice,
			gvk.motionFormat, &motionProperties);
		const VkFormatFeatureFlags motionRequired =
			VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
			VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
			VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
		if((motionProperties.optimalTilingFeatures & motionRequired) !=
		   motionRequired)
			gvk.motionFormat = VK_FORMAT_R16G16_SFLOAT;

		VKLOG("adopting device %s, output=%ux%u scene=%ux%u x%u views, "
		      "SGSR2-foundation=%u MSAA=%ux motion-format=%d BC=%d", gvk.deviceProperties.deviceName,
		      gvk.width, gvk.height, gvk.sceneWidth, gvk.sceneHeight,
		      gvk.viewCount, gvk.sgsrMode,
		      gvk.sceneSamples == VK_SAMPLE_COUNT_4_BIT ? 4u :
		      gvk.sceneSamples == VK_SAMPLE_COUNT_2_BIT ? 2u : 1u,
		      (int)gvk.motionFormat,
		      (int)gvk.supportsBC);

		VkCommandPoolCreateInfo poolInfo = {};
		poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
		poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
		poolInfo.queueFamilyIndex = gvk.queueFamilyIndex;
		if(vkCreateCommandPool(gvk.device, &poolInfo, nil, &gvk.commandPool) != VK_SUCCESS)
			return 0;

		VkCommandBufferAllocateInfo commandInfo = {};
		commandInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
		commandInfo.commandPool = gvk.commandPool;
		commandInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		commandInfo.commandBufferCount = NUM_FRAME_CONTEXTS;
		VkCommandBuffer commandBuffers[NUM_FRAME_CONTEXTS] = {};
		if(vkAllocateCommandBuffers(gvk.device, &commandInfo,
		                            commandBuffers) != VK_SUCCESS)
			return 0;
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++)
			gvk.frames[i].commandBuffer = commandBuffers[i];

		VkFenceCreateInfo fenceInfo = {};
		fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
		fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++)
			if(vkCreateFence(gvk.device, &fenceInfo, nil,
			                 &gvk.frames[i].fence) != VK_SUCCESS)
				return 0;

		// Timestamp queries are optional.  Check the actual queue family rather
		// than assuming that every Vulkan graphics queue exposes timestamp bits.
		uint32 queueFamilyCount = 0;
		vkGetPhysicalDeviceQueueFamilyProperties(
			gvk.physicalDevice, &queueFamilyCount, nil);
		if(gvk.queueFamilyIndex < queueFamilyCount){
			VkQueueFamilyProperties *queueFamilies =
				new VkQueueFamilyProperties[queueFamilyCount];
			vkGetPhysicalDeviceQueueFamilyProperties(
				gvk.physicalDevice, &queueFamilyCount, queueFamilies);
			gvk.frameTimestampValidBits =
				queueFamilies[gvk.queueFamilyIndex].timestampValidBits;
			delete[] queueFamilies;
		}
		if(gvk.deviceProperties.limits.timestampComputeAndGraphics &&
		   gvk.frameTimestampValidBits != 0){
			VkQueryPoolCreateInfo queryInfo = {};
			queryInfo.sType =
				VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
			queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
			queryInfo.queryCount = GpuPassProfile::QueryCount;
			bool32 allQueryPoolsCreated = 1;
			for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++)
				if(vkCreateQueryPool(gvk.device, &queryInfo, nil,
				                     &gvk.frames[i].timestampQueryPool) !=
				   VK_SUCCESS){
					allQueryPoolsCreated = 0;
					break;
				}
			if(allQueryPoolsCreated)
				VKLOG("GPU frame timestamps enabled (%u valid bits, "
				      "%.3f ns/tick, pass interval=%u frames)",
				      gvk.frameTimestampValidBits,
				      gvk.deviceProperties.limits.timestampPeriod,GpuPassProfile::SampleInterval);
			else{
				for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
					if(gvk.frames[i].timestampQueryPool)
						vkDestroyQueryPool(
							gvk.device,
							gvk.frames[i].timestampQueryPool, nil);
					gvk.frames[i].timestampQueryPool = VK_NULL_HANDLE;
				}
				VKLOG("GPU frame timestamps unavailable: query pool "
				      "creation failed");
			}
		}else
			VKLOG("GPU frame timestamps unavailable on queue family %u",
			      gvk.queueFamilyIndex);

		gvk.sceneReflectionDivisor = params->sceneReflectionDivisor;
		chooseSceneReflectionSize();
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
			if(!createDepthBuffer(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			if(!createSceneColour(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			// Lazy-allocate reduced-reflection copies only when reflections are active;
			// reduceSceneForReflection() allocates on demand if enabled later.
			if(sceneReflectionsActive() && !createSceneReflection(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			if(!createSceneMsaaColour(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			if(!createResolvedHistory(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			if(!createSgsr2ConvertImage(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			if(!createMotionImage(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
		}
		if(!createRenderPass() || !createFullDensityFdm())
			return 0;
		createHizCompute();
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
			if(!createSceneFramebuffer(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			if(!createMotionFramebuffer(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
			if(!createSgsr2ConvertFramebuffer(gvk.frames[i])){
				gLastDeviceOpenRenderTargetFailure = 1;
				return 0;
			}
		}
		if(!createMotionResources()){
			gLastDeviceOpenRenderTargetFailure = 1;
			return 0;
		}
		if(!createSgsr2ConvertResources()){
			gLastDeviceOpenRenderTargetFailure = 1;
			return 0;
		}
		if(!createPostFxResources())
			return 0;

		resetRenderState();
		// The pipeline cache builds against gvk.renderPass, so it can only be
		// created once the render pass exists.
		if(!stateInit())
			return 0;
		gvk.activeFrame = 0;
		gvk.nextFrame = 0;
		gvk.lastSubmittedFrame = 0;
		gvk.hasSubmittedFrame = 0;
		gvk.temporalHistoryValid = 0;
		gvk.motionFrameSerial = 0;
		resetAtomicMotionHistory();
		gvk.frameCommands = gvk.frames[0].commandBuffer;
		setStateFrame(0);
		gvk.initialised = 1;
		VKLOG("%u Vulkan frame contexts enabled", NUM_FRAME_CONTEXTS);
		return 1;
	}

	case DEVICECLOSE:
		stopGeneratedMips();
		if(gvk.device != VK_NULL_HANDLE){
			vkDeviceWaitIdle(gvk.device);
			resetAtomicMotionHistory();
			for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
				flushRetired(i);
				if(frameStaging[i].mapped){
					vkUnmapMemory(gvk.device, frameStaging[i].memory);
					frameStaging[i].mapped = nil;
				}
				if(frameStaging[i].buffer){
					vkDestroyBuffer(gvk.device, frameStaging[i].buffer, nil);
					frameStaging[i].buffer = VK_NULL_HANDLE;
				}
				if(frameStaging[i].memory){
					vkFreeMemory(gvk.device, frameStaging[i].memory, nil);
					frameStaging[i].memory = VK_NULL_HANDLE;
				}
				frameStaging[i].capacity = 0;
				frameStaging[i].offset = 0;
			}
			stateShutdown();
			for(uint32 frameIndex = 0;
			    frameIndex < NUM_FRAME_CONTEXTS; frameIndex++){
				FrameContext &frame = gvk.frames[frameIndex];
				if(!gvk.fragmentDensityMapEnabled && frame.sceneFramebuffer)
					vkDestroyFramebuffer(
						gvk.device, frame.sceneFramebuffer, nil);
				for(uint32 i = 0; i < frame.numSceneFramebuffers; i++)
					if(frame.sceneFramebuffers[i])
						vkDestroyFramebuffer(
							gvk.device, frame.sceneFramebuffers[i], nil);
				for(uint32 i = 0; i < frame.numFramebuffers; i++)
					if(frame.framebuffers[i])
						vkDestroyFramebuffer(
							gvk.device, frame.framebuffers[i], nil);
				if(frame.motionFramebuffer)
					vkDestroyFramebuffer(
						gvk.device, frame.motionFramebuffer, nil);
				if(frame.sgsrConvertFramebuffer)
					vkDestroyFramebuffer(
						gvk.device, frame.sgsrConvertFramebuffer, nil);
			}
			if(gvk.sgsrConvertPipeline)
				vkDestroyPipeline(gvk.device, gvk.sgsrConvertPipeline, nil);
			if(gvk.sgsrConvertPipelineLayout)
				vkDestroyPipelineLayout(gvk.device,
				                        gvk.sgsrConvertPipelineLayout, nil);
			if(gvk.sgsrConvertDescriptorPool)
				vkDestroyDescriptorPool(gvk.device,
				                        gvk.sgsrConvertDescriptorPool, nil);
			if(gvk.sgsrConvertDescriptorLayout)
				vkDestroyDescriptorSetLayout(gvk.device,
				                              gvk.sgsrConvertDescriptorLayout, nil);
			if(gvk.motionPipeline) vkDestroyPipeline(gvk.device, gvk.motionPipeline, nil);
			if(gvk.motionPipelineLayout) vkDestroyPipelineLayout(gvk.device, gvk.motionPipelineLayout, nil);
			if(gvk.motionDescriptorPool) vkDestroyDescriptorPool(gvk.device, gvk.motionDescriptorPool, nil);
			if(gvk.motionDescriptorLayout) vkDestroyDescriptorSetLayout(gvk.device, gvk.motionDescriptorLayout, nil);
			if(gvk.motionDepthSampler) vkDestroySampler(gvk.device, gvk.motionDepthSampler, nil);
			if(gvk.postFxPipeline) vkDestroyPipeline(gvk.device, gvk.postFxPipeline, nil);
			if(gvk.postFxNativePipeline) vkDestroyPipeline(gvk.device, gvk.postFxNativePipeline, nil);
			if(gvk.postFxNativeFilteredPipeline) vkDestroyPipeline(gvk.device, gvk.postFxNativeFilteredPipeline, nil);
			if(gvk.postFxPipelineLayout) vkDestroyPipelineLayout(gvk.device, gvk.postFxPipelineLayout, nil);
			if(gvk.postFxDescriptorPool) vkDestroyDescriptorPool(gvk.device, gvk.postFxDescriptorPool, nil);
			if(gvk.postFxDescriptorLayout) vkDestroyDescriptorSetLayout(gvk.device, gvk.postFxDescriptorLayout, nil);
			if(gvk.postFxSampler) vkDestroySampler(gvk.device, gvk.postFxSampler, nil);
			for(int32 panel = 0; panel < PanelTargetCount; panel++){
				destroyWristPanelTarget(gWristPanels[panel]);
				if(gWristPanels[panel].raster){
					gWristPanels[panel].raster->destroy();
					gWristPanels[panel].raster = nil;
				}
			}
			destroyPdaCaptureResources();
			gPdaCameraCapture = gPdaCameraWanted = gPdaCameraFrameValid = 0;
			gPdaCameraCullPoseValid = gPdaCameraCullProjValid = gPdaCameraCullProjDirty = 0;
			if(gvk.postFxRenderPass) vkDestroyRenderPass(gvk.device, gvk.postFxRenderPass, nil);
			if(gvk.motionRenderPass) vkDestroyRenderPass(gvk.device, gvk.motionRenderPass, nil);
			if(gvk.sgsrConvertRenderPass)
				vkDestroyRenderPass(gvk.device, gvk.sgsrConvertRenderPass, nil);
			if(gvk.renderPass) vkDestroyRenderPass(gvk.device, gvk.renderPass, nil);
			if(gvk.hizDepthStorePass) vkDestroyRenderPass(gvk.device, gvk.hizDepthStorePass, nil);
			gvk.hizDepthStorePass = VK_NULL_HANDLE;
			if(gScopeStorePass) vkDestroyRenderPass(gvk.device, gScopeStorePass, nil);
			if(gScopeLoadPass) vkDestroyRenderPass(gvk.device, gScopeLoadPass, nil);
			gScopeStorePass = gScopeLoadPass = VK_NULL_HANDLE;
			destroyFullDensityFdm();
			destroyHizCompute();
			destroySpaceWarpResources();
			gScopeCapture = gScopeWanted = gScopeFrameValid = 0;
			gScopeWorldDraws.clear();
			gScopeLensDraws.clear();
			gMirrorHandDraws.clear();
			gPdaWeaponDraws.clear();
			beginVehicleMirrors(1);
			for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
				FrameContext &frame = gvk.frames[i];
				if(frame.sceneColourView)
					vkDestroyImageView(gvk.device,
					                   frame.sceneColourView, nil);
				if(frame.sceneColourImage)
					vkDestroyImage(gvk.device,
					               frame.sceneColourImage, nil);
				if(frame.sceneColourMemory)
					vkFreeMemory(gvk.device,
						             frame.sceneColourMemory, nil);
				if(frame.sceneReflectionView)
					vkDestroyImageView(gvk.device,
					                   frame.sceneReflectionView, nil);
				if(frame.sceneReflectionImage)
					vkDestroyImage(gvk.device,
					               frame.sceneReflectionImage, nil);
				if(frame.sceneReflectionMemory)
					vkFreeMemory(gvk.device,
						             frame.sceneReflectionMemory, nil);
				if(frame.sceneMsaaView)
					vkDestroyImageView(gvk.device,
					                   frame.sceneMsaaView, nil);
				if(frame.sceneMsaaImage)
					vkDestroyImage(gvk.device,
					               frame.sceneMsaaImage, nil);
				if(frame.sceneMsaaMemory)
					vkFreeMemory(gvk.device,
					             frame.sceneMsaaMemory, nil);
				if(frame.resolvedHistoryView)
					vkDestroyImageView(gvk.device,
					                   frame.resolvedHistoryView, nil);
				if(frame.resolvedHistoryImage)
					vkDestroyImage(gvk.device,
					               frame.resolvedHistoryImage, nil);
				if(frame.resolvedHistoryMemory)
					vkFreeMemory(gvk.device,
					             frame.resolvedHistoryMemory, nil);
				if(frame.motionMapped && frame.motionBufferMemory)
					vkUnmapMemory(gvk.device, frame.motionBufferMemory);
				if(frame.motionBuffer)
					vkDestroyBuffer(gvk.device, frame.motionBuffer, nil);
				if(frame.motionBufferMemory)
					vkFreeMemory(gvk.device, frame.motionBufferMemory, nil);
				if(frame.motionView)
					vkDestroyImageView(gvk.device, frame.motionView, nil);
				if(frame.motionImage)
					vkDestroyImage(gvk.device, frame.motionImage, nil);
				if(frame.motionMemory)
					vkFreeMemory(gvk.device, frame.motionMemory, nil);
				if(frame.sgsrConvertView)
					vkDestroyImageView(gvk.device,
					                   frame.sgsrConvertView, nil);
				if(frame.sgsrConvertImage)
					vkDestroyImage(gvk.device,
					               frame.sgsrConvertImage, nil);
				if(frame.sgsrConvertMemory)
					vkFreeMemory(gvk.device,
					             frame.sgsrConvertMemory, nil);
				if(frame.depthView)
					vkDestroyImageView(gvk.device, frame.depthView, nil);
				if(frame.depthImage)
					vkDestroyImage(gvk.device, frame.depthImage, nil);
				if(frame.depthMemory)
					vkFreeMemory(gvk.device, frame.depthMemory, nil);
				if(frame.timestampQueryPool)
					vkDestroyQueryPool(gvk.device,
					                   frame.timestampQueryPool, nil);
				if(frame.fence)
					vkDestroyFence(gvk.device, frame.fence, nil);
			}
			if(gvk.commandPool) vkDestroyCommandPool(gvk.device, gvk.commandPool, nil);
		}
		// The device itself belongs to OpenXR and is destroyed with the
		// session, never here.
		gvk = Globals{};
		return 1;

	case DEVICEINIT:
	case DEVICETERM:
	case DEVICEFINALIZE:
		return 1;

	case DEVICEGETNUMSUBSYSTEMS:
	case DEVICEGETNUMVIDEOMODES:
		return 1;
	case DEVICEGETCURRENTSUBSYSTEM:
	case DEVICEGETCURRENTVIDEOMODE:
		return 0;
	case DEVICESETSUBSYSTEM:
	case DEVICESETVIDEOMODE:
		return 1;
	case DEVICEGETSUBSSYSTEMINFO: {
		SubSystemInfo *info = (SubSystemInfo*)arg;
		if(info != nil && n == 0){
			strncpy(info->name, gvk.deviceProperties.deviceName,
			        sizeof(info->name)-1);
			info->name[sizeof(info->name)-1] = '\0';
			return 1;
		}
		return 0;
	}
	case DEVICEGETVIDEOMODEINFO: {
		VideoMode *mode = (VideoMode*)arg;
		// The headset owns the resolution; report the OpenXR target so any
		// caller inspecting the mode sees the real per-eye size.
		if(mode != nil && n == 0){
			mode->width = (int32)gvk.width;
			mode->height = (int32)gvk.height;
			mode->depth = 32;
			mode->flags = VIDEOMODEEXCLUSIVE;
			return 1;
		}
		return 0;
	}
	default:
		return 0;
	}
}

bool32
didLastDeviceOpenFailForRenderTarget(void)
{
	return gLastDeviceOpenRenderTargetFailure;
}

// ---------------------------------------------------------------------------
// Plugin registration
// ---------------------------------------------------------------------------

static void*
driverOpen(void *object, int32, int32)
{
	Driver *driver = engine->driver[PLATFORM_VULKAN];
	driver->defaultPipeline = makeDefaultPipeline();
	driver->rasterNativeOffset = nativeRasterOffset;
	driver->rasterCreate = rasterCreate;
	driver->rasterLock = rasterLock;
	driver->rasterUnlock = rasterUnlock;
	driver->rasterLockPalette = null::rasterLockPalette;
	driver->rasterUnlockPalette = null::rasterUnlockPalette;
	driver->rasterNumLevels = rasterNumLevels;
	driver->imageFindRasterFormat = imageFindRasterFormat;
	driver->rasterFromImage = rasterFromImage;
	driver->rasterToImage = rasterToImage;
	return object;
}

static void*
driverClose(void *object, int32, int32)
{
	return object;
}

void
registerPlatformPlugins(void)
{
	Driver::registerPlugin(PLATFORM_VULKAN, 0, PLATFORM_VULKAN,
	                       driverOpen, driverClose);
	registerNativeRaster();
}

#else

// Built without RW_VULKAN: keep the symbols so the platform can be selected at
// configure time without conditionalising every caller.
void registerPlatformPlugins(void) {}

#endif

Device renderdevice = {
	0.0f, 1.0f,
#ifdef RW_VULKAN
	vulkan::beginUpdate,
	vulkan::endUpdate,
	vulkan::clearCamera,
	vulkan::showRaster,
	vulkan::rasterRenderFast,
	vulkan::setRenderState,
	vulkan::getRenderState,
	vulkan::im2DRenderLine,
	vulkan::im2DRenderTriangle,
	vulkan::im2DRenderPrimitive,
	vulkan::im2DRenderIndexedPrimitive,
	vulkan::im3DTransform,
	vulkan::im3DRenderPrimitive,
	vulkan::im3DRenderIndexedPrimitive,
	vulkan::im3DEnd,
	vulkan::deviceSystem,
#else
	null::beginUpdate,
	null::endUpdate,
	null::clearCamera,
	null::showRaster,
	null::rasterRenderFast,
	null::setRenderState,
	null::getRenderState,
	null::im2DRenderLine,
	null::im2DRenderTriangle,
	null::im2DRenderPrimitive,
	null::im2DRenderIndexedPrimitive,
	null::im3DTransform,
	null::im3DRenderPrimitive,
	null::im3DRenderIndexedPrimitive,
	null::im3DEnd,
	null::deviceSystem,
#endif
};

}
}
