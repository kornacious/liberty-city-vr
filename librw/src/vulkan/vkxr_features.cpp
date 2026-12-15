#include <string.h>
#include <math.h>
#include <vector>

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
#include "vkxr_features.h"
#include "vkvrs_pattern.h"

#ifdef RW_VULKAN
#include "VulkanPlatform.h"

static const uint32_t kVisMaskVertSpv[] =
#include "rw_vismask_vert.h"
;
static const uint32_t kVisMaskFragSpv[] =
#include "rw_vismask_frag.h"
;

namespace rw {
namespace vulkan {

// ---------------------------------------------------------------------------
// PCVR Variable Rate Shading (VK_KHR_fragment_shading_rate)
// ---------------------------------------------------------------------------
static VkBuffer gVrsStagingBuffer = VK_NULL_HANDLE;
static VkDeviceMemory gVrsStagingMemory = VK_NULL_HANDLE;
static uint8 *gVrsStagingMapped = nil;
static VkDeviceSize gVrsSlotBytes = 0;
static int32 gVrsLevel = 0;
static float32 gVrsGazeCenter[2][2] = { { 0.5f, 0.5f }, { 0.5f, 0.5f } };
static bool32 gVrsDirty = 0;
static bool32 gVrsImageInitialised = 0;

bool32
initVrsResources(void)
{
	if(!gvk.fragmentShadingRateEnabled || gvk.device == VK_NULL_HANDLE)
		return 1;
	const uint32 texW = gvk.vrsTexelWidth ? gvk.vrsTexelWidth : 16u;
	const uint32 texH = gvk.vrsTexelHeight ? gvk.vrsTexelHeight : 16u;
	gvk.vrsLayerCount = (gvk.vrsLayered && gvk.viewCount > 1) ? gvk.viewCount : 1u;
	gvk.vrsWidth = vrs::attachmentDimension(gvk.sceneWidth, texW);
	gvk.vrsHeight = vrs::attachmentDimension(gvk.sceneHeight, texH);
	if(gvk.vrsWidth == 0 || gvk.vrsHeight == 0){
		gvk.fragmentShadingRateEnabled = 0;
		return 1;
	}

	VkImageCreateInfo imageInfo = {};
	imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	imageInfo.imageType = VK_IMAGE_TYPE_2D;
	imageInfo.format = VK_FORMAT_R8_UINT;
	imageInfo.extent = { gvk.vrsWidth, gvk.vrsHeight, 1 };
	imageInfo.mipLevels = 1;
	imageInfo.arrayLayers = gvk.vrsLayerCount;
	imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
	imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
	imageInfo.usage = VK_IMAGE_USAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR |
	                  VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	if(vkCreateImage(gvk.device, &imageInfo, nil, &gvk.vrsImage) != VK_SUCCESS){
		VKLOG("VK_KHR_fragment_shading_rate image creation failed; disabling VRS");
		gvk.fragmentShadingRateEnabled = 0;
		return 1;
	}
	VkMemoryRequirements memReq = {};
	vkGetImageMemoryRequirements(gvk.device, gvk.vrsImage, &memReq);
	uint32 typeIndex = 0;
	if(!findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &typeIndex)){
		vkDestroyImage(gvk.device, gvk.vrsImage, nil);
		gvk.vrsImage = VK_NULL_HANDLE;
		gvk.fragmentShadingRateEnabled = 0;
		return 1;
	}
	VkMemoryAllocateInfo allocInfo = {};
	allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	allocInfo.allocationSize = memReq.size;
	allocInfo.memoryTypeIndex = typeIndex;
	if(vkAllocateMemory(gvk.device, &allocInfo, nil, &gvk.vrsMemory) != VK_SUCCESS ||
	   vkBindImageMemory(gvk.device, gvk.vrsImage, gvk.vrsMemory, 0) != VK_SUCCESS){
		shutdownVrsResources();
		gvk.fragmentShadingRateEnabled = 0;
		return 1;
	}

