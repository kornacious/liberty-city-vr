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
#include "vkmem.h"
#include "vkshadow.h"
#include "vkpostfx_tier.h"
#include "vkxr_features.h"
#include "vkdevice_internal.h"
#include "DebugVisualization.h"
#include "NeoRim.h"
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
static const uint32_t kLocalPostFxFragSpv[] =
#include "rw_local_postfx_frag.h"
;
static const uint32_t kSgsr2ConvertFragSpv[] =
#include "rw_sgsr2_convert_frag.h"
;
static const uint32_t kSkyVertSpv[] =
#include "rw_sky_vert.h"
;
static const uint32_t kSkyFragSpv[] =
#include "rw_sky_frag.h"
;
static const uint32_t kHizReduceCompSpv[] =
#include "rw_hiz_reduce_comp.h"
;
static const uint32_t kHizReduceMsaaCompSpv[] =
#include "rw_hiz_reduce_msaa_comp.h"
;
#endif

namespace rw {
namespace vulkan {

static bool32 gLastDeviceOpenRenderTargetFailure;
static bool32 gFxaaIntegerStencilEnabled=0;
bool32 gFxaaIntegerStencilActive=0;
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

VkRenderPass gScopeStorePass, gScopeLoadPass;
static VkImage gFullDensityFdmImage;
static VkDeviceMemory gFullDensityFdmMemory;
VkImageView gFullDensityFdmView;
uint64 gFrameSubmitSerial = 0;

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
		if(buffer){
			vkDestroyBuffer(gvk.device, buffer, nil);
			releaseBufferMemory(buffer);
		}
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
		if(image){
			vkDestroyImage(gvk.device, image, nil);
			releaseImageMemory(image);
		}
		if(memory) vkFreeMemory(gvk.device, memory, nil);
		return;
	}
	RetiredImage retired = { view, image, memory };
	retiredImages[retirementFrame()].push_back(retired);
}

static std::vector<VkDescriptorSet> retiredDescriptorSets[NUM_FRAME_CONTEXTS];
static std::vector<uint32> retiredBindlessSlots[NUM_FRAME_CONTEXTS];

