#include <stdio.h>
#include <string.h>
#include <math.h>

#include "../rwbase.h"
#include "../rwerror.h"
#include "../rwplg.h"
#include "../rwrender.h"
#include "../rwpipeline.h"
#include "../rwobjects.h"
#include "../rwengine.h"
#include "rwvk.h"
#include "rwvkimpl.h"
#include "vkdevice_internal.h"

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

static const uint32_t kPostFxVertSpv[] =
#include "rw_postfx_vert.h"
;
static const uint32_t kSpaceWarpFragSpv[] =
#include "rw_spacewarp_frag.h"
;
static const uint32_t kSpaceWarpMsaaFragSpv[] =
#include "rw_spacewarp_msaa_frag.h"
;
static const uint32_t kDepthCopyFragSpv[] =
#include "rw_depthcopy_frag.h"
;
static const uint32_t kDepthCopyMsaaFragSpv[] =
#include "rw_depthcopy_msaa_frag.h"
;

namespace rw {
namespace vulkan {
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
static bool32 gSpaceWarpRecordedThisFrame = 0;
static bool32 gSpaceWarpHistoryUsedThisFrame = 0;
static float32 gSpaceWarpPrevWorldClip[2][16] = {};
static float32 gSpaceWarpPrevPlayClip[2][16] = {};
static float32 gSpaceWarpPrevWorldToPlay[16] = {};
static float32 gSpaceWarpPrevHeadWorld[3] = {};
static float32 gSpaceWarpAppDeltaPos[3] = { 0.0f, 0.0f, 0.0f };
static float32 gSpaceWarpAppDeltaQuat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

static VkRenderPass gSpaceWarpRenderPass = VK_NULL_HANDLE;
static VkFormat gSpaceWarpRenderPassDepthFormat = VK_FORMAT_UNDEFINED;
static VkSampleCountFlagBits gSpaceWarpPipelineSamples = VK_SAMPLE_COUNT_1_BIT;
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

// Depth-only submission pass for XR_KHR_composition_layer_depth (when AppSW is off).
static VkImageView gDepthLayerPendingView = VK_NULL_HANDLE;
static uint32 gDepthLayerPendingWidth = 0;
static uint32 gDepthLayerPendingHeight = 0;
static VkFormat gDepthLayerPendingFormat = VK_FORMAT_UNDEFINED;
static bool32 gDepthLayerFrameActive = 0;
static bool32 gDepthLayerRecordedThisFrame = 0;
static VkRenderPass gDepthLayerRenderPass = VK_NULL_HANDLE;
static VkFormat gDepthLayerRenderPassFormat = VK_FORMAT_UNDEFINED;
static VkSampleCountFlagBits gDepthLayerPipelineSamples = VK_SAMPLE_COUNT_1_BIT;
static VkDescriptorSetLayout gDepthLayerDescLayout = VK_NULL_HANDLE;
static VkDescriptorPool gDepthLayerDescPool = VK_NULL_HANDLE;
static VkPipelineLayout gDepthLayerPipeLayout = VK_NULL_HANDLE;
static VkPipeline gDepthLayerPipeline = VK_NULL_HANDLE;
static VkDescriptorSet gDepthLayerDescriptors[NUM_FRAME_CONTEXTS] = {};
struct DepthLayerFramebufferEntry {
	VkImageView depthView;
	VkFramebuffer framebuffer;
};
static DepthLayerFramebufferEntry gDepthLayerFramebuffers[kMaxSpaceWarpFramebuffers] = {};
static uint32 gDepthLayerFramebufferCount = 0;

static VkImageAspectFlags
depthBarrierAspectMask(VkFormat format)
{
	if(format == VK_FORMAT_D24_UNORM_S8_UINT ||
	   format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
	   format == VK_FORMAT_D16_UNORM_S8_UINT)
		return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
	return VK_IMAGE_ASPECT_DEPTH_BIT;
}

void
invalidateSpaceWarpHistory(void)
{
	gSpaceWarpHistoryValid = 0;
}

bool32
wasSpaceWarpRecorded(void)
{
	return gSpaceWarpRecordedThisFrame;
}

bool32
wasSpaceWarpHistoryValid(void)
{
	return gSpaceWarpHistoryUsedThisFrame;
}

void
getSpaceWarpAppDeltaPose(float32 posOut[3], float32 quatOut[4])
{
	if(posOut){
		posOut[0] = gSpaceWarpAppDeltaPos[0];
		posOut[1] = gSpaceWarpAppDeltaPos[1];
		posOut[2] = gSpaceWarpAppDeltaPos[2];
	}
	if(quatOut){
		quatOut[0] = gSpaceWarpAppDeltaQuat[0];
		quatOut[1] = gSpaceWarpAppDeltaQuat[1];
		quatOut[2] = gSpaceWarpAppDeltaQuat[2];
		quatOut[3] = gSpaceWarpAppDeltaQuat[3];
	}
}

static void
rotationMatrixToQuaternion(const float32 m[16], float32 q[4])
{
	// Column-major 3x3 rotation block: r(row, col) = m[col*4 + row].
	const float32 r00 = m[0], r01 = m[4], r02 = m[8];
	const float32 r10 = m[1], r11 = m[5], r12 = m[9];
	const float32 r20 = m[2], r21 = m[6], r22 = m[10];
	const float32 trace = r00 + r11 + r22;
	float32 x, y, z, w;
	if(trace > 0.0f){
		const float32 s = sqrtf(trace + 1.0f) * 2.0f;
		w = 0.25f * s;
		x = (r21 - r12) / s;
		y = (r02 - r20) / s;
		z = (r10 - r01) / s;
	}else if(r00 > r11 && r00 > r22){
		const float32 s = sqrtf(1.0f + r00 - r11 - r22) * 2.0f;
		w = (r21 - r12) / s;
		x = 0.25f * s;
		y = (r01 + r10) / s;
		z = (r02 + r20) / s;
	}else if(r11 > r22){
		const float32 s = sqrtf(1.0f + r11 - r00 - r22) * 2.0f;
		w = (r02 - r20) / s;
		x = (r01 + r10) / s;
		y = 0.25f * s;
		z = (r12 + r21) / s;
	}else{
		const float32 s = sqrtf(1.0f + r22 - r00 - r11) * 2.0f;
		w = (r10 - r01) / s;
		x = (r02 + r20) / s;
		y = (r12 + r21) / s;
		z = 0.25f * s;
	}
	const float32 len = sqrtf(x*x + y*y + z*z + w*w);
	if(len > 1e-6f && isfinite(len)){
		const float32 inv = (w < 0.0f ? -1.0f : 1.0f) / len;
		q[0] = x * inv; q[1] = y * inv; q[2] = z * inv; q[3] = w * inv;
	}else{
		q[0] = 0.0f; q[1] = 0.0f; q[2] = 0.0f; q[3] = 1.0f;
	}
}

bool32
wasDepthLayerRecorded(void)
{
	return gDepthLayerRecordedThisFrame;
}

void
setDepthLayerTarget(VkImageView depthView, uint32 width, uint32 height,
                    VkFormat depthFormat)
{
	gDepthLayerPendingView = depthView;
	gDepthLayerPendingWidth = width;
	gDepthLayerPendingHeight = height;
	gDepthLayerPendingFormat = depthFormat;
}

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

void
destroySpaceWarpResources(void)
{
	if(gvk.device != VK_NULL_HANDLE){
		for(uint32 i = 0; i < gSpaceWarpFramebufferCount; i++){
			if(gSpaceWarpFramebuffers[i].framebuffer)
				vkDestroyFramebuffer(gvk.device, gSpaceWarpFramebuffers[i].framebuffer, nil);
		}
		for(uint32 i = 0; i < gDepthLayerFramebufferCount; i++){
			if(gDepthLayerFramebuffers[i].framebuffer)
				vkDestroyFramebuffer(gvk.device, gDepthLayerFramebuffers[i].framebuffer, nil);
		}
		if(gDepthLayerPipeline) vkDestroyPipeline(gvk.device, gDepthLayerPipeline, nil);
		if(gDepthLayerPipeLayout) vkDestroyPipelineLayout(gvk.device, gDepthLayerPipeLayout, nil);
		if(gDepthLayerDescPool) vkDestroyDescriptorPool(gvk.device, gDepthLayerDescPool, nil);
		if(gDepthLayerDescLayout) vkDestroyDescriptorSetLayout(gvk.device, gDepthLayerDescLayout, nil);
		if(gDepthLayerRenderPass) vkDestroyRenderPass(gvk.device, gDepthLayerRenderPass, nil);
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
	gDepthLayerPendingView = VK_NULL_HANDLE;
	gDepthLayerPendingWidth = 0;
	gDepthLayerPendingHeight = 0;
	gDepthLayerPendingFormat = VK_FORMAT_UNDEFINED;
	gDepthLayerFrameActive = 0;
	gDepthLayerRecordedThisFrame = 0;
	gDepthLayerRenderPass = VK_NULL_HANDLE;
	gDepthLayerRenderPassFormat = VK_FORMAT_UNDEFINED;
	gDepthLayerPipelineSamples = VK_SAMPLE_COUNT_1_BIT;
	gDepthLayerDescLayout = VK_NULL_HANDLE;
	gDepthLayerDescPool = VK_NULL_HANDLE;
	gDepthLayerPipeLayout = VK_NULL_HANDLE;
	gDepthLayerPipeline = VK_NULL_HANDLE;
	memset(gDepthLayerDescriptors, 0, sizeof(gDepthLayerDescriptors));
	memset(gDepthLayerFramebuffers, 0, sizeof(gDepthLayerFramebuffers));
	gDepthLayerFramebufferCount = 0;
	gSpaceWarpPipeline = VK_NULL_HANDLE;
	gSpaceWarpPipelineLayout = VK_NULL_HANDLE;
	gSpaceWarpDescriptorPool = VK_NULL_HANDLE;
	gSpaceWarpDescriptorLayout = VK_NULL_HANDLE;
	gSpaceWarpRenderPass = VK_NULL_HANDLE;
	gSpaceWarpRenderPassDepthFormat = VK_FORMAT_UNDEFINED;
	gSpaceWarpPipelineSamples = VK_SAMPLE_COUNT_1_BIT;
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
	gSpaceWarpRecordedThisFrame = 0;
	gSpaceWarpHistoryUsedThisFrame = 0;
}

static bool32
ensureSpaceWarpResources(VkFormat depthFormat)
{
	if(gSpaceWarpPipeline != VK_NULL_HANDLE &&
	   gSpaceWarpRenderPassDepthFormat == depthFormat &&
	   gSpaceWarpPipelineSamples == gvk.sceneSamples)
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

	VkSubpassDependency deps[2] = {};
	deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
	deps[0].dstSubpass = 0;
	deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
	                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
	                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	deps[0].srcAccessMask = 0;
	deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
	                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	deps[1].srcSubpass = 0;
	deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
	deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
	                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
	                       VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
	deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
	                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;

	VkRenderPassCreateInfo rpInfo = {};
	rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rpInfo.pNext = gvk.viewCount > 1 ? &mvInfo : nil;
	rpInfo.attachmentCount = 2;
	rpInfo.pAttachments = attachments;
	rpInfo.subpassCount = 1;
	rpInfo.pSubpasses = &subpass;
	rpInfo.dependencyCount = 2;
	rpInfo.pDependencies = deps;
	if(vkCreateRenderPass(gvk.device, &rpInfo, nil, &gSpaceWarpRenderPass) != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}
	gSpaceWarpRenderPassDepthFormat = depthFormat;
	gSpaceWarpPipelineSamples = gvk.sceneSamples;

	VkDescriptorSetLayoutBinding bindings[3] = {};
	bindings[0].binding = 0;
	bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	bindings[0].descriptorCount = 1;
	bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	bindings[1].binding = 1;
	bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	bindings[1].descriptorCount = 1;
	bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	bindings[2].binding = 2;
	bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	bindings[2].descriptorCount = 1;
	bindings[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	VkDescriptorSetLayoutCreateInfo dslInfo = {};
	dslInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	dslInfo.bindingCount = 3;
	dslInfo.pBindings = bindings;
	if(vkCreateDescriptorSetLayout(gvk.device, &dslInfo, nil,
	                               &gSpaceWarpDescriptorLayout) != VK_SUCCESS){
		destroySpaceWarpResources();
		return 0;
	}

	VkDescriptorPoolSize poolSizes[2] = {};
	poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	poolSizes[0].descriptorCount = NUM_FRAME_CONTEXTS * 2;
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
		VkDescriptorImageInfo motionInfo = {};
		motionInfo.sampler = gvk.motionDepthSampler;
		motionInfo.imageView = gvk.frames[i].motionView != VK_NULL_HANDLE ?
			gvk.frames[i].motionView : gvk.frames[i].sceneColourView;
		motionInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		VkDescriptorBufferInfo uboInfo = {};
		uboInfo.buffer = gSpaceWarpUniformBuffers[i];
		uboInfo.range = sizeof(SpaceWarpUniformData);
		VkWriteDescriptorSet writes[3] = {};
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
		writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[2].dstSet = gSpaceWarpDescriptors[i];
		writes[2].dstBinding = 2;
		writes[2].descriptorCount = 1;
		writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[2].pImageInfo = &motionInfo;
		vkUpdateDescriptorSets(gvk.device, 3, writes, 0, nil);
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
		gvk.device, getPipelineCache(), 1, &gpInfo, nil, &gSpaceWarpPipeline);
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

void
recordSpaceWarpPass(FrameContext &frame)
{
	gSpaceWarpRecordedThisFrame = 0;
	gSpaceWarpHistoryUsedThisFrame = 0;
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
	gSpaceWarpAppDeltaPos[0] = gSpaceWarpAppDeltaPos[1] = gSpaceWarpAppDeltaPos[2] = 0.0f;
	gSpaceWarpAppDeltaQuat[0] = gSpaceWarpAppDeltaQuat[1] = gSpaceWarpAppDeltaQuat[2] = 0.0f;
	gSpaceWarpAppDeltaQuat[3] = 1.0f;
	bool32 histValid = gSpaceWarpHistoryValid && gvk.firstPersonActive;
	if(histValid){
		// Detect snap-turns (> 15 deg) or teleports (> 3.0 m/frame) using true
		// player world position (fpHeadWorld), NOT worldToPlay[12..14] which is
		// -R * fpHeadWorld and shifts by ~1.7m on a 0.1 deg rotation at 1km from origin.
		const float32 dotX =
			gvk.worldToPlay[0]*gSpaceWarpPrevWorldToPlay[0] +
			gvk.worldToPlay[1]*gSpaceWarpPrevWorldToPlay[1] +
			gvk.worldToPlay[2]*gSpaceWarpPrevWorldToPlay[2];
		const float32 dotZ =
			gvk.worldToPlay[8]*gSpaceWarpPrevWorldToPlay[8] +
			gvk.worldToPlay[9]*gSpaceWarpPrevWorldToPlay[9] +
			gvk.worldToPlay[10]*gSpaceWarpPrevWorldToPlay[10];
		const float32 dx = gvk.fpHeadWorld[0] - gSpaceWarpPrevHeadWorld[0];
		const float32 dy = gvk.fpHeadWorld[1] - gSpaceWarpPrevHeadWorld[1];
		const float32 dz = gvk.fpHeadWorld[2] - gSpaceWarpPrevHeadWorld[2];
		if(dotX < 0.965f || dotZ < 0.965f || (dx*dx + dy*dy + dz*dz) > 9.0f){
			histValid = 0;
		}else{
			// Exact rigid-body app-space locomotion delta for XR_FB_space_warp:
			// appSpaceDelta = inv(appSpace_prev) * appSpace_curr = W_prev * inv(W_curr).
			float32 invCurrWorldToPlay[16];
			float32 appDelta[16];
			if(invertMatrix4(invCurrWorldToPlay, gvk.worldToPlay)){
				multiplyMatrix(appDelta, gSpaceWarpPrevWorldToPlay, invCurrWorldToPlay);
				if(isfinite(appDelta[12]) && isfinite(appDelta[13]) && isfinite(appDelta[14])){
					gSpaceWarpAppDeltaPos[0] = appDelta[12];
					gSpaceWarpAppDeltaPos[1] = appDelta[13];
					gSpaceWarpAppDeltaPos[2] = appDelta[14];
					rotationMatrixToQuaternion(appDelta, gSpaceWarpAppDeltaQuat);
				}
			}
		}
	}
	memcpy(gSpaceWarpPrevWorldToPlay, gvk.worldToPlay, sizeof(gSpaceWarpPrevWorldToPlay));
	memcpy(gSpaceWarpPrevHeadWorld, gvk.fpHeadWorld, sizeof(gSpaceWarpPrevHeadWorld));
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
	const bool32 hasDynamicMotion =
		frame.motionView != VK_NULL_HANDLE && gvk.sgsrMode != SGSR_OFF;
	swData.dims[0] = (int32)gvk.sceneWidth;
	swData.dims[1] = (int32)gvk.sceneHeight;
	swData.dims[2] = (int32)gSpaceWarpPendingWidth;
	swData.dims[3] = (int32)gSpaceWarpPendingHeight;
	swData.flags[0] = histValid ? 1 : 0;
	swData.flags[1] = hasDynamicMotion ? 1 : 0;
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
	depthBarrier.oldLayout = (isScopeCaptureActive() && gvk.sgsrMode == SGSR_OFF) ?
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL :
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.image = frame.depthImage;
	depthBarrier.subresourceRange.aspectMask = depthBarrierAspectMask(gvk.depthFormat);
	depthBarrier.subresourceRange.levelCount = 1;
	depthBarrier.subresourceRange.layerCount = gvk.viewCount;
	vkCmdPipelineBarrier(gvk.frameCommands,
	                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
	                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
	                     0, 0, nil, 0, nil, 1, &depthBarrier);
	if(hasDynamicMotion){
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
	}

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
	gSpaceWarpRecordedThisFrame = 1;
	gSpaceWarpHistoryUsedThisFrame = histValid;
	gSpaceWarpPendingMotionView = VK_NULL_HANDLE;
	gSpaceWarpPendingDepthView = VK_NULL_HANDLE;
	gSpaceWarpFrameActive = 0;
}

bool32
prepareSpaceWarpForFrame(void)
{
	gSpaceWarpRecordedThisFrame = 0;
	gSpaceWarpHistoryUsedThisFrame = 0;
	gSpaceWarpFrameActive =
		gvk.depthSampledActive != 0 &&
		gSpaceWarpPendingMotionView != VK_NULL_HANDLE &&
		gSpaceWarpPendingDepthView != VK_NULL_HANDLE &&
		gSpaceWarpPendingWidth > 0 && gSpaceWarpPendingHeight > 0 &&
		gSpaceWarpPendingDepthFormat != VK_FORMAT_UNDEFINED &&
		(isScopeCaptureActive() || gvk.sgsrMode != SGSR_OFF || gvk.hizDepthStorePass != VK_NULL_HANDLE) &&
		ensureSpaceWarpResources(gSpaceWarpPendingDepthFormat);
	return gSpaceWarpFrameActive;
}

bool32
isSpaceWarpFrameActive(void)
{
	return gSpaceWarpFrameActive;
}

static bool32
ensureDepthLayerResources(VkFormat depthFormat)
{
	if(gDepthLayerPipeline != VK_NULL_HANDLE &&
	   gDepthLayerRenderPassFormat == depthFormat &&
	   gDepthLayerPipelineSamples == gvk.sceneSamples)
		return 1;
	if(gvk.device == VK_NULL_HANDLE || gvk.motionDepthSampler == VK_NULL_HANDLE)
		return 0;
	if(gDepthLayerPipeline != VK_NULL_HANDLE){
		vkDeviceWaitIdle(gvk.device);
		for(uint32 i = 0; i < gDepthLayerFramebufferCount; i++){
			if(gDepthLayerFramebuffers[i].framebuffer)
				vkDestroyFramebuffer(gvk.device, gDepthLayerFramebuffers[i].framebuffer, nil);
		}
		gDepthLayerFramebufferCount = 0;
		vkDestroyPipeline(gvk.device, gDepthLayerPipeline, nil);
		gDepthLayerPipeline = VK_NULL_HANDLE;
		vkDestroyPipelineLayout(gvk.device, gDepthLayerPipeLayout, nil);
		gDepthLayerPipeLayout = VK_NULL_HANDLE;
		vkDestroyDescriptorPool(gvk.device, gDepthLayerDescPool, nil);
		gDepthLayerDescPool = VK_NULL_HANDLE;
		vkDestroyDescriptorSetLayout(gvk.device, gDepthLayerDescLayout, nil);
		gDepthLayerDescLayout = VK_NULL_HANDLE;
		vkDestroyRenderPass(gvk.device, gDepthLayerRenderPass, nil);
		gDepthLayerRenderPass = VK_NULL_HANDLE;
	}

	VkAttachmentDescription depthAtt = {};
	depthAtt.format = depthFormat;
	depthAtt.samples = VK_SAMPLE_COUNT_1_BIT;
	depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	depthAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	depthAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	depthAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	depthAtt.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VkAttachmentReference depthRef = { 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
	VkSubpassDescription subpass = {};
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.pDepthStencilAttachment = &depthRef;

	const uint32 viewMask = gvk.viewCount > 1 ? 0x3u : 0x1u;
	VkRenderPassMultiviewCreateInfo mv = {};
	mv.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO;
	mv.subpassCount = 1;
	mv.pViewMasks = &viewMask;
	mv.correlationMaskCount = 1;
	mv.pCorrelationMasks = &viewMask;

	VkSubpassDependency deps[2] = {};
	deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
	deps[0].dstSubpass = 0;
	deps[0].srcStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	deps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	deps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	deps[1].srcSubpass = 0;
	deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
	deps[1].srcStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
	                       VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
	deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;

	VkRenderPassCreateInfo rpInfo = {};
	rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rpInfo.pNext = gvk.viewCount > 1 ? &mv : nil;
	rpInfo.attachmentCount = 1;
	rpInfo.pAttachments = &depthAtt;
	rpInfo.subpassCount = 1;
	rpInfo.pSubpasses = &subpass;
	rpInfo.dependencyCount = 2;
	rpInfo.pDependencies = deps;
	if(vkCreateRenderPass(gvk.device, &rpInfo, nil, &gDepthLayerRenderPass) != VK_SUCCESS)
		return 0;
	gDepthLayerRenderPassFormat = depthFormat;
	gDepthLayerPipelineSamples = gvk.sceneSamples;

	VkDescriptorSetLayoutBinding binding = {};
	binding.binding = 0;
	binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	binding.descriptorCount = 1;
	binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	VkDescriptorSetLayoutCreateInfo dslInfo = {};
	dslInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	dslInfo.bindingCount = 1;
	dslInfo.pBindings = &binding;
	if(vkCreateDescriptorSetLayout(gvk.device, &dslInfo, nil, &gDepthLayerDescLayout) != VK_SUCCESS)
		return 0;

	VkDescriptorPoolSize poolSize = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NUM_FRAME_CONTEXTS };
	VkDescriptorPoolCreateInfo poolInfo = {};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.maxSets = NUM_FRAME_CONTEXTS;
	poolInfo.poolSizeCount = 1;
	poolInfo.pPoolSizes = &poolSize;
	if(vkCreateDescriptorPool(gvk.device, &poolInfo, nil, &gDepthLayerDescPool) != VK_SUCCESS)
		return 0;

	VkDescriptorSetLayout layouts[NUM_FRAME_CONTEXTS];
	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++)
		layouts[i] = gDepthLayerDescLayout;
	VkDescriptorSetAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	allocInfo.descriptorPool = gDepthLayerDescPool;
	allocInfo.descriptorSetCount = NUM_FRAME_CONTEXTS;
	allocInfo.pSetLayouts = layouts;
	if(vkAllocateDescriptorSets(gvk.device, &allocInfo, gDepthLayerDescriptors) != VK_SUCCESS)
		return 0;

	for(uint32 i = 0; i < NUM_FRAME_CONTEXTS; i++){
		VkDescriptorImageInfo imgInfo = {};
		imgInfo.sampler = gvk.motionDepthSampler;
		imgInfo.imageView = gvk.frames[i].depthView;
		imgInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
		VkWriteDescriptorSet write = {};
		write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		write.dstSet = gDepthLayerDescriptors[i];
		write.dstBinding = 0;
		write.descriptorCount = 1;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &imgInfo;
		vkUpdateDescriptorSets(gvk.device, 1, &write, 0, nil);
	}

	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(int32) * 4;
	VkPipelineLayoutCreateInfo plInfo = {};
	plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	plInfo.setLayoutCount = 1;
	plInfo.pSetLayouts = &gDepthLayerDescLayout;
	plInfo.pushConstantRangeCount = 1;
	plInfo.pPushConstantRanges = &pushRange;
	if(vkCreatePipelineLayout(gvk.device, &plInfo, nil, &gDepthLayerPipeLayout) != VK_SUCCESS)
		return 0;

	const bool32 msaa = gvk.sceneSamples != VK_SAMPLE_COUNT_1_BIT;
	VkShaderModule vert = createPostFxModule(kPostFxVertSpv, sizeof(kPostFxVertSpv));
	VkShaderModule frag = createPostFxModule(
		msaa ? kDepthCopyMsaaFragSpv : kDepthCopyFragSpv,
		msaa ? sizeof(kDepthCopyMsaaFragSpv) : sizeof(kDepthCopyFragSpv));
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

	VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
	ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
	vp.viewportCount = 1;
	vp.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
	ds.depthTestEnable = VK_TRUE;
	ds.depthWriteEnable = VK_TRUE;
	ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
	VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
	const VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dyn = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
	dyn.dynamicStateCount = 2;
	dyn.pDynamicStates = dynStates;

	VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
	pi.stageCount = 2;
	pi.pStages = stages;
	pi.pVertexInputState = &vi;
	pi.pInputAssemblyState = &ia;
	pi.pViewportState = &vp;
	pi.pRasterizationState = &rs;
	pi.pMultisampleState = &ms;
	pi.pDepthStencilState = &ds;
	pi.pColorBlendState = &cb;
	pi.pDynamicState = &dyn;
	pi.layout = gDepthLayerPipeLayout;
	pi.renderPass = gDepthLayerRenderPass;
	const VkResult res = vkCreateGraphicsPipelines(
		gvk.device, getPipelineCache(), 1, &pi, nil, &gDepthLayerPipeline);
	vkDestroyShaderModule(gvk.device, vert, nil);
	vkDestroyShaderModule(gvk.device, frag, nil);
	return res == VK_SUCCESS ? 1 : 0;
}

bool32
prepareDepthLayerForFrame(void)
{
	gDepthLayerRecordedThisFrame = 0;
	gDepthLayerFrameActive =
		!gSpaceWarpFrameActive &&
		gvk.depthSampledActive != 0 &&
		gDepthLayerPendingView != VK_NULL_HANDLE &&
		gDepthLayerPendingWidth > 0 && gDepthLayerPendingHeight > 0 &&
		gDepthLayerPendingFormat != VK_FORMAT_UNDEFINED &&
		(isScopeCaptureActive() || gvk.sgsrMode != SGSR_OFF || gvk.hizDepthStorePass != VK_NULL_HANDLE) &&
		ensureDepthLayerResources(gDepthLayerPendingFormat);
	return gDepthLayerFrameActive;
}

void
recordDepthLayerPass(FrameContext &frame)
{
	gDepthLayerRecordedThisFrame = 0;
	if(!gDepthLayerFrameActive || gDepthLayerPipeline == VK_NULL_HANDLE)
		return;
	VkFramebuffer fb = VK_NULL_HANDLE;
	for(uint32 i = 0; i < gDepthLayerFramebufferCount; i++){
		if(gDepthLayerFramebuffers[i].depthView == gDepthLayerPendingView){
			fb = gDepthLayerFramebuffers[i].framebuffer;
			break;
		}
	}
	if(fb == VK_NULL_HANDLE && gDepthLayerFramebufferCount < kMaxSpaceWarpFramebuffers){
		VkFramebufferCreateInfo fbInfo = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
		fbInfo.renderPass = gDepthLayerRenderPass;
		fbInfo.attachmentCount = 1;
		fbInfo.pAttachments = &gDepthLayerPendingView;
		fbInfo.width = gDepthLayerPendingWidth;
		fbInfo.height = gDepthLayerPendingHeight;
		fbInfo.layers = 1;
		if(vkCreateFramebuffer(gvk.device, &fbInfo, nil, &fb) == VK_SUCCESS){
			DepthLayerFramebufferEntry &e = gDepthLayerFramebuffers[gDepthLayerFramebufferCount++];
			e.depthView = gDepthLayerPendingView;
			e.framebuffer = fb;
		}
	}
	if(fb == VK_NULL_HANDLE){
		gDepthLayerPendingView = VK_NULL_HANDLE;
		gDepthLayerFrameActive = 0;
		return;
	}

	VkImageMemoryBarrier depthBarrier = {};
	depthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	depthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	depthBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	depthBarrier.oldLayout = (isScopeCaptureActive() && gvk.sgsrMode == SGSR_OFF) ?
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL :
		VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
	depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	depthBarrier.image = frame.depthImage;
	depthBarrier.subresourceRange.aspectMask = depthBarrierAspectMask(gvk.depthFormat);
	depthBarrier.subresourceRange.levelCount = 1;
	depthBarrier.subresourceRange.layerCount = gvk.viewCount;
	vkCmdPipelineBarrier(gvk.frameCommands,
	                     VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
	                     VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
	                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
	                     0, 0, nil, 0, nil, 1, &depthBarrier);

	VkRenderPassBeginInfo rpBegin = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
	rpBegin.renderPass = gDepthLayerRenderPass;
	rpBegin.framebuffer = fb;
	rpBegin.renderArea.extent = { gDepthLayerPendingWidth, gDepthLayerPendingHeight };
	vkCmdBeginRenderPass(gvk.frameCommands, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);
	VkViewport vp = { 0.0f, 0.0f, (float32)gDepthLayerPendingWidth, (float32)gDepthLayerPendingHeight, 0.0f, 1.0f };
	VkRect2D sc = { { 0, 0 }, { gDepthLayerPendingWidth, gDepthLayerPendingHeight } };
	vkCmdSetViewport(gvk.frameCommands, 0, 1, &vp);
	vkCmdSetScissor(gvk.frameCommands, 0, 1, &sc);
	vkCmdBindPipeline(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS, gDepthLayerPipeline);
	vkCmdBindDescriptorSets(gvk.frameCommands, VK_PIPELINE_BIND_POINT_GRAPHICS,
	                        gDepthLayerPipeLayout, 0, 1,
	                        &gDepthLayerDescriptors[gvk.activeFrame], 0, nil);
	const int32 dims[4] = {
		(int32)gvk.sceneWidth, (int32)gvk.sceneHeight,
		(int32)gDepthLayerPendingWidth, (int32)gDepthLayerPendingHeight
	};
	vkCmdPushConstants(gvk.frameCommands, gDepthLayerPipeLayout,
	                   VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(dims), dims);
	vkCmdDraw(gvk.frameCommands, 3, 1, 0, 0);
	vkCmdEndRenderPass(gvk.frameCommands);
	gDepthLayerRecordedThisFrame = 1;
	gDepthLayerPendingView = VK_NULL_HANDLE;
	gDepthLayerFrameActive = 0;
}

} // namespace vulkan
} // namespace rw

#endif // RW_VULKAN