	VkImageViewCreateInfo viewInfo = {};
	viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
	viewInfo.image = gvk.vrsImage;
	viewInfo.viewType = gvk.vrsLayerCount > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
	viewInfo.format = VK_FORMAT_R8_UINT;
	viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	viewInfo.subresourceRange.levelCount = 1;
	viewInfo.subresourceRange.layerCount = gvk.vrsLayerCount;
	if(vkCreateImageView(gvk.device, &viewInfo, nil, &gvk.vrsView) != VK_SUCCESS){
		shutdownVrsResources();
		gvk.fragmentShadingRateEnabled = 0;
		return 1;
	}

	const VkDeviceSize rawSlot = (VkDeviceSize)gvk.vrsWidth * gvk.vrsHeight * gvk.vrsLayerCount;
	gVrsSlotBytes = (rawSlot + 255u) & ~(VkDeviceSize)255u;
	if(!createBuffer(gVrsSlotBytes * NUM_FRAME_CONTEXTS,
	                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &gVrsStagingBuffer, &gVrsStagingMemory)){
		shutdownVrsResources();
		gvk.fragmentShadingRateEnabled = 0;
		return 1;
	}
	void *mapped = nil;
	if(vkMapMemory(gvk.device, gVrsStagingMemory, 0, gVrsSlotBytes * NUM_FRAME_CONTEXTS, 0, &mapped) != VK_SUCCESS){
		shutdownVrsResources();
		gvk.fragmentShadingRateEnabled = 0;
		return 1;
	}
	gVrsStagingMapped = (uint8 *)mapped;
	gVrsImageInitialised = 0;
	gVrsDirty = 1;
	VKLOG("PCVR VRS attachment ready (%ux%ux%u, texel=%ux%u, layered=%d, level=%d)",
	      gvk.vrsWidth, gvk.vrsHeight, gvk.vrsLayerCount, texW, texH, gvk.vrsLayered ? 1 : 0, gVrsLevel);
	return 1;
}

void
updateVrsImageIfDirty(VkCommandBuffer cmd)
{
	if(!gvk.fragmentShadingRateEnabled || gvk.vrsImage == VK_NULL_HANDLE ||
	   gVrsStagingMapped == nil || (!gVrsDirty && gVrsImageInitialised))
		return;

	std::vector<uint8_t> pattern;
	vrs::buildStereoRadialPattern(gvk.vrsWidth, gvk.vrsHeight, gVrsLevel, gVrsGazeCenter, pattern);
	const size_t copyBytes = (size_t)gvk.vrsWidth * gvk.vrsHeight * gvk.vrsLayerCount;
	const VkDeviceSize offset = gVrsSlotBytes * gvk.activeFrame;
	memcpy(gVrsStagingMapped + offset, pattern.data(), copyBytes);

	VkImageMemoryBarrier toTransfer = {};
	toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	toTransfer.srcAccessMask = gVrsImageInitialised ?
		VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR : 0;
	toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	toTransfer.oldLayout = gVrsImageInitialised ?
		VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR :
		VK_IMAGE_LAYOUT_UNDEFINED;
	toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toTransfer.image = gvk.vrsImage;
	toTransfer.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	toTransfer.subresourceRange.levelCount = 1;
	toTransfer.subresourceRange.layerCount = gvk.vrsLayerCount;
	vkCmdPipelineBarrier(cmd,
		gVrsImageInitialised ? VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR :
		                       VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT,
		0, 0, nil, 0, nil, 1, &toTransfer);

	VkBufferImageCopy region = {};
	region.bufferOffset = offset;
	region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	region.imageSubresource.mipLevel = 0;
	region.imageSubresource.baseArrayLayer = 0;
	region.imageSubresource.layerCount = gvk.vrsLayerCount;
	region.imageExtent = { gvk.vrsWidth, gvk.vrsHeight, 1 };
	vkCmdCopyBufferToImage(cmd, gVrsStagingBuffer, gvk.vrsImage,
	                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

	VkImageMemoryBarrier toVrs = {};
	toVrs.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	toVrs.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	toVrs.dstAccessMask = VK_ACCESS_FRAGMENT_SHADING_RATE_ATTACHMENT_READ_BIT_KHR;
	toVrs.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	toVrs.newLayout = VK_IMAGE_LAYOUT_FRAGMENT_SHADING_RATE_ATTACHMENT_OPTIMAL_KHR;
	toVrs.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toVrs.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	toVrs.image = gvk.vrsImage;
	toVrs.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	toVrs.subresourceRange.levelCount = 1;
	toVrs.subresourceRange.layerCount = gvk.vrsLayerCount;
	vkCmdPipelineBarrier(cmd,
		VK_PIPELINE_STAGE_TRANSFER_BIT,
		VK_PIPELINE_STAGE_FRAGMENT_SHADING_RATE_ATTACHMENT_BIT_KHR,
		0, 0, nil, 0, nil, 1, &toVrs);

	gVrsImageInitialised = 1;
	gVrsDirty = 0;
}

void
shutdownVrsResources(void)
{
	if(gvk.device != VK_NULL_HANDLE){
		if(gVrsStagingMapped && gVrsStagingMemory)
			vkUnmapMemory(gvk.device, gVrsStagingMemory);
		if(gVrsStagingBuffer) vkDestroyBuffer(gvk.device, gVrsStagingBuffer, nil);
		if(gVrsStagingMemory) vkFreeMemory(gvk.device, gVrsStagingMemory, nil);
		if(gvk.vrsView) vkDestroyImageView(gvk.device, gvk.vrsView, nil);
		if(gvk.vrsImage) vkDestroyImage(gvk.device, gvk.vrsImage, nil);
		if(gvk.vrsMemory) vkFreeMemory(gvk.device, gvk.vrsMemory, nil);
	}
	gVrsStagingBuffer = VK_NULL_HANDLE;
	gVrsStagingMemory = VK_NULL_HANDLE;
	gVrsStagingMapped = nil;
	gVrsSlotBytes = 0;
	gvk.vrsView = VK_NULL_HANDLE;
	gvk.vrsImage = VK_NULL_HANDLE;
	gvk.vrsMemory = VK_NULL_HANDLE;
	gVrsImageInitialised = 0;
	gVrsDirty = 0;
}

void
setVrsFoveationLevel(int32 level)
{
	if(level < 0) level = 0;
	if(level > 4) level = 4;
	if(gVrsLevel != level){
		gVrsLevel = level;
		gVrsDirty = 1;
	}
}

void
setVrsGazeCenter(const float32 centerNorm[2][2])
{
	if(!centerNorm)
		return;
	bool changed = false;
	for(int e = 0; e < 2; ++e){
		for(int c = 0; c < 2; ++c){
			float32 v = centerNorm[e][c];
			if(v < 0.1f) v = 0.1f;
			if(v > 0.9f) v = 0.9f;
			if(fabsf(gVrsGazeCenter[e][c] - v) > 0.015f){
				gVrsGazeCenter[e][c] = v;
				changed = true;
			}
		}
	}
	if(changed)
		gVrsDirty = 1;
}

bool32
isVrsEnabled(void)
{
	return gvk.fragmentShadingRateEnabled && gvk.vrsView != VK_NULL_HANDLE ? 1 : 0;
}

// ---------------------------------------------------------------------------
// OpenXR Hidden-Area Visibility Mask (XR_KHR_visibility_mask)
// ---------------------------------------------------------------------------
struct VisMaskVertex {
	float32 x;
	float32 y;
	float32 eye;
};
struct VisMaskPush {
	float32 scaleOffset[2][4];
};

static VkPipelineLayout gVisMaskPipelineLayout = VK_NULL_HANDLE;
static VkPipeline gVisMaskPipeline = VK_NULL_HANDLE;
static VkBuffer gVisMaskVertexBuffer = VK_NULL_HANDLE;
static VkDeviceMemory gVisMaskVertexMemory = VK_NULL_HANDLE;
static VkBuffer gVisMaskIndexBuffer = VK_NULL_HANDLE;
static VkDeviceMemory gVisMaskIndexMemory = VK_NULL_HANDLE;
static uint32 gVisMaskIndexCount = 0;
static std::vector<VisMaskVertex> gVisMaskCpuVerts[2];
static std::vector<uint32> gVisMaskCpuIndices[2];
static bool32 gVisMaskDirty = 0;
static bool32 gVisMaskActive = 0;
static float32 gVisMaskTanLrtb[2][4] = {};

bool32
initVisibilityMaskPipeline(void)
{
	if(gvk.device == VK_NULL_HANDLE || gvk.renderPass == VK_NULL_HANDLE)
		return 0;

	VkPushConstantRange pushRange = {};
	pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(VisMaskPush);

	VkPipelineLayoutCreateInfo layoutInfo = {};
	layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	layoutInfo.pushConstantRangeCount = 1;
	layoutInfo.pPushConstantRanges = &pushRange;
	if(vkCreatePipelineLayout(gvk.device, &layoutInfo, nil, &gVisMaskPipelineLayout) != VK_SUCCESS)
		return 0;

	VkShaderModule vert = createPostFxModule(kVisMaskVertSpv, sizeof(kVisMaskVertSpv));
	VkShaderModule frag = createPostFxModule(kVisMaskFragSpv, sizeof(kVisMaskFragSpv));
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

	VkVertexInputBindingDescription binding = {};
	binding.binding = 0;
	binding.stride = sizeof(VisMaskVertex);
	binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
	VkVertexInputAttributeDescription attrs[2] = {};
	attrs[0].location = 0;
	attrs[0].binding = 0;
	attrs[0].format = VK_FORMAT_R32G32_SFLOAT;
	attrs[0].offset = offsetof(VisMaskVertex, x);
	attrs[1].location = 1;
	attrs[1].binding = 0;
	attrs[1].format = VK_FORMAT_R32_SFLOAT;
	attrs[1].offset = offsetof(VisMaskVertex, eye);

	VkPipelineVertexInputStateCreateInfo vertexInput = {};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	vertexInput.vertexBindingDescriptionCount = 1;
	vertexInput.pVertexBindingDescriptions = &binding;
	vertexInput.vertexAttributeDescriptionCount = 2;
	vertexInput.pVertexAttributeDescriptions = attrs;

	VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
	inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

	VkPipelineViewportStateCreateInfo viewportState = {};
	viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewportState.viewportCount = 1;
	viewportState.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo raster = {};
	raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	raster.polygonMode = VK_POLYGON_MODE_FILL;
	raster.cullMode = VK_CULL_MODE_NONE;
	raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
	raster.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo msaa = {};
	msaa.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	msaa.rasterizationSamples = gvk.sceneSamples;

	VkPipelineDepthStencilStateCreateInfo depth = {};
	depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	depth.depthTestEnable = VK_TRUE;
	depth.depthWriteEnable = VK_TRUE;
	depth.depthCompareOp = VK_COMPARE_OP_ALWAYS;

	VkPipelineColorBlendAttachmentState blendAtts[2] = {};
	blendAtts[0].colorWriteMask = 0;
	blendAtts[1].colorWriteMask = 0;
	VkPipelineColorBlendStateCreateInfo blend = {};
	blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	blend.attachmentCount = gvk.sgsrMode != SGSR_OFF ? 2u : 1u;
	blend.pAttachments = blendAtts;

	const VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo dyn = {};
	dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dyn.dynamicStateCount = 2;
	dyn.pDynamicStates = dynStates;

	VkPipelineFragmentShadingRateStateCreateInfoKHR vrsState = {};
	vrsState.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
	vrsState.fragmentSize = { 1, 1 };
	vrsState.combinerOps[0] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
	vrsState.combinerOps[1] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;

	VkGraphicsPipelineCreateInfo pipeInfo = {};
	pipeInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pipeInfo.pNext = gvk.fragmentShadingRateEnabled ? &vrsState : nil;
	pipeInfo.stageCount = 2;
	pipeInfo.pStages = stages;
	pipeInfo.pVertexInputState = &vertexInput;
	pipeInfo.pInputAssemblyState = &inputAssembly;
	pipeInfo.pViewportState = &viewportState;
	pipeInfo.pRasterizationState = &raster;
	pipeInfo.pMultisampleState = &msaa;
	pipeInfo.pDepthStencilState = &depth;
	pipeInfo.pColorBlendState = &blend;
	pipeInfo.pDynamicState = &dyn;
	pipeInfo.layout = gVisMaskPipelineLayout;
	pipeInfo.renderPass = gvk.renderPass;
	pipeInfo.subpass = 0;

	const VkResult res = vkCreateGraphicsPipelines(
		gvk.device, getPipelineCache(), 1, &pipeInfo, nil, &gVisMaskPipeline);
	vkDestroyShaderModule(gvk.device, vert, nil);
	vkDestroyShaderModule(gvk.device, frag, nil);
	return res == VK_SUCCESS ? 1 : 0;
}

void
setVisibilityMask(uint32 eye, const float32 *xyPairs, uint32 vertexCount,
                  const uint32 *indices, uint32 indexCount)
{
	if(eye >= 2)
		return;
	gVisMaskCpuVerts[eye].clear();
	gVisMaskCpuIndices[eye].clear();
	if(xyPairs != nil && vertexCount > 0 && indices != nil && indexCount > 0){
		gVisMaskCpuVerts[eye].resize(vertexCount);
		for(uint32 i = 0; i < vertexCount; ++i){
			gVisMaskCpuVerts[eye][i].x = xyPairs[i * 2u + 0u];
			gVisMaskCpuVerts[eye][i].y = xyPairs[i * 2u + 1u];
			gVisMaskCpuVerts[eye][i].eye = (float32)eye;
		}
		gVisMaskCpuIndices[eye].assign(indices, indices + indexCount);
	}
	gVisMaskDirty = 1;
}

void
setVisibilityMaskFovTangents(const float32 tanLrtb[2][4], bool32 active)
{
	gVisMaskActive = active ? 1 : 0;
	if(tanLrtb)
		memcpy(gVisMaskTanLrtb, tanLrtb, sizeof(gVisMaskTanLrtb));
}

void
getVisibilityMaskFovTangents(float32 outTanLrtb[2][4])
{
	if(outTanLrtb)
		memcpy(outTanLrtb, gVisMaskTanLrtb, sizeof(gVisMaskTanLrtb));
}

void
prepareVisibilityMaskForFrame(void)
{
	if(!gVisMaskDirty || gvk.device == VK_NULL_HANDLE)
		return;
	gVisMaskDirty = 0;
	if(gVisMaskVertexBuffer != VK_NULL_HANDLE){
		retireBuffer(gVisMaskVertexBuffer, gVisMaskVertexMemory);
		gVisMaskVertexBuffer = VK_NULL_HANDLE;
		gVisMaskVertexMemory = VK_NULL_HANDLE;
	}
	if(gVisMaskIndexBuffer != VK_NULL_HANDLE){
		retireBuffer(gVisMaskIndexBuffer, gVisMaskIndexMemory);
		gVisMaskIndexBuffer = VK_NULL_HANDLE;
		gVisMaskIndexMemory = VK_NULL_HANDLE;
	}
	gVisMaskIndexCount = 0;

	std::vector<VisMaskVertex> combinedVerts;
	std::vector<uint32> combinedIndices;
	for(uint32 eye = 0; eye < 2; ++eye){
		if(gVisMaskCpuVerts[eye].empty() || gVisMaskCpuIndices[eye].empty())
			continue;
		const uint32 baseVertex = (uint32)combinedVerts.size();
		combinedVerts.insert(combinedVerts.end(),
			gVisMaskCpuVerts[eye].begin(), gVisMaskCpuVerts[eye].end());
		for(uint32 idx : gVisMaskCpuIndices[eye])
			combinedIndices.push_back(baseVertex + idx);
	}
	if(combinedVerts.empty() || combinedIndices.empty())
		return;

	const VkDeviceSize vbBytes = combinedVerts.size() * sizeof(VisMaskVertex);
	const VkDeviceSize ibBytes = combinedIndices.size() * sizeof(uint32);
	if(!createBuffer(vbBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &gVisMaskVertexBuffer, &gVisMaskVertexMemory))
		return;
	if(!createBuffer(ibBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
	                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
	                 &gVisMaskIndexBuffer, &gVisMaskIndexMemory)){
		retireBuffer(gVisMaskVertexBuffer, gVisMaskVertexMemory);
		gVisMaskVertexBuffer = VK_NULL_HANDLE;
		gVisMaskVertexMemory = VK_NULL_HANDLE;
		return;
	}
	void *mapped = nil;
	if(vkMapMemory(gvk.device, gVisMaskVertexMemory, 0, vbBytes, 0, &mapped) == VK_SUCCESS){
		memcpy(mapped, combinedVerts.data(), (size_t)vbBytes);
		vkUnmapMemory(gvk.device, gVisMaskVertexMemory);
	}
	if(vkMapMemory(gvk.device, gVisMaskIndexMemory, 0, ibBytes, 0, &mapped) == VK_SUCCESS){
		memcpy(mapped, combinedIndices.data(), (size_t)ibBytes);
		vkUnmapMemory(gvk.device, gVisMaskIndexMemory);
	}
	gVisMaskIndexCount = (uint32)combinedIndices.size();
}

void
drawVisibilityMask(VkCommandBuffer cmd)
{
	if(!gVisMaskActive || gVisMaskPipeline == VK_NULL_HANDLE ||
	   gVisMaskVertexBuffer == VK_NULL_HANDLE || gVisMaskIndexBuffer == VK_NULL_HANDLE ||
	   gVisMaskIndexCount == 0 || !gvk.firstPersonActive)
		return;

	VisMaskPush pc = {};
	for(int e = 0; e < 2; ++e){
		const float32 tanL = gVisMaskTanLrtb[e][0];
		const float32 tanR = gVisMaskTanLrtb[e][1];
		const float32 tanT = gVisMaskTanLrtb[e][2];
		const float32 tanB = gVisMaskTanLrtb[e][3];
		const float32 tanW = tanR - tanL;
		const float32 tanH = tanB - tanT; // negative for Vulkan Y-down
		if(fabsf(tanW) < 1e-5f || fabsf(tanH) < 1e-5f)
			return;
		pc.scaleOffset[e][0] = 2.0f / tanW;
		pc.scaleOffset[e][1] = 2.0f / tanH;
		pc.scaleOffset[e][2] = -(tanR + tanL) / tanW;
		pc.scaleOffset[e][3] = -(tanT + tanB) / tanH;
	}

	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gVisMaskPipeline);
	vkCmdPushConstants(cmd, gVisMaskPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT,
	                   0, sizeof(pc), &pc);
	const VkDeviceSize offset = 0;
	vkCmdBindVertexBuffers(cmd, 0, 1, &gVisMaskVertexBuffer, &offset);
	vkCmdBindIndexBuffer(cmd, gVisMaskIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
	vkCmdDrawIndexed(cmd, gVisMaskIndexCount, 1, 0, 0, 0);
	invalidateCommandBindCache();
}

void
shutdownVisibilityMaskResources(void)
{
	if(gvk.device != VK_NULL_HANDLE){
		if(gVisMaskVertexBuffer) vkDestroyBuffer(gvk.device, gVisMaskVertexBuffer, nil);
		if(gVisMaskVertexMemory) vkFreeMemory(gvk.device, gVisMaskVertexMemory, nil);
		if(gVisMaskIndexBuffer) vkDestroyBuffer(gvk.device, gVisMaskIndexBuffer, nil);
		if(gVisMaskIndexMemory) vkFreeMemory(gvk.device, gVisMaskIndexMemory, nil);
		if(gVisMaskPipeline) vkDestroyPipeline(gvk.device, gVisMaskPipeline, nil);
		if(gVisMaskPipelineLayout) vkDestroyPipelineLayout(gvk.device, gVisMaskPipelineLayout, nil);
	}
	gVisMaskVertexBuffer = VK_NULL_HANDLE;
	gVisMaskVertexMemory = VK_NULL_HANDLE;
	gVisMaskIndexBuffer = VK_NULL_HANDLE;
	gVisMaskIndexMemory = VK_NULL_HANDLE;
	gVisMaskPipeline = VK_NULL_HANDLE;
	gVisMaskPipelineLayout = VK_NULL_HANDLE;
	gVisMaskIndexCount = 0;
	gVisMaskCpuVerts[0].clear();
	gVisMaskCpuVerts[1].clear();
	gVisMaskCpuIndices[0].clear();
	gVisMaskCpuIndices[1].clear();
	gVisMaskDirty = 0;
	gVisMaskActive = 0;
}

} // namespace vulkan
} // namespace rw

#endif // RW_VULKAN