void
retireBindlessSlots(const uint32 *slots, uint32 count)
{
	if(!slots || count == 0)
		return;
	if(!gvk.initialised || (!gvk.inFrame && !gvk.hasSubmittedFrame)){
		recycleBindlessSlots(slots, count);
		return;
	}
	auto &queue = retiredBindlessSlots[retirementFrame()];
	queue.insert(queue.end(), slots, slots + count);
}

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
		if(retired.buffer){
			vkDestroyBuffer(gvk.device, retired.buffer, nil);
			releaseBufferMemory(retired.buffer);
		}
		if(retired.memory) vkFreeMemory(gvk.device, retired.memory, nil);
	}
	retiredBuffers[frameIndex].clear();

	for(size_t i = 0; i < retiredImages[frameIndex].size(); i++){
		const RetiredImage &retired = retiredImages[frameIndex][i];
		if(retired.view) vkDestroyImageView(gvk.device, retired.view, nil);
		if(retired.image){
			vkDestroyImage(gvk.device, retired.image, nil);
			releaseImageMemory(retired.image);
		}
		if(retired.memory) vkFreeMemory(gvk.device, retired.memory, nil);
	}
	retiredImages[frameIndex].clear();

	if(!retiredDescriptorSets[frameIndex].empty()){
		freeTextureDescriptorSets(retiredDescriptorSets[frameIndex].data(),
			(uint32)retiredDescriptorSets[frameIndex].size());
		retiredDescriptorSets[frameIndex].clear();
	}
	if(!retiredBindlessSlots[frameIndex].empty()){
		recycleBindlessSlots(retiredBindlessSlots[frameIndex].data(),
			(uint32)retiredBindlessSlots[frameIndex].size());
		retiredBindlessSlots[frameIndex].clear();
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

	// Sub-allocate non-host-visible device-local buffers from 16 MiB slabs to
	// stay well below desktop maxMemoryAllocationCount (4096) and cut driver
	// allocation stalls during streaming.
	if((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) == 0){
		if(!allocBindDeviceBufferMemory(*bufferOut, properties, actualPropertiesOut)){
			vkDestroyBuffer(gvk.device, *bufferOut, nil);
			*bufferOut = VK_NULL_HANDLE;
			return 0;
		}
		*memoryOut = VK_NULL_HANDLE;
		return 1;
	}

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
#if !defined(__ANDROID__)
		// librw never uses stencil; prefer pure 32-bit float depth on PCVR so
		// format matches OpenXR depth swapchains (D32_SFLOAT) for fast blits
		// and avoids depth+stencil barrier aspect mismatches on AMD/NVIDIA.
		VK_FORMAT_D32_SFLOAT,
#endif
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
#if defined(__ANDROID__)
	// On mobile tilers (Quest/Pico), only back depth in RAM with SAMPLED_BIT
	// when SGSR2, GPU Hi-Z occlusion, or SpaceWarp actually needs readable
	// depth; otherwise keep depth in on-chip tile memory via LAZILY_ALLOCATED.
	const bool32 needSampledDepth =
		gvk.sgsrMode != SGSR_OFF || getWorldOcclusionEnabled() ||
		gvk.depthSamplingRequested != 0;
#else
	const bool32 needSampledDepth = 1;
#endif
	const bool32 sampledDepth =
		gvk.sgsrMode != SGSR_OFF || (gvk.depthSampledSupported != 0 && needSampledDepth);
	gvk.depthSampledActive = sampledDepth;
	if(sampledDepth){
		imageInfo.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
#if !defined(__ANDROID__)
		imageInfo.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
#endif
	}else
		imageInfo.usage |= VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &frame.depthImage) != VK_SUCCESS)
		return 0;

	VkMemoryRequirements requirements;
	vkGetImageMemoryRequirements(gvk.device, frame.depthImage, &requirements);
	uint32 typeIndex = 0;
	bool32 lazyDepth = 0;
	if(!sampledDepth){
		const VkMemoryPropertyFlags lazyFlags =
			VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
			VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
		for(uint32 m = 0; m < gvk.memoryProperties.memoryTypeCount; m++){
			if((requirements.memoryTypeBits & (1u << m)) &&
			   (gvk.memoryProperties.memoryTypes[m].propertyFlags & lazyFlags) == lazyFlags){
				typeIndex = m;
				lazyDepth = 1;
				break;
			}
		}
	}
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
	imageInfo.format = gvk.sceneColourFormat;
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
	viewInfo.format = gvk.sceneColourFormat;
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
	                                    gvk.sceneColourFormat, &properties);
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
	imageInfo.format = gvk.sceneColourFormat;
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
	viewInfo.format = gvk.sceneColourFormat;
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
	imageInfo.format = gvk.sceneColourFormat;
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
	viewInfo.format = gvk.sceneColourFormat;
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
	PFN_vkCreateRenderPass2KHR createRenderPass2Fn = nil;
	bool32 useVrs = (!useFdm && gvk.fragmentShadingRateEnabled != 0 && gvk.vrsView != VK_NULL_HANDLE) ? 1 : 0;
	if(useVrs){
		createRenderPass2Fn = (PFN_vkCreateRenderPass2KHR)vkGetDeviceProcAddr(
			gvk.device, "vkCreateRenderPass2KHR");
		if(createRenderPass2Fn == nil){
			VKLOG("vkCreateRenderPass2KHR unavailable; disabling PCVR VRS");
			useVrs = 0;
			gvk.fragmentShadingRateEnabled = 0;
		}
	}
	// World/HUD target. It is stored because the following post pass samples
	// neighbouring texels for FXAA.
	attachments[0].format = gvk.sceneColourFormat;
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
		attachments[2].format = gvk.sceneColourFormat;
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

	auto createMainPass = [&](VkRenderPass *outPass) -> bool32 {
		if(!useVrs)
			return vkCreateRenderPass(gvk.device, &info, nil, outPass) == VK_SUCCESS ? 1 : 0;
		VkAttachmentDescription2 atts2[4] = {};
		for(uint32 i = 0; i < baseAttachmentCount; ++i){
			atts2[i].sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2;
			atts2[i].flags = attachments[i].flags;
			atts2[i].format = attachments[i].format;
			atts2[i].samples = attachments[i].samples;
			atts2[i].loadOp = attachments[i].loadOp;
			atts2[i].storeOp = attachments[i].storeOp;
			atts2[i].stencilLoadOp = attachments[i].stencilLoadOp;
			atts2[i].stencilStoreOp = attachments[i].stencilStoreOp;
			atts2[i].initialLayout = attachments[i].initialLayout;
			atts2[i].finalLayout = attachments[i].finalLayout;
		}
		atts2[baseAttachmentCount].sType = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2;
		atts2[baseAttachmentCount].format = VK_FORMAT_R8_UINT;
		atts2[baseAttachmentCount].samples = VK_SAMPLE_COUNT_1_BIT;
		atts2[baseAttachmentCount].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		atts2[baseAttachmentCount].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		atts2[baseAttachmentCount].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		atts2[baseAttachmentCount].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		atts2[baseAttachmentCount].initialLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;
		atts2[baseAttachmentCount].finalLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;

		VkAttachmentReference2 colRefs2[2] = {};
		for(uint32 i = 0; i < subpass.colorAttachmentCount; ++i){
			colRefs2[i].sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2;
			colRefs2[i].attachment = colourRefs[i].attachment;
			colRefs2[i].layout = colourRefs[i].layout;
			colRefs2[i].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		}
		VkAttachmentReference2 depthRef2 = {};
		depthRef2.sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2;
		depthRef2.attachment = depthRef.attachment;
		depthRef2.layout = depthRef.layout;
		depthRef2.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
		VkAttachmentReference2 resolveRef2 = {};
		resolveRef2.sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2;
		resolveRef2.attachment = resolveRef.attachment;
		resolveRef2.layout = resolveRef.layout;
		resolveRef2.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		VkAttachmentReference2 vrsRef2 = {};
		vrsRef2.sType = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2;
		vrsRef2.attachment = baseAttachmentCount;
		vrsRef2.layout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;

		VkFragmentShadingRateAttachmentInfoKHR vrsInfo = {};
		vrsInfo.sType = VK_STRUCTURE_TYPE_FRAGMENT_SHADING_RATE_ATTACHMENT_INFO_KHR;
		vrsInfo.pFragmentShadingRateAttachment = &vrsRef2;
		vrsInfo.shadingRateAttachmentTexelSize = {
			gvk.vrsTexelWidth ? gvk.vrsTexelWidth : 16u,
			gvk.vrsTexelHeight ? gvk.vrsTexelHeight : 16u
		};

		VkSubpassDescription2 subpass2 = {};
		subpass2.sType = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2;
		subpass2.pNext = &vrsInfo;
		subpass2.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		subpass2.viewMask = gvk.viewCount > 1 ? viewMask : 0u;
		subpass2.colorAttachmentCount = subpass.colorAttachmentCount;
		subpass2.pColorAttachments = colRefs2;
		subpass2.pResolveAttachments = multisampled ? &resolveRef2 : nil;
		subpass2.pDepthStencilAttachment = &depthRef2;

		VkRenderPassCreateInfo2 rpInfo2 = {};
		rpInfo2.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2;
		rpInfo2.attachmentCount = baseAttachmentCount + 1u;
		rpInfo2.pAttachments = atts2;
		rpInfo2.subpassCount = 1;
		rpInfo2.pSubpasses = &subpass2;
		rpInfo2.correlatedViewMaskCount = gvk.viewCount > 1 ? 1u : 0u;
		rpInfo2.pCorrelatedViewMasks = gvk.viewCount > 1 ? &correlationMask : nil;
		return createRenderPass2Fn(gvk.device, &rpInfo2, nil, outPass) == VK_SUCCESS ? 1 : 0;
	};

	if(!createMainPass(&gvk.renderPass))
		return 0;

	// Dedicated single-view (viewMask=0x1, 1x sample) render pass for auxiliary
	// offscreen targets (vehicle mirrors, wrist panels, sniper scope, LovePad
	// camera). Keeps gl_ViewIndex=0 valid under multiview while cutting GPU
	// shading and auxiliary VRAM by 50-87.5% compared to stereo MSAA.
	{
		VkAttachmentDescription monoAtt[2] = {};
		monoAtt[0].format = gvk.colourFormat;
		monoAtt[0].samples = VK_SAMPLE_COUNT_1_BIT;
		monoAtt[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		monoAtt[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		monoAtt[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		monoAtt[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		monoAtt[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		monoAtt[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

		monoAtt[1].format = gvk.depthFormat;
		monoAtt[1].samples = VK_SAMPLE_COUNT_1_BIT;
		monoAtt[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		monoAtt[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		monoAtt[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		monoAtt[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		monoAtt[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		monoAtt[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

		VkAttachmentReference monoColourRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
		VkAttachmentReference monoDepthRef = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
		VkSubpassDescription monoSubpass = {};
		monoSubpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		monoSubpass.colorAttachmentCount = 1;
		monoSubpass.pColorAttachments = &monoColourRef;
		monoSubpass.pDepthStencilAttachment = &monoDepthRef;

		const uint32 monoViewMask = 0x1u;
		VkRenderPassMultiviewCreateInfo monoMv = {};
		monoMv.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
		monoMv.subpassCount = 1;
		monoMv.pViewMasks = &monoViewMask;
		monoMv.correlationMaskCount = 1;
		monoMv.pCorrelationMasks = &monoViewMask;

		VkRenderPassCreateInfo monoInfo = {};
		monoInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
		monoInfo.pNext = &monoMv;
		monoInfo.attachmentCount = 2;
		monoInfo.pAttachments = monoAtt;
		monoInfo.subpassCount = 1;
		monoInfo.pSubpasses = &monoSubpass;
		if(vkCreateRenderPass(gvk.device, &monoInfo, nil, &gvk.monoRenderPass) != VK_SUCCESS)
			gvk.monoRenderPass = VK_NULL_HANDLE;
	}
	// Compatible render pass that stores depth for the GPU Hi-Z compute
	// reduction when WorldOcclusion is enabled.
	if(gvk.sgsrMode == SGSR_OFF){
		const VkAttachmentStoreOp prevDepthStore = attachments[1].storeOp;
		const VkImageLayout prevDepthFinal = attachments[1].finalLayout;
		attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		if(!createMainPass(&gvk.hizDepthStorePass))
			gvk.hizDepthStorePass = VK_NULL_HANDLE;
		attachments[1].storeOp = prevDepthStore;
		attachments[1].finalLayout = prevDepthFinal;
	}
	// Compatible passes keep the existing scene pipelines. Only scope frames
	// store tile depth/MSAA colour, then load them to draw the completed lens.
	attachments[0].storeOp = attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	if(!createMainPass(&gScopeStorePass))
		return 0;
	for(uint32 i = 0; i < baseAttachmentCount; i++){
		attachments[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		attachments[i].initialLayout = attachments[i].finalLayout;
	}
	if(!createMainPass(&gScopeLoadPass))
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
		VkSubpassDependency convertDep = {};
		convertDep.srcSubpass = 0;
		convertDep.dstSubpass = VK_SUBPASS_EXTERNAL;
		convertDep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		convertDep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		convertDep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
		convertDep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		VkRenderPassMultiviewCreateInfo convertMultiview = multiview;
		convertMultiview.pNext = nil;
		VkRenderPassCreateInfo convertInfo = {};
		convertInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
		convertInfo.pNext = gvk.viewCount > 1 ? &convertMultiview : nil;
		convertInfo.attachmentCount = 1;
		convertInfo.pAttachments = &convert;
		convertInfo.subpassCount = 1;
		convertInfo.pSubpasses = &convertSubpass;
		convertInfo.dependencyCount = 1;
		convertInfo.pDependencies = &convertDep;
		if(vkCreateRenderPass(gvk.device, &convertInfo, nil,
		                      &gvk.sgsrConvertRenderPass) != VK_SUCCESS)
			return 0;
	}
	return 1;
}

VkShaderModule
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
	// Keep Hi-Z compute available both when SGSR is off (via hizDepthStorePass)
	// and when SGSR is active (gvk.renderPass already stores readable depth).
	if(!gvk.depthSampledActive ||
	   (gvk.sgsrMode == SGSR_OFF && gvk.hizDepthStorePass == VK_NULL_HANDLE) ||
	   gvk.viewCount > 2)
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
		gvk.device, getPipelineCache(), 1, &pipeInfo, nil, &gvk.hizPipeline);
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
	}else if(gvk.fragmentShadingRateEnabled && gvk.vrsView != VK_NULL_HANDLE){
		attachments[baseCount] = gvk.vrsView;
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

	VkDescriptorSetLayoutBinding inputBindings[8] = {};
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

	inputBindings[5] = inputBindings[4]; inputBindings[5].binding = 5;
	inputBindings[6] = inputBindings[4]; inputBindings[6].binding = 6;
	inputBindings[7] = inputBindings[4]; inputBindings[7].binding = 7;
	VkDescriptorSetLayoutCreateInfo descriptorLayoutInfo = {};
	descriptorLayoutInfo.sType =
		VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	descriptorLayoutInfo.bindingCount = 8;
	descriptorLayoutInfo.pBindings = inputBindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &descriptorLayoutInfo, nil,
	                               &gvk.postFxDescriptorLayout) != VK_SUCCESS){
		VKERR("failed to create post-FX descriptor layout");
		return 0;
	}

	VkDescriptorPoolSize poolSizes[2] = {};
	poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	poolSizes[0].descriptorCount = NUM_FRAME_CONTEXTS * 7;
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

	VkDescriptorImageInfo imageDescriptors[NUM_FRAME_CONTEXTS][7] = {};
	VkDescriptorBufferInfo bufferDescriptors[NUM_FRAME_CONTEXTS] = {};
	VkWriteDescriptorSet writes[NUM_FRAME_CONTEXTS * 8] = {};
	uint32 writeCount = 0;
	const VkImageView fallbackMaskView = getFallbackTextureView();
	const VkImageView fallbackBloomView = getBloomFallbackView();
	const VkImageView fallbackGtaoView = getGtaoFallbackView();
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
		imageDescriptors[i][2].imageView = gvk.depthSampledActive ?
			gvk.frames[i].depthView : gvk.frames[i].sceneColourView;
		imageDescriptors[i][2].imageLayout = gvk.depthSampledActive ?
			VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL :
			VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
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
			VkWriteDescriptorSet &w = writes[writeCount++];
			w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w.dstSet = descriptorSets[i];
			w.dstBinding = binding;
			w.descriptorCount = 1;
			w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			w.pImageInfo = &imageDescriptors[i][binding];
		}
		bufferDescriptors[i].buffer = gvk.frames[i].motionBuffer;
		bufferDescriptors[i].offset = 0;
		bufferDescriptors[i].range = sizeof(MotionUniformData);
		{
			VkWriteDescriptorSet &w = writes[writeCount++];
			w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w.dstSet = descriptorSets[i];
			w.dstBinding = 3;
			w.descriptorCount = 1;
			w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
			w.pBufferInfo = &bufferDescriptors[i];
		}
		{
			VkWriteDescriptorSet &w = writes[writeCount++];
			w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w.dstSet = descriptorSets[i];
			w.dstBinding = 4;
			w.descriptorCount = 1;
			w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			w.pImageInfo = &imageDescriptors[i][3];
		}
		// Binding 5 (droplet mask) may not have a valid fallback image view yet
		// because createPostFxResources() runs before stateInit(). Skip writing
		// VK_NULL_HANDLE here; prepareMotionUniform() binds it before first use
		// whenever boundDropletMaskView differs from the active mask view.
		gvk.frames[i].boundDropletMaskView = fallbackMaskView;
		if(fallbackMaskView != VK_NULL_HANDLE){
			imageDescriptors[i][4] = imageDescriptors[i][3];
			imageDescriptors[i][4].imageView = fallbackMaskView;
			VkWriteDescriptorSet &w = writes[writeCount++];
			w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w.dstSet = descriptorSets[i];
			w.dstBinding = 5;
			w.descriptorCount = 1;
			w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			w.pImageInfo = &imageDescriptors[i][4];
		}
		gvk.frames[i].boundBloomView = fallbackBloomView;
		if(fallbackBloomView != VK_NULL_HANDLE){
			imageDescriptors[i][5] = imageDescriptors[i][3];
			imageDescriptors[i][5].imageView = fallbackBloomView;
			VkWriteDescriptorSet &w = writes[writeCount++];
			w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w.dstSet = descriptorSets[i];
			w.dstBinding = 6;
			w.descriptorCount = 1;
			w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			w.pImageInfo = &imageDescriptors[i][5];
		}
		gvk.frames[i].boundGtaoView = fallbackGtaoView;
		if(fallbackGtaoView != VK_NULL_HANDLE){
			imageDescriptors[i][6] = imageDescriptors[i][3];
			imageDescriptors[i][6].imageView = fallbackGtaoView;
			VkWriteDescriptorSet &w = writes[writeCount++];
			w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			w.dstSet = descriptorSets[i];
			w.dstBinding = 7;
			w.descriptorCount = 1;
			w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			w.pImageInfo = &imageDescriptors[i][6];
		}
	}
	vkUpdateDescriptorSets(gvk.device, writeCount, writes, 0, nil);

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
		vkCreateGraphicsPipelines(gvk.device, getPipelineCache(), 1,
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
				if(vkCreateGraphicsPipelines(gvk.device, getPipelineCache(), 1,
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
		gvk.device, getPipelineCache(), 1, &info, nil,
		&gvk.sgsrConvertPipeline);
	vkDestroyShaderModule(gvk.device, vertex, nil);
	vkDestroyShaderModule(gvk.device, fragment, nil);
	if(result != VK_SUCCESS)
		return 0;
	VKLOG("official Qualcomm SGSR2 Convert pass enabled");
	return 1;
}

static bool32
createSkyPipeline(void)
{
	if(gvk.device == VK_NULL_HANDLE || gvk.renderPass == VK_NULL_HANDLE ||
	   getSceneLayout() == VK_NULL_HANDLE)
		return 0;

	const VkDescriptorSetLayout setLayout = getSceneLayout();
	VkPipelineLayoutCreateInfo layoutInfo = {};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.setLayoutCount = 1;
	layoutInfo.pSetLayouts = &setLayout;
	layoutInfo.pushConstantRangeCount = 0;
	layoutInfo.pPushConstantRanges = nil;
	if(vkCreatePipelineLayout(gvk.device, &layoutInfo, nil,
	                          &gvk.skyPipelineLayout) != VK_SUCCESS)
		return 0;

	VkShaderModule vert = createPostFxModule(kSkyVertSpv, sizeof(kSkyVertSpv));
	VkShaderModule frag = createPostFxModule(kSkyFragSpv, sizeof(kSkyFragSpv));
	if(vert == VK_NULL_HANDLE || frag == VK_NULL_HANDLE){
		if(vert) vkDestroyShaderModule(gvk.device, vert, nil);
		if(frag) vkDestroyShaderModule(gvk.device, frag, nil);
		return 0;
	}

	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0].sType = stages[1].sType =
		VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vert;
	stages[0].pName = "main";
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = frag;
	stages[1].pName = "main";

	VkPipelineVertexInputStateCreateInfo vertexInput = {};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	VkPipelineInputAssemblyStateCreateInfo assembly = {};
	assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo viewport = {};
	viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewport.viewportCount = 1;
	viewport.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo raster = {};
	raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	raster.polygonMode = VK_POLYGON_MODE_FILL;
	raster.cullMode = VK_CULL_MODE_NONE;
	raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	raster.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo multisample = {};
	multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisample.rasterizationSamples = gvk.sceneSamples;
	VkPipelineDepthStencilStateCreateInfo depthStencil = {};
	depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	// Depth test LESS_OR_EQUAL against depth=1.0 lets the hidden-area visibility
	// mask (z=0.0) early-Z reject sky shading in invisible lens corners.
	depthStencil.depthTestEnable = VK_TRUE;
	depthStencil.depthWriteEnable = VK_FALSE;
	depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
	VkPipelineColorBlendAttachmentState blends[2] = {};
	blends[0].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
	                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	blends[1].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
	VkPipelineColorBlendStateCreateInfo blend = {};
	blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	blend.attachmentCount = gvk.sgsrMode != SGSR_OFF ? 2u : 1u;
	blend.pAttachments = blends;
	const VkDynamicState dynamicStates[2] = {
		VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
	};
	VkPipelineDynamicStateCreateInfo dynamic = {};
	dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamic.dynamicStateCount = 2;
	dynamic.pDynamicStates = dynamicStates;

	VkPipelineFragmentShadingRateStateCreateInfoKHR vrsState = {};
	vrsState.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
	vrsState.fragmentSize = { 1, 1 };
	vrsState.combinerOps[0] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
	vrsState.combinerOps[1] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR;

	VkGraphicsPipelineCreateInfo pipeInfo = {};
	pipeInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pipeInfo.pNext = gvk.fragmentShadingRateEnabled ? &vrsState : nil;
	pipeInfo.stageCount = 2;
	pipeInfo.pStages = stages;
	pipeInfo.pVertexInputState = &vertexInput;
	pipeInfo.pInputAssemblyState = &assembly;
	pipeInfo.pViewportState = &viewport;
	pipeInfo.pRasterizationState = &raster;
	pipeInfo.pMultisampleState = &multisample;
	pipeInfo.pDepthStencilState = &depthStencil;
	pipeInfo.pColorBlendState = &blend;
	pipeInfo.pDynamicState = &dynamic;
	pipeInfo.layout = gvk.skyPipelineLayout;
	pipeInfo.renderPass = gvk.renderPass;
	const VkResult res = vkCreateGraphicsPipelines(
		gvk.device, getPipelineCache(), 1, &pipeInfo, nil, &gvk.skyPipeline);
	vkDestroyShaderModule(gvk.device, vert, nil);
	vkDestroyShaderModule(gvk.device, frag, nil);
	if(res != VK_SUCCESS){
		gvk.skyPipeline = VK_NULL_HANDLE;
		return 0;
	}
	return 1;
}

static bool32
createLocalPostFxPipelines(void)
{
	if(gvk.device == VK_NULL_HANDLE || gvk.renderPass == VK_NULL_HANDLE ||
	   gvk.sgsrMode != SGSR_OFF)
		return 0;

	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(float32) * 8; // vec4 colour + vec4 sizeInv

	VkPipelineLayoutCreateInfo layoutInfo = {};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.pushConstantRangeCount = 1;
	layoutInfo.pPushConstantRanges = &pushRange;
	if(vkCreatePipelineLayout(gvk.device, &layoutInfo, nil,
	                          &gvk.localPostFxPipelineLayout) != VK_SUCCESS)
		return 0;

	VkShaderModule vert = createPostFxModule(kPostFxVertSpv, sizeof(kPostFxVertSpv));
	VkShaderModule frag = createPostFxModule(kLocalPostFxFragSpv, sizeof(kLocalPostFxFragSpv));
	if(vert == VK_NULL_HANDLE || frag == VK_NULL_HANDLE){
		if(vert) vkDestroyShaderModule(gvk.device, vert, nil);
		if(frag) vkDestroyShaderModule(gvk.device, frag, nil);
		return 0;
	}

	VkPipelineShaderStageCreateInfo stages[2] = {};
	stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	stages[0].module = vert;
	stages[0].pName = "main";
	stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	stages[1].module = frag;
	stages[1].pName = "main";

	VkPipelineVertexInputStateCreateInfo vertexInput = {};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	VkPipelineInputAssemblyStateCreateInfo assembly = {};
	assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo viewport = {};
	viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewport.viewportCount = 1;
	viewport.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo raster = {};
	raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	raster.polygonMode = VK_POLYGON_MODE_FILL;
	raster.cullMode = VK_CULL_MODE_NONE;
	raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	raster.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo multisample = {};
	multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisample.rasterizationSamples = gvk.sceneSamples;
	VkPipelineDepthStencilStateCreateInfo depthStencil = {};
	depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	depthStencil.depthTestEnable = VK_FALSE;
	depthStencil.depthWriteEnable = VK_FALSE;
	const VkDynamicState dynamicStates[2] = {
		VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR
	};
	VkPipelineDynamicStateCreateInfo dynamic = {};
	dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamic.dynamicStateCount = 2;
	dynamic.pDynamicStates = dynamicStates;

	VkPipelineFragmentShadingRateStateCreateInfoKHR vrsState = {};
	vrsState.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
	vrsState.fragmentSize = { 1, 1 };
	vrsState.combinerOps[0] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
	vrsState.combinerOps[1] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;

	// Multiplicative blend: dst.rgb = dst.rgb * src.rgb (colour filter * vignette * (1 - fadeA))
	VkPipelineColorBlendAttachmentState mulBlendAtt = {};
	mulBlendAtt.blendEnable = VK_TRUE;
	mulBlendAtt.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
	mulBlendAtt.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
	mulBlendAtt.colorBlendOp = VK_BLEND_OP_ADD;
	mulBlendAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
	mulBlendAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
	mulBlendAtt.alphaBlendOp = VK_BLEND_OP_ADD;
	mulBlendAtt.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
	                             VK_COLOR_COMPONENT_B_BIT;
	VkPipelineColorBlendStateCreateInfo blend = {};
	blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	blend.attachmentCount = 1;
	blend.pAttachments = &mulBlendAtt;

	VkGraphicsPipelineCreateInfo pipeInfo = {};
	pipeInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pipeInfo.pNext = gvk.fragmentShadingRateEnabled ? &vrsState : nil;
	pipeInfo.stageCount = 2;
	pipeInfo.pStages = stages;
	pipeInfo.pVertexInputState = &vertexInput;
	pipeInfo.pInputAssemblyState = &assembly;
	pipeInfo.pViewportState = &viewport;
	pipeInfo.pRasterizationState = &raster;
	pipeInfo.pMultisampleState = &multisample;
	pipeInfo.pDepthStencilState = &depthStencil;
	pipeInfo.pColorBlendState = &blend;
	pipeInfo.pDynamicState = &dynamic;
	pipeInfo.layout = gvk.localPostFxPipelineLayout;
	pipeInfo.renderPass = gvk.renderPass;

	const VkResult mulRes = vkCreateGraphicsPipelines(
		gvk.device, getPipelineCache(), 1, &pipeInfo, nil, &gvk.localPostFxMulPipeline);

	// Additive blend: dst.rgb = dst.rgb + src.rgb (coloured screen fade)
	VkPipelineColorBlendAttachmentState addBlendAtt = mulBlendAtt;
	addBlendAtt.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
	addBlendAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
	blend.pAttachments = &addBlendAtt;
	const VkResult addRes = vkCreateGraphicsPipelines(
		gvk.device, getPipelineCache(), 1, &pipeInfo, nil, &gvk.localPostFxAddPipeline);

	vkDestroyShaderModule(gvk.device, vert, nil);
	vkDestroyShaderModule(gvk.device, frag, nil);
	if(mulRes != VK_SUCCESS || addRes != VK_SUCCESS){
		if(gvk.localPostFxMulPipeline){
			vkDestroyPipeline(gvk.device, gvk.localPostFxMulPipeline, nil);
			gvk.localPostFxMulPipeline = VK_NULL_HANDLE;
		}
		if(gvk.localPostFxAddPipeline){
			vkDestroyPipeline(gvk.device, gvk.localPostFxAddPipeline, nil);
			gvk.localPostFxAddPipeline = VK_NULL_HANDLE;
		}
		return 0;
	}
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

bool32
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

void
setIdentityMatrix(float32 matrix[16])
{
	memset(matrix, 0, sizeof(float32)*16);
	matrix[0] = matrix[5] = matrix[10] = matrix[15] = 1.0f;
}

static LateLatchCallback gLateLatchCallback = nil;

void
setLateLatchCallback(LateLatchCallback cb)
{
	gLateLatchCallback = cb;
}

void
setDynamicRenderExtent(uint32 width, uint32 height)
{
	if(width == 0 || height == 0 || width >= gvk.width || height >= gvk.height){
		gvk.dynamicWidth = 0;
		gvk.dynamicHeight = 0;
	}else{
		gvk.dynamicWidth = width;
		gvk.dynamicHeight = height;
	}
}

void
getDynamicRenderExtent(uint32 *outWidth, uint32 *outHeight)
{
	const bool32 drsActive =
		gvk.dynamicWidth > 0 && gvk.dynamicHeight > 0 &&
		gvk.sgsrMode == SGSR_OFF && !gvk.fragmentDensityMapEnabled;
	if(outWidth) *outWidth = drsActive ? gvk.dynamicWidth : gvk.width;
	if(outHeight) *outHeight = drsActive ? gvk.dynamicHeight : gvk.height;
}

void
setGtaoEnabled(bool32 enabled)
{
#if defined(__ANDROID__)
	(void)enabled;
	gvk.gtaoEnabled = 0;
#else
	gvk.gtaoEnabled = enabled ? 1 : 0;
	if(gvk.gtaoEnabled && !gvk.depthSampledActive)
		gvk.depthSamplingRequested = 1;
#endif
}

bool32
getGtaoEnabled(void)
{
	return gvk.gtaoEnabled;
}

bool32
isGtaoActive(void)
{
#if defined(__ANDROID__)
	return 0;
#else
	return (gvk.gtaoEnabled && gvk.depthSampledActive && gvk.firstPersonActive) ? 1 : 0;
#endif
}

static bool32
wantPcvrHalfDepthPass(void)
{
#if defined(__ANDROID__)
	return 0;
#else
	return (gvk.depthSampledActive && gvk.firstPersonActive &&
	        (gvk.gtaoEnabled || sceneReflectionsActive())) ? 1 : 0;
#endif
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
	data.dropParams[2]=gvk.sharpeningStrength;
	data.dropParams[3]=(gvk.hdrBloomActive && gvk.firstPersonActive) ? 1.0f : 0.0f;
	data.comfortParams[0]=gvk.firstPersonActive ? gvk.comfortVignette : 0.0f;
	data.comfortParams[1]=(gvk.pdaUnderlayActive && gvk.firstPersonActive) ? 1.0f : 0.0f;
	data.comfortParams[2]=0.0f;
	data.comfortParams[3]=0.0f;
	VkImageView mask=getFallbackTextureView();
	if(gvk.neoDropMask){
		auto native=PLUGINOFFSET(VulkanRaster,gvk.neoDropMask,nativeRasterOffset);
		if(native->view)mask=native->view;
	}
	if(frame.boundDropletMaskView != mask){
		VkDescriptorImageInfo image={gvk.postFxSampler,mask,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		VkWriteDescriptorSet write={};write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet=frame.postFxDescriptor;write.dstBinding=5;write.descriptorCount=1;
		write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
		vkUpdateDescriptorSets(gvk.device,1,&write,0,nil);
		frame.boundDropletMaskView = mask;
	}
	memcpy(frame.motionMapped, &data, sizeof(data));
	if(gvk.sgsrMode != SGSR_OFF) gvk.temporalHistoryValid = gvk.firstPersonActive;
}

static void
upgradeLazyDepthToSampled(void)
{
	if(!gvk.initialised || gvk.depthSampledActive || !gvk.depthSampledSupported ||
	   !gvk.depthSamplingRequested || gvk.sgsrMode != SGSR_OFF)
		return;
	vkDeviceWaitIdle(gvk.device);
	destroySpaceWarpResources();
	destroyHizCompute();
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		FrameContext &f = gvk.frames[i];
		if(!gvk.fragmentDensityMapEnabled && f.sceneFramebuffer){
			vkDestroyFramebuffer(gvk.device, f.sceneFramebuffer, nil);
			f.sceneFramebuffer = VK_NULL_HANDLE;
		}
		for(uint32 j = 0; j < f.numSceneFramebuffers; j++){
			if(f.sceneFramebuffers[j])
				vkDestroyFramebuffer(gvk.device, f.sceneFramebuffers[j], nil);
			f.sceneFramebuffers[j] = VK_NULL_HANDLE;
			f.sceneFdmViews[j] = VK_NULL_HANDLE;
		}
		f.numSceneFramebuffers = 0;
		f.sceneFramebuffer = VK_NULL_HANDLE;
		for(uint32 j = 0; j < f.numDirectFramebuffers; j++){
			if(f.directFramebuffers[j])
				vkDestroyFramebuffer(gvk.device, f.directFramebuffers[j], nil);
			f.directFramebuffers[j] = VK_NULL_HANDLE;
			f.directColourViews[j] = VK_NULL_HANDLE;
			f.directFdmViews[j] = VK_NULL_HANDLE;
		}
		f.numDirectFramebuffers = 0;
		f.directFramebuffer = VK_NULL_HANDLE;
		if(f.depthView){
			vkDestroyImageView(gvk.device, f.depthView, nil);
			f.depthView = VK_NULL_HANDLE;
		}
		if(f.depthImage){
			vkDestroyImage(gvk.device, f.depthImage, nil);
			f.depthImage = VK_NULL_HANDLE;
		}
		if(f.depthMemory){
			vkFreeMemory(gvk.device, f.depthMemory, nil);
			f.depthMemory = VK_NULL_HANDLE;
		}
	}
	bool32 ok = 1;
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS && ok; i++){
		if(!createDepthBuffer(gvk.frames[i]) ||
		   !createSceneFramebuffer(gvk.frames[i]))
			ok = 0;
	}
	if(ok){
		createHizCompute();
		VKLOG("upgraded lazy depth buffers to RAM-backed SAMPLED depth for SpaceWarp/Hi-Z");
	}else{
		gvk.depthSampledActive = 0;
		VKERR("failed to upgrade lazy depth buffers to sampled depth");
	}
}

bool32
beginFrame(VkImage colourImage, VkImageView colourView, VkImageView foveationView)
{
	gFxaaIntegerStencilActive=0;
	resetFrameBeginStats();
	resetAtomicSubmissionStats();
	if(!gvk.initialised || gvk.inFrame)
		return 0;
	if(gvk.depthSamplingRequested && !gvk.depthSampledActive &&
	   gvk.depthSampledSupported && gvk.sgsrMode == SGSR_OFF)
		upgradeLazyDepthToSampled();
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
	drainFinishedAutoLods();
	resetPostFxTierFrameState();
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

	// Decide whether this frame can render directly into the OpenXR swapchain
	// target (including 2x/4x in-GMEM MSAA pResolveAttachments) and skip the
	// fullscreen PostFX pass. Pixel-local effects (factorable GTA III colour
	const bool32 spaceWarpActive = prepareSpaceWarpForFrame();
	const bool32 depthLayerActive = prepareDepthLayerForFrame();
#if !defined(__ANDROID__)
	preparePostFxTierForFrame(
		frameIndex,
		(gvk.depthSampledActive && (gvk.gtaoEnabled || sceneReflectionsActive())) ? 1 : 0,
		(gvk.depthSampledActive && gvk.gtaoEnabled) ? 1 : 0,
		gvk.hdrBloomActive,
		frame.depthView,
		frame.sceneColourView);
#endif

	// Fast path: when no neighbour-reading post pass (FXAA, RCAS, HDR bloom,
	// GTAO, reflections, SGSR, rain droplets) or secondary depth-read pass
	// (SpaceWarp, Positional Depth Layer) is active and the colour filter can be
	// factored into local multiply+add GMEM draws, render directly to the OpenXR
	// swapchain target.
	const bool32 directMultisampled = gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	const bool32 canLocalColour =
		gvk.postFxConstants.mode[0] == 0 ||
		gvk.postFxConstants.mode[0] == 2 ||
		(gvk.postFxConstants.mode[0] == 1 &&
		 canFactorPostFxColour(gvk.postFxConstants.blurColour));
	const bool32 directCandidate =
		colourImage != VK_NULL_HANDLE &&
		!gvk.hdrBloomActive &&
		!gvk.pdaUnderlayActive &&
		!spaceWarpActive &&
		!depthLayerActive &&
		!isGtaoActive() &&
		gvk.sceneColourFormat == gvk.colourFormat &&
		(!directMultisampled || frame.sceneMsaaView != VK_NULL_HANDLE) &&
		gvk.sgsrMode == SGSR_OFF &&
		gvk.sceneWidth == gvk.width &&
		gvk.sceneHeight == gvk.height &&
		!sceneReflectionsActive() &&
		gvk.postFxConstants.mode[1] == 0 &&
		canLocalColour &&
		gvk.localPostFxMulPipeline != VK_NULL_HANDLE &&
		gvk.localPostFxAddPipeline != VK_NULL_HANDLE &&
		gvk.sharpeningStrength <= 0.0f &&
		!(gvk.neoEnabled && gvk.firstPersonActive && gvk.neoDropletRain > 0.0f);
	frame.directToSwapchain = 0;
	frame.directFramebuffer = VK_NULL_HANDLE;
	if(directCandidate){
		for(uint32 i = 0; i < frame.numDirectFramebuffers; i++){
			if(frame.directColourViews[i] == colourView &&
			   (!gvk.fragmentDensityMapEnabled || frame.directFdmViews[i] == foveationView)){
				frame.directFramebuffer = frame.directFramebuffers[i];
				break;
			}
		}
		if(frame.directFramebuffer == VK_NULL_HANDLE &&
		   frame.numDirectFramebuffers < MAX_FRAMEBUFFERS_PER_CONTEXT &&
		   (!gvk.fragmentDensityMapEnabled || foveationView != VK_NULL_HANDLE)){
			const bool32 hasVrsAtt = !gvk.fragmentDensityMapEnabled &&
				gvk.fragmentShadingRateEnabled && gvk.vrsView != VK_NULL_HANDLE;
			const VkImageView rateAtt = gvk.fragmentDensityMapEnabled ? foveationView : gvk.vrsView;
			VkImageView directAttachments[4] = {};
			uint32 directAttCount = 0;
			if(directMultisampled){
				directAttachments[directAttCount++] = frame.sceneMsaaView;
				directAttachments[directAttCount++] = frame.depthView;
				directAttachments[directAttCount++] = colourView;
			}else{
				directAttachments[directAttCount++] = colourView;
				directAttachments[directAttCount++] = frame.depthView;
			}
			if(gvk.fragmentDensityMapEnabled || hasVrsAtt)
				directAttachments[directAttCount++] = rateAtt;
			VkFramebufferCreateInfo directFbInfo = {};
			directFbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
			directFbInfo.renderPass = gvk.renderPass;
			directFbInfo.attachmentCount = directAttCount;
			directFbInfo.pAttachments = directAttachments;
			directFbInfo.width = gvk.width;
			directFbInfo.height = gvk.height;
			directFbInfo.layers = 1;
			VkFramebuffer directFb = VK_NULL_HANDLE;
			if(vkCreateFramebuffer(gvk.device, &directFbInfo, nil, &directFb) == VK_SUCCESS){
				const uint32 slot = frame.numDirectFramebuffers++;
				frame.directColourViews[slot] = colourView;
				frame.directFdmViews[slot] = foveationView;
				frame.directFramebuffers[slot] = directFb;
				frame.directFramebuffer = directFb;
			}
		}
	}

	vkResetCommandBuffer(gvk.frameCommands, 0);

	VkCommandBufferBeginInfo beginInfo = {};
	beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
	beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	vkBeginCommandBuffer(gvk.frameCommands, &beginInfo);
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
	uint32 activeOutW = gvk.width, activeOutH = gvk.height;
	getDynamicRenderExtent(&activeOutW, &activeOutH);
	const uint32 activeSceneW = (gvk.sceneWidth == gvk.width) ? activeOutW : gvk.sceneWidth;
	const uint32 activeSceneH = (gvk.sceneHeight == gvk.height) ? activeOutH : gvk.sceneHeight;
	scene->lightCount[2] = (float32)activeSceneW;
	scene->lightCount[3] = (float32)activeSceneH;
	gvk.postFxConstants.mode[2] = activeSceneW;
	gvk.postFxConstants.mode[3] = activeSceneH;
	gvk.postFxConstants.upscale[0] = activeOutW;
	gvk.postFxConstants.upscale[1] = activeOutH;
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
	scene->waterParams2[3] = gvk.wetRoadStrength;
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
	// Prepare frame N's sun shadow cascade matrices before SceneData upload.
	// Casters captured during frame N are rendered into frame.shadowCommandBuffer
	// right before vkQueueSubmit and executed ahead of frameCommands (0-frame lag).
	refreshScenePointLights();
	refreshSceneReprojection();
	prepareSunShadowSceneData(scene->waterSun, gvk.headPosition, scene);
	{
		bool32 prevDepthValid = 0;
		const uint32 prevIdx = (frameIndex + NUM_FRAME_CONTEXTS - 1) % NUM_FRAME_CONTEXTS;
		(void)getPreviousHalfDepthView(prevIdx, &prevDepthValid);
		scene->ssrDepthParams[0] = (reflectionHistoryValid && prevDepthValid) ? 1.0f : 0.0f;
		scene->ssrDepthParams[1] = 0.1f;
		scene->ssrDepthParams[2] = 10000.0f;
		scene->ssrDepthParams[3] = 0.0f;
	}
	uploadSceneData();

	// The wrist panels render into their own targets here, while the frame is
	// recording but no pass is open yet. It cannot be done later: the frame
	// opens exactly one pass and runs every game draw inside it.
	if(measure) sectionStarted = frameBeginNowMs();
	beginAuxiliaryFrame();
	if(measure) gFrameBeginStats.wristMs = (float32)(frameBeginNowMs()-sectionStarted);

	frame.directToSwapchain =
		(frame.directFramebuffer != VK_NULL_HANDLE && !isScopeCaptureActive()) ? 1 : 0;
	if(frame.directToSwapchain){
		// Ensure the OpenXR swapchain target is in COLOR_ATTACHMENT_OPTIMAL
		// matching gvk.renderPass::initialLayout (loadOp=CLEAR discards contents).
		VkImageMemoryBarrier swapBarrier = {};
		swapBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		swapBarrier.srcAccessMask = 0;
		swapBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		swapBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		swapBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		swapBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		swapBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		swapBarrier.image = colourImage;
		swapBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		swapBarrier.subresourceRange.levelCount = 1;
		swapBarrier.subresourceRange.layerCount = gvk.viewCount;
		vkCmdPipelineBarrier(gvk.frameCommands,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
			0, 0, nil, 0, nil, 1, &swapBarrier);
	}else{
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
	}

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

	updateVrsImageIfDirty(gvk.frameCommands);
	prepareVisibilityMaskForFrame();

	const bool32 hizPassAvailable =
		gvk.sgsrMode != SGSR_OFF || gvk.hizDepthStorePass != VK_NULL_HANDLE;
	const bool32 wantHiz =
		gvk.hizPipeline != VK_NULL_HANDLE && hizPassAvailable &&
		shouldRecordGpuWorldOcclusion() && gvk.firstPersonActive;

	const bool32 wantHalfDepth = wantPcvrHalfDepthPass();
	VkRenderPassBeginInfo passInfo = {};
	passInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	passInfo.renderPass = gvk.renderPass;
	passInfo.framebuffer = frame.directToSwapchain ?
		frame.directFramebuffer : frame.sceneFramebuffer;
	frame.depthStoredForRead = 0;
	frame.depthPostPassLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	if(isScopeCaptureActive()){
		passInfo.renderPass = gScopeStorePass;
		frame.depthStoredForRead = gvk.depthSampledActive ? 1 : 0;
		frame.depthPostPassLayout = gvk.sgsrMode != SGSR_OFF ?
			VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL :
			VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
	}else if(gvk.sgsrMode == SGSR_OFF && gvk.hizDepthStorePass != VK_NULL_HANDLE &&
	        (wantHiz || spaceWarpActive || depthLayerActive || wantHalfDepth)){
		passInfo.renderPass = gvk.hizDepthStorePass;
		frame.hizRecorded = wantHiz ? 1 : 0;
		frame.depthStoredForRead = gvk.depthSampledActive ? 1 : 0;
		frame.depthPostPassLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	}else if(gvk.sgsrMode != SGSR_OFF){
		frame.hizRecorded = wantHiz ? 1 : 0;
		frame.depthStoredForRead = gvk.depthSampledActive ? 1 : 0;
		frame.depthPostPassLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	}
	passInfo.renderArea.extent.width = activeSceneW;
	passInfo.renderArea.extent.height = activeSceneH;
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
		bool32 prevDepthValid = 0;
		VkImageView prevHalfDepth = getPreviousHalfDepthView(previousIndex, &prevDepthValid);
		bindEnvironmentDescriptor(gvk.frameCommands, reflectionSource,
		                          (reflectionHistoryValid && prevDepthValid) ? prevHalfDepth : VK_NULL_HANDLE);
	}

	VkViewport viewport = {};
	viewport.width = (float32)activeSceneW;
	viewport.height = (float32)activeSceneH;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent.width = activeSceneW;
	scissor.extent.height = activeSceneH;
	flushStaticInstances();
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &viewport);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &scissor);

	// Stamp OpenXR hidden-area visibility mask at depth=0.0 before sky/world
	// draws so hardware early-Z rejects invisible peripheral lens fragments.
	drawVisibilityMask(gvk.frameCommands);

	// Paint the 360-degree VR horizon sky dome gradient behind all world
	// geometry (depth write off) so clouds, particles and transparents blend
	// naturally over a seamless zenith-to-horizon sky instead of a flat clear.
	if(gvk.skyPipeline != VK_NULL_HANDLE && gvk.firstPersonActive &&
	   DebugVisualization::Show(DebugVisualization::Sky) &&
	   !DebugVisualization::IsOverdraw()){
		vkCmdBindPipeline(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                  gvk.skyPipeline);
		vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                        gvk.skyPipelineLayout, 0, 1, &sceneSet, 0, nil);
		vkCmdDraw(gvk.frameCommands, 3, 1, 0, 0);
		// Restore main pipeline layout's Set 0 + Set 3 bindings.
		vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
		                        getPipelineLayout(), 0, 1, &sceneSet, 0, nil);
		rebindEnvironmentDescriptor(gvk.frameCommands);
		invalidateCommandBindCache();
	}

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
	if(frame.directToSwapchain &&
	   gvk.localPostFxMulPipeline != VK_NULL_HANDLE &&
	   gvk.localPostFxAddPipeline != VK_NULL_HANDLE){
		const LocalPostFxParams localFx = computeLocalPostFxParams(
			gvk.postFxConstants.mode[0], gvk.postFxConstants.blurColour,
			gvk.postFxConstants.screenFade, gvk.comfortVignette,
			gvk.firstPersonActive != 0, DebugVisualization::MeshDebug());
		if(localFx.needMul || localFx.needAdd){
			VkViewport localVp = {};
			localVp.width = (float32)gvk.sceneWidth;
			localVp.height = (float32)gvk.sceneHeight;
			localVp.maxDepth = 1.0f;
			VkRect2D localSc = {};
			localSc.extent.width = gvk.sceneWidth;
			localSc.extent.height = gvk.sceneHeight;
			vkCmdSetViewport(gvk.frameCommands, 0, 1, &localVp);
			vkCmdSetScissor(gvk.frameCommands, 0, 1, &localSc);
			struct LocalPostFxPush {
				float32 colour[4];
				float32 sizeInv[4];
			};
			LocalPostFxPush push = {};
			push.sizeInv[0] = gvk.sceneWidth > 0 ? 1.0f / (float32)gvk.sceneWidth : 0.0f;
			push.sizeInv[1] = gvk.sceneHeight > 0 ? 1.0f / (float32)gvk.sceneHeight : 0.0f;
			if(localFx.needMul){
				push.colour[0] = localFx.mulRgb[0];
				push.colour[1] = localFx.mulRgb[1];
				push.colour[2] = localFx.mulRgb[2];
				push.colour[3] = localFx.vignetteStrength;
				vkCmdBindPipeline(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
				                  gvk.localPostFxMulPipeline);
				vkCmdPushConstants(gvk.frameCommands, gvk.localPostFxPipelineLayout,
				                   VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
				countGpuProfileDraw(3, 3, 0);
				vkCmdDraw(gvk.frameCommands, 3, 1, 0, 0);
			}
			if(localFx.needAdd){
				push.colour[0] = localFx.addRgb[0];
				push.colour[1] = localFx.addRgb[1];
				push.colour[2] = localFx.addRgb[2];
				push.colour[3] = 0.0f;
				vkCmdBindPipeline(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
				                  gvk.localPostFxAddPipeline);
				vkCmdPushConstants(gvk.frameCommands, gvk.localPostFxPipelineLayout,
				                   VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
				countGpuProfileDraw(3, 3, 0);
				vkCmdDraw(gvk.frameCommands, 3, 1, 0, 0);
			}
		}
	}
	VK_CHECKPOINT("vk/endFrame/sceneEnd");
	invalidateCommandBindCache();
	vkCmdEndRenderPass(gvk.frameCommands);
	endGpuProfilePass(GpuPassProfile::Scene);
	if(frame.hizRecorded && frame.depthStoredForRead && gvk.hizPipeline != VK_NULL_HANDLE &&
	   frame.hizDescriptor != VK_NULL_HANDLE){
		VK_CHECKPOINT("vk/endFrame/hiz");
		VkImageMemoryBarrier hizDepthBarrier = {};
		hizDepthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
		hizDepthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
		hizDepthBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		hizDepthBarrier.oldLayout = frame.depthPostPassLayout;
		hizDepthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		hizDepthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		hizDepthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		hizDepthBarrier.image = frame.depthImage;
		hizDepthBarrier.subresourceRange.aspectMask = depthFormatAspectMask(gvk.depthFormat);
		hizDepthBarrier.subresourceRange.levelCount = 1;
		hizDepthBarrier.subresourceRange.layerCount = gvk.viewCount;
		vkCmdPipelineBarrier(gvk.frameCommands,
		                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
		                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
		                     VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		                     0, 0, nil, 0, nil, 1, &hizDepthBarrier);
		frame.depthPostPassLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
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
	VK_CHECKPOINT("vk/endFrame/aux");
	beginGpuProfilePass(GpuPassProfile::Postprocess);
	beginGpuProfilePass(GpuPassProfile::Scope);
	renderAuxiliaryPasses();
	endGpuProfilePass(GpuPassProfile::Scope);
	// Pose Late-Latching: re-query OpenXR HMD pose right before post-pass/submit
	// and patch the persistently mapped SceneData UBO so GPU draws (world, skin,
	// skybox, Im2D) render against the freshest predicted pose (0 CPU-frame lag).
	if(gLateLatchCallback != nil && gvk.firstPersonActive &&
	   gvk.sgsrMode == SGSR_OFF && !gvk.wristPanelOffscreen){
		float32 latchedVp[2][16], latchedIm2d[16], latchedHead[3];
		if(gLateLatchCallback(latchedVp, latchedIm2d, latchedHead)){
			SceneData *scene = getSceneData();
			memcpy(scene->viewProj, latchedVp, sizeof(latchedVp));
			memcpy(gvk.stereoViewProjection, latchedVp, sizeof(latchedVp));
			memcpy(gvk.stereoViewProjectionUnjittered, latchedVp, sizeof(latchedVp));
			memcpy(scene->im2dTransform, latchedIm2d, sizeof(latchedIm2d));
			scene->im2dParams[1] = latchedHead[0];
			scene->im2dParams[2] = latchedHead[1];
			scene->im2dParams[3] = latchedHead[2];
			uploadSceneData();
		}
	}

	VK_CHECKPOINT("vk/endFrame/spacewarp");
	recordSpaceWarpPass(frame);
	VK_CHECKPOINT("vk/endFrame/depthLayer");
	recordDepthLayerPass(frame);

	// PCVR Visual Tier: resolve half-res R32_SFLOAT depth (powers GTAO + next-frame SSR).
	// Only run when beginFrame() actually stored readable depth (guards the first-person
	// loading transition frame where firstPersonActive flips mid-frame inside Step()).
	bool32 gtaoReady = 0;
	if(frame.depthStoredForRead && wantPcvrHalfDepthPass() && frame.depthView != VK_NULL_HANDLE){
		VK_CHECKPOINT("vk/endFrame/halfDepth");
		uint32 activeOutW = gvk.width, activeOutH = gvk.height;
		getDynamicRenderExtent(&activeOutW, &activeOutH);
		const uint32 activeSceneW = (gvk.sceneWidth == gvk.width) ? activeOutW : gvk.sceneWidth;
		const uint32 activeSceneH = (gvk.sceneHeight == gvk.height) ? activeOutH : gvk.sceneHeight;
		if(!wasSpaceWarpRecorded() && !wasDepthLayerRecorded() && !frame.hizRecorded){
			VkImageMemoryBarrier db = {};
			db.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			db.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
			db.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			db.oldLayout = frame.depthPostPassLayout;
			db.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
			db.srcQueueFamilyIndex = db.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			db.image = frame.depthImage;
			db.subresourceRange = { depthFormatAspectMask(gvk.depthFormat), 0, 1, 0, gvk.viewCount };
			vkCmdPipelineBarrier(gvk.frameCommands,
			                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
			                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
			                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
			                     0, 0, nil, 0, nil, 1, &db);
			frame.depthPostPassLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		}
		if(recordHalfDepthResolve(gvk.frameCommands, gvk.activeFrame, frame.depthView,
		                          gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT ? 1 : 0,
		                          activeSceneW, activeSceneH) &&
		   isGtaoActive()){
			VK_CHECKPOINT("vk/endFrame/gtao");
			float32 tanLrtb[2][4];
			getVisibilityMaskFovTangents(tanLrtb);
			gtaoReady = recordGtaoPasses(gvk.frameCommands, gvk.activeFrame, tanLrtb);
		}
	}

	VK_CHECKPOINT("vk/endFrame/motion");
	prepareMotionUniform(frame);
	if(gvk.sgsrMode != SGSR_OFF){
		VK_CHECKPOINT("vk/endFrame/sgsr");
		// SpaceWarp and DepthLayer passes already transition depth (and motion
		// for SpaceWarp) from attachment write to FRAGMENT_SHADER read.
		const bool32 depthBarrierIssued =
			wasSpaceWarpRecorded() || wasDepthLayerRecorded();
		const bool32 motionBarrierIssued =
			wasSpaceWarpRecorded() && frame.motionView != VK_NULL_HANDLE;
		VkImageMemoryBarrier barriers[2] = {};
		uint32 barrierCount = 0;
		VkPipelineStageFlags srcStages = 0;
		if(!depthBarrierIssued){
			VkImageMemoryBarrier &depthBarrier = barriers[barrierCount++];
			depthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
			depthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
			depthBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
			depthBarrier.oldLayout = frame.depthPostPassLayout;
			depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
			depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			depthBarrier.image = frame.depthImage;
			depthBarrier.subresourceRange.aspectMask = depthFormatAspectMask(gvk.depthFormat);
			depthBarrier.subresourceRange.levelCount = 1;
			depthBarrier.subresourceRange.layerCount = gvk.viewCount;
			srcStages |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
			             VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
			frame.depthPostPassLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		}
		if(!motionBarrierIssued){
			VkImageMemoryBarrier &motionBarrier = barriers[barrierCount++];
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
			srcStages |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		}
		if(barrierCount > 0){
			vkCmdPipelineBarrier(gvk.frameCommands,
			                     srcStages,
			                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
			                     0, 0, nil, 0, nil, barrierCount, barriers);
		}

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
	gvk.lastFrameHadScreenFade = gvk.postFxConstants.screenFade[3] > 0.0f ? 1 : 0;
	if(!frame.directToSwapchain){
	VK_CHECKPOINT("vk/endFrame/reflection");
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

	uint32 activeOutW = gvk.width, activeOutH = gvk.height;
	getDynamicRenderExtent(&activeOutW, &activeOutH);
	const uint32 activeSceneW = (gvk.sceneWidth == gvk.width) ? activeOutW : gvk.sceneWidth;
	const uint32 activeSceneH = (gvk.sceneHeight == gvk.height) ? activeOutH : gvk.sceneHeight;

	// PCVR 5-mip Dual-Filter Kawase HDR Bloom Pyramid (first-person world only; never menus/theater).
	bool32 bloomPyramidReady = 0;
#if !defined(__ANDROID__)
	if(gvk.hdrBloomActive && gvk.firstPersonActive){
		VK_CHECKPOINT("vk/endFrame/bloom");
		bloomPyramidReady = recordBloomPyramid(
			gvk.frameCommands, gvk.activeFrame, frame.sceneColourView,
			activeSceneW, activeSceneH);
	}
#endif
	VK_CHECKPOINT("vk/endFrame/postFx");
	// Patch comfortParams[1..3] (PDA underlay alpha hole / Kawase bloom active / GTAO weight) and update bindings 6..7.
	if(frame.motionMapped != nil){
		MotionUniformData *md = static_cast<MotionUniformData *>(frame.motionMapped);
		md->comfortParams[1] = (gvk.pdaUnderlayActive && gvk.firstPersonActive) ? 1.0f : 0.0f;
		md->comfortParams[2] = bloomPyramidReady ? 1.0f : 0.0f;
		md->comfortParams[3] = gtaoReady ? 0.52f : 0.0f;
	}
	{
		VkImageView wantBloom = bloomPyramidReady ? getActiveBloomView() : getBloomFallbackView();
		VkImageView wantGtao  = gtaoReady ? getActiveGtaoView() : getGtaoFallbackView();
		VkDescriptorImageInfo imgs[2] = {};
		VkWriteDescriptorSet writes[2] = {};
		uint32 wc = 0;
		if(wantBloom != VK_NULL_HANDLE && frame.boundBloomView != wantBloom){
			imgs[wc] = { gvk.postFxSampler, wantBloom, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
			writes[wc].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			writes[wc].dstSet = frame.postFxDescriptor;
			writes[wc].dstBinding = 6;
			writes[wc].descriptorCount = 1;
			writes[wc].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			writes[wc].pImageInfo = &imgs[wc];
			frame.boundBloomView = wantBloom;
			++wc;
		}
		if(wantGtao != VK_NULL_HANDLE && frame.boundGtaoView != wantGtao){
			imgs[wc] = { gvk.postFxSampler, wantGtao, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
			writes[wc].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
			writes[wc].dstSet = frame.postFxDescriptor;
			writes[wc].dstBinding = 7;
			writes[wc].descriptorCount = 1;
			writes[wc].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			writes[wc].pImageInfo = &imgs[wc];
			frame.boundGtaoView = wantGtao;
			++wc;
		}
		if(wc > 0)
			vkUpdateDescriptorSets(gvk.device, wc, writes, 0, nil);
	}

	VkRenderPassBeginInfo postPass = {};
	postPass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	postPass.renderPass = gvk.postFxRenderPass;
	postPass.framebuffer = frame.framebuffer;
	postPass.renderArea.extent.width = activeOutW;
	postPass.renderArea.extent.height = activeOutH;
	vkCmdBeginRenderPass(gvk.frameCommands, &postPass,
	                     VK_SUBPASS_CONTENTS_INLINE);

	// Resolve the sampled scene into the OpenXR swapchain. This always runs:
	// mode 0 is a byte-for-byte colour pass-through, while mode 1 applies the
	// Vice City colour filter. FXAA is selected with a push-constant flag, so
	// toggling it never rebuilds a graphics pipeline.
	VkViewport viewport = {};
	viewport.width = (float32)activeOutW;
	viewport.height = (float32)activeOutH;
	viewport.maxDepth = 1.0f;
	VkRect2D scissor = {};
	scissor.extent.width = activeOutW;
	scissor.extent.height = activeOutH;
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
	}else{
		frame.reflectionHistoryValid = 0;
	}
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
	VK_CHECKPOINT("vk/endFrame/shadow");
	closeActiveUploadCommand(gvk.activeFrame);
	std::vector<VkCommandBuffer> &uploads =
		frameUploadCommands[gvk.activeFrame];
	const bool32 hasShadowCmd =
		recordSunShadowCommandBuffer(frame.shadowCommandBuffer);
	if(hasShadowCmd)
		uploads.push_back(frame.shadowCommandBuffer);
	uploads.push_back(gvk.frameCommands);
	VK_CHECKPOINT("vk/endFrame/submit");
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
	// and shadow command buffers belong to FrameContext and reset on slot reuse.
	uploads.pop_back();
	if(hasShadowCmd)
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
		cancelPdaCameraCaptureInFlight();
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
	markPdaCameraCullProjDirty();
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

void setSharpeningStrength(float32 strength)
{
	if(strength < 0.0f) strength = 0.0f;
	if(strength > 1.0f) strength = 1.0f;
	gvk.sharpeningStrength = strength;
}

float32 getSharpeningStrength(void)
{
	return gvk.sharpeningStrength;
}

void
setNeoEffects(TexDictionary *textures, const float32 values[22], bool32 enabled)
{
	if(textures != gvk.neoTextures){
		invalidateNeoTextureCache();
		gvk.neoCarReflectionMask = nil;
		gvk.neoDropMask = nil;
		if(textures){
			Texture *maskTex = textures->find("carreflectionmask");
			if(maskTex && maskTex->raster)
				gvk.neoCarReflectionMask = maskTex->raster;
			Texture *dropTex = textures->find("dropmask");
			if(dropTex && dropTex->raster)
				gvk.neoDropMask = dropTex->raster;
		}
	}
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
setWetRoadStrength(float32 strength)
{
	if(strength < 0.0f) strength = 0.0f;
	if(strength > 1.0f) strength = 1.0f;
	gvk.wetRoadStrength = strength;
	if(strength > 0.001f)
		ensureWaterNormalTexture();
}

float32
getWetRoadStrength(void)
{
	return gvk.wetRoadStrength;
}

bool32
setWetRoadDraw(bool32 active)
{
	const bool32 prev = gvk.wetRoadDraw;
	gvk.wetRoadDraw = active ? 1 : 0;
	return prev;
}

void
setHdrBloomEnabled(bool32 enabled)
{
	gvk.hdrBloomEnabled = enabled ? 1 : 0;
}

bool32
getHdrBloomEnabled(void)
{
	return gvk.hdrBloomEnabled;
}

void
setPdaUnderlayActive(bool32 active)
{
	gvk.pdaUnderlayActive = active ? 1 : 0;
}

void
setSunShadowsEnabled(bool32 enabled)
{
	gvk.sunShadowsEnabled = enabled ? 1 : 0;
}

bool32
getSunShadowsEnabled(void)
{
	return gvk.sunShadowsEnabled;
}

void
setSunBuildingShadowsEnabled(bool32 enabled)
{
	gvk.sunBuildingShadowsEnabled = enabled ? 1 : 0;
}

bool32
getSunBuildingShadowsEnabled(void)
{
	return gvk.sunBuildingShadowsEnabled;
}

bool32
setSunShadowOnlyPass(bool32 enabled)
{
	const bool32 prev = gvk.sunShadowOnlyPass;
	gvk.sunShadowOnlyPass = enabled ? 1 : 0;
	return prev;
}

bool32
isSunShadowOnlyPass(void)
{
	return gvk.sunShadowOnlyPass;
}

float32
getSunShadowActiveRange(void)
{
	return getSunShadowFrameRange();
}

void
setDepthSamplingRequested(bool32 requested)
{
	gvk.depthSamplingRequested = requested ? 1 : 0;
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
	if(gvk.pointLightCount == 0 && !gvk.modernWater && !gvk.sunShadowsEnabled)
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
static float32 gSavedFirstPersonHeightLatch;
static bool32 gSavedFirstPersonHeightLatchValid;

void
setFirstPersonHeightLocked(bool32 locked)
{
	if(locked){
		if(!gFirstPersonHeightLocked){
			gSavedFirstPersonHeightLatch = gvk.fpLatchedHeadPos[1];
			gSavedFirstPersonHeightLatchValid = 1;
		}
		gvk.fpLatchedHeadPos[1] = gvk.headPosition[1];
	}else if(gFirstPersonHeightLocked){
		if(gSavedFirstPersonHeightLatchValid &&
		   fabsf(gvk.headPosition[1] - gSavedFirstPersonHeightLatch) <= 1.5f){
			gvk.fpLatchedHeadPos[1] = gSavedFirstPersonHeightLatch;
		}else{
			gvk.fpLatchedHeadPos[1] = gvk.headPosition[1];
		}
		gSavedFirstPersonHeightLatchValid = 0;
	}
	gFirstPersonHeightLocked = locked;
}

void
setFirstPersonPositionLocked(bool32 locked)
{
	// Capture the final downed/train sample when releasing the lock too, so
	// movement during the lock cannot reappear as a roomscale jump on recovery.
	if(locked || gFirstPersonPositionLocked){
		memcpy(gvk.fpLatchedHeadPos, gvk.headPosition, sizeof(gvk.fpLatchedHeadPos));
		gSavedFirstPersonHeightLatchValid = 0;
	}
	gFirstPersonPositionLocked = locked;
}

void
setHeadPose(const float32 position[3], float32 yaw, const float32 quat[4])
{
	memcpy(gvk.headPosition, position, sizeof(gvk.headPosition));
	gvk.headPoseValid = 1;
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
getHeadPosePosition(float32 position[3])
{
	if(!gvk.headPoseValid || position == nil)
		return 0;
	memcpy(position, gvk.headPosition, sizeof(gvk.headPosition));
	return 1;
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
		invalidateSpaceWarpHistory();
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
		invalidateSpaceWarpHistory();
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
setComfortVignette(float32 strength)
{
	gvk.comfortVignette = strength < 0.0f ? 0.0f : (strength > 1.0f ? 1.0f : strength);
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
		SceneData *scene = getSceneData();
		refreshSunShadowSceneData(scene->waterSun, gvk.headPosition, scene);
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
		gvk.transferQueue = params->transferQueue ? params->transferQueue : params->queue;
		gvk.transferQueueFamilyIndex = params->hasDedicatedTransferQueue
			? params->transferQueueFamilyIndex : params->queueFamilyIndex;
		gvk.hasDedicatedTransferQueue = params->hasDedicatedTransferQueue ? 1 : 0;
#if !defined(__ANDROID__)
		gvk.gtaoEnabled = 1;
#else
		gvk.gtaoEnabled = 0;
#endif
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
		gvk.fragmentShadingRateEnabled =
			(!gvk.fragmentDensityMapEnabled &&
			 params->fragmentShadingRateEnabled != 0) ? 1 : 0;
		gvk.vrsLayered = params->vrsLayered != 0 ? 1 : 0;
		gvk.vrsTexelWidth = params->vrsTexelWidth ? params->vrsTexelWidth : 16u;
		gvk.vrsTexelHeight = params->vrsTexelHeight ? params->vrsTexelHeight : 16u;
		gvk.bindlessTexturesEnabled = params->bindlessTexturesEnabled != 0 ? 1 : 0;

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

		gvk.sceneColourFormat = gvk.colourFormat;
		gvk.hdrBloomActive = 0;
		if(gvk.hdrBloomEnabled){
			VkFormatProperties hdrProps = {};
			vkGetPhysicalDeviceFormatProperties(gvk.physicalDevice,
				VK_FORMAT_R16G16B16A16_SFLOAT, &hdrProps);
			const VkFormatFeatureFlags hdrReq =
				VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
				VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
				VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
			if((hdrProps.optimalTilingFeatures & hdrReq) == hdrReq){
				gvk.sceneColourFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
				gvk.hdrBloomActive = 1;
				VKLOG("PCVR HDR scene target enabled (R16G16B16A16_SFLOAT + ACES bloom)");
			}
		}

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
		VkCommandBuffer shadowBuffers[NUM_FRAME_CONTEXTS] = {};
		if(vkAllocateCommandBuffers(gvk.device, &commandInfo,
		                            shadowBuffers) != VK_SUCCESS)
			return 0;
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
			gvk.frames[i].commandBuffer = commandBuffers[i];
			gvk.frames[i].shadowCommandBuffer = shadowBuffers[i];
		}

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
		initVrsResources();
		if(!createRenderPass() || !createFullDensityFdm())
			return 0;
		createHizCompute();
		for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
			if(!createSceneFramebuffer(gvk.frames[i])){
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
		if(!initPostFxTier())
			return 0;
		if(!createPostFxResources())
			return 0;

		resetRenderState();
		// The pipeline cache builds against gvk.renderPass, so it can only be
		// created once the render pass exists.
		if(!stateInit())
			return 0;
		(void)createSkyPipeline();
		(void)createLocalPostFxPipelines();
		(void)initVisibilityMaskPipeline();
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
			// Destroy auxiliary targets before flushing retired queues and
			// tearing down state so panel/mirror rasters release their
			// descriptor sets and retired Vulkan images cleanly.
			destroyAuxiliaryResources();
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
				for(uint32 i = 0; i < frame.numDirectFramebuffers; i++)
					if(frame.directFramebuffers[i])
						vkDestroyFramebuffer(
							gvk.device, frame.directFramebuffers[i], nil);
				if(frame.sgsrConvertFramebuffer)
					vkDestroyFramebuffer(
						gvk.device, frame.sgsrConvertFramebuffer, nil);
			}
			if(gvk.sgsrConvertPipeline)
				vkDestroyPipeline(gvk.device, gvk.sgsrConvertPipeline, nil);
			if(gvk.sgsrConvertPipelineLayout)
				vkDestroyPipelineLayout(gvk.device,
				                        gvk.sgsrConvertPipelineLayout, nil);
			if(gvk.skyPipeline)
				vkDestroyPipeline(gvk.device, gvk.skyPipeline, nil);
			if(gvk.skyPipelineLayout)
				vkDestroyPipelineLayout(gvk.device, gvk.skyPipelineLayout, nil);
			if(gvk.localPostFxMulPipeline)
				vkDestroyPipeline(gvk.device, gvk.localPostFxMulPipeline, nil);
			if(gvk.localPostFxAddPipeline)
				vkDestroyPipeline(gvk.device, gvk.localPostFxAddPipeline, nil);
			if(gvk.localPostFxPipelineLayout)
				vkDestroyPipelineLayout(gvk.device, gvk.localPostFxPipelineLayout, nil);
			if(gvk.sgsrConvertDescriptorPool)
				vkDestroyDescriptorPool(gvk.device,
				                        gvk.sgsrConvertDescriptorPool, nil);
			if(gvk.sgsrConvertDescriptorLayout)
				vkDestroyDescriptorSetLayout(gvk.device,
				                              gvk.sgsrConvertDescriptorLayout, nil);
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
			if(gvk.postFxRenderPass) vkDestroyRenderPass(gvk.device, gvk.postFxRenderPass, nil);
			if(gvk.sgsrConvertRenderPass)
				vkDestroyRenderPass(gvk.device, gvk.sgsrConvertRenderPass, nil);
			if(gvk.renderPass) vkDestroyRenderPass(gvk.device, gvk.renderPass, nil);
			if(gvk.monoRenderPass) vkDestroyRenderPass(gvk.device, gvk.monoRenderPass, nil);
			gvk.monoRenderPass = VK_NULL_HANDLE;
			if(gvk.hizDepthStorePass) vkDestroyRenderPass(gvk.device, gvk.hizDepthStorePass, nil);
			gvk.hizDepthStorePass = VK_NULL_HANDLE;
			if(gScopeStorePass) vkDestroyRenderPass(gvk.device, gScopeStorePass, nil);
			if(gScopeLoadPass) vkDestroyRenderPass(gvk.device, gScopeLoadPass, nil);
			gScopeStorePass = gScopeLoadPass = VK_NULL_HANDLE;
			shutdownAutoLodWorkers();
			destroyPostFxTier();
			destroyFullDensityFdm();
			destroyHizCompute();
			destroySpaceWarpResources();
			shutdownVisibilityMaskResources();
			shutdownVrsResources();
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
			shutdownMemorySubAllocator();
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
